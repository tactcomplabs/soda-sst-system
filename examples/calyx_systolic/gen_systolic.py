#!/usr/bin/env python3
"""Write an integer matrix product on Calyx's systolic array, with its data and the expected result.

    examples/calyx_systolic/gen_systolic.py <out_dir> [--rows 8 --cols 8 --depth 32]

out (rows x cols) = A (rows x depth) x B (depth x cols) on 32-bit integers (wrapping), one processing element per
element of out. Writes systolic.futil, systolic.futil.data and systolic.expect, what scripts/build_calyx_kernel.sh
and configs/calyx_kernel.py take. The expected result is computed here, in Python, not by Calyx.

The array is the output of Calyx's own generator (frontends/systolic-lang/gen-systolic.py in the checkout CALYX_LIB
names, which needs numpy), with two changes:

- It runs on a fixed schedule: each of its memories has to answer in the same cycle, which no memory system does. So
  its memories become buffers inside the kernel, and main gets a lane per row and per column that fills them from
  the external memories before the array runs, and a lane per row that stores the result after it. The lanes run at
  the same time, each with one request in flight.
- Its processing elements are made integer; the generator writes 16.16 fixed point.

The external memories, in order: A<r>, row r of A; B<c>, column c of B; out<r>, row r of out. So a row-major A or out
is one array in memory, and B has to be stored by columns (transposed).
"""
import argparse
import json
import os
import pathlib
import random
import re
import subprocess
import sys

p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument("out_dir", type=pathlib.Path)
p.add_argument("--rows", type=int, default=8)
p.add_argument("--cols", type=int, default=8)
p.add_argument("--depth", type=int, default=32)
a = p.parse_args()
rows, cols, depth = a.rows, a.cols, a.depth
if "CALYX_LIB" not in os.environ:
    sys.exit("gen_systolic.py: set CALYX_LIB to a Calyx checkout")
calyx = pathlib.Path(os.environ["CALYX_LIB"])


def swap(text, old, new, count):
    """Replace old, which has to be there count times: another version of the generator may write something else."""
    if text.count(old) != count:
        sys.exit("gen_systolic.py: %r is %d times in what Calyx's generator wrote, not %d: has it changed?"
                 % (old, text.count(old), count))
    return text.replace(old, new)


def lane(ext, buf, size, load):
    """Cells, groups and control of the lane that copies between external memory ext and buffer buf."""
    w = size.bit_length()   # as the generator sizes its memories
    cells = """
    @external {e} = seq_mem_d1(32, {n}, {w});
    {e}_i = std_reg({w}); {e}_add = std_add({w});"""
    groups = """
    group {e}_init {{ {e}_i.in = {w}'d0; {e}_i.write_en = 1'd1; {e}_init[done] = {e}_i.done; }}
    group {e}_next {{
      {e}_add.left = {e}_i.out; {e}_add.right = {w}'d1;
      {e}_i.in = {e}_add.out; {e}_i.write_en = 1'd1; {e}_next[done] = {e}_i.done;
    }}"""
    if load:
        groups += """
    group {e}_read {{ {e}.addr0 = {e}_i.out; {e}.content_en = 1'd1; {e}_read[done] = {e}.done; }}
    group {e}_keep {{
      {b}.addr0 = {e}_i.out; {b}.write_data = {e}.read_data; {b}.write_en = 1'd1; {e}_keep[done] = {b}.done;
    }}"""
        control = "seq {{ {e}_init; repeat {n} {{ seq {{ {e}_read; par {{ {e}_keep; {e}_next; }} }} }} }}"
    else:
        groups += """
    group {e}_write {{
      {b}.addr0 = {e}_i.out; {e}.addr0 = {e}_i.out; {e}.write_data = {b}.read_data;
      {e}.content_en = 1'd1; {e}.write_en = 1'd1; {e}_write[done] = {e}.done;
    }}"""
        control = "seq {{ {e}_init; repeat {n} {{ seq {{ {e}_write; {e}_next; }} }} }}"
    return [t.format(e=ext, b=buf, n=size, w=w) for t in (cells, groups, "\n        " + control)]


gen = calyx / "frontends/systolic-lang/gen-systolic.py"
made = subprocess.run(
    [sys.executable, "-B", str(gen), "-tl", str(cols), "-td", str(depth), "-ll", str(rows), "-ld", str(depth)],
    env={**os.environ, "PYTHONPATH": str(calyx / "calyx-py")}, stdout=subprocess.PIPE, text=True)
if made.returncode:
    sys.exit("gen_systolic.py: %s failed (it needs numpy)" % gen)
text = made.stdout[:made.stdout.index("metadata #{")]
text = re.sub(r'@pos\{\d+\} |<"pos"=\{\d+\}>', "", text)   # they point into the source table just cut off
text = swap(text, "(32, 16, 16)", "(32, 32, 0)", 2)
text = swap(text, "@external ", "", 2 * rows + cols)

loads = [lane("A%d" % r, "l%d" % r, depth, True) for r in range(rows)]
loads += [lane("B%d" % c, "t%d" % c, depth, True) for c in range(cols)]
stores = [lane("out%d" % r, "out_mem_%d" % r, cols, False) for r in range(rows)]
head, main = text.split("component main")
main = swap(main, "cells {", "cells {" + "".join(x[0] for x in loads + stores), 1)
main = swap(main, "wires {", "wires {" + "".join(x[1] for x in loads + stores), 1)
# The array's done follows its go in the same cycle. As one step of several, its go also follows its done, which would
# be a combinational loop, so its done goes through a register.
main = swap(main, "cells {", "cells {\n    array_done = std_reg(1);", 1)
main = swap(main, "perform_computation[done] = post_op_component.computation_done;", """\
array_done.in = 1'd1; array_done.write_en = post_op_component.computation_done;
      perform_computation[done] = array_done.done;""", 1)
main = swap(main, "    perform_computation;", """    seq {
      par {%s
      }
      perform_computation;
      par {%s
      }
    }""" % ("".join(x[2] for x in loads), "".join(x[2] for x in stores)), 1)
kernel = """\
// out = A x B, %d x %d x %d, on Calyx's systolic array: made by examples/calyx_systolic/gen_systolic.py
import "primitives/memories/seq.futil";
""" % (rows, cols, depth) + head + "component main" + main


def signed32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v >> 31 else v


rng = random.Random(1)
A = [[rng.randint(-1000, 1000) for _ in range(depth)] for _ in range(rows)]
B = [[rng.randint(-1000, 1000) for _ in range(depth)] for _ in range(cols)]   # by columns
# one pair of large values, whose product only fits if it wraps as int32 does
A[0][0], B[0][0] = 123456789, -987654321
inputs = {"A%d" % r: v for r, v in enumerate(A)}
inputs.update({"B%d" % c: v for c, v in enumerate(B)})
result = {"out%d" % r: [signed32(sum(x * y for x, y in zip(A[r], B[c]))) for c in range(cols)] for r in range(rows)}
fmt = {"numeric_type": "bitnum", "is_signed": True, "width": 32}
data = {n: {"data": v, "format": fmt} for n, v in {**inputs, **{n: [0] * cols for n in result}}.items()}

a.out_dir.mkdir(parents=True, exist_ok=True)
(a.out_dir / "systolic.futil").write_text(kernel)
(a.out_dir / "systolic.futil.data").write_text(json.dumps(data) + "\n")
(a.out_dir / "systolic.expect").write_text(json.dumps({**inputs, **result}) + "\n")
print("%s: systolic array %dx%d, depth %d" % (a.out_dir, rows, cols, depth))
