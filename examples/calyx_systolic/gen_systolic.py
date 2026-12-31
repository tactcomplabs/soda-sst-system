#!/usr/bin/env python3
"""Write an integer matrix product on Calyx's systolic array, with its data and the expected result.

    examples/calyx_systolic/gen_systolic.py <out_dir> [--rows 8 --cols 8 --depth 32 --load 32 --store 32]
        [--alpha 1 --beta 0 --b-rows]

out (rows x cols) = A (rows x depth) x B (depth x cols) on 32-bit integers (wrapping), one processing element per
element of out; with --alpha and --beta, a power of two, out = alpha * A x B + beta * C. Writes systolic.futil,
systolic.futil.data and systolic.expect, what scripts/build_calyx_kernel.sh and configs/array_kernel.py take. The
expected result is computed here, in Python, not by Calyx.

The array is the output of Calyx's own generator (frontends/systolic-lang/gen-systolic.py in the checkout CALYX_LIB
names, which needs numpy), with two changes:

- It runs on a fixed schedule: each of its memories has to answer in the same cycle, which no memory system does. So
  its memories become buffers inside the kernel, and main gets a lane per row and per column that fills them from
  the external memories before the array runs, and a lane per row that stores the result after it. The lanes run at
  the same time, each with one request in flight, of --load or --store bits (32 to 512, a cache line).
- Its processing elements are made integer; the generator writes 16.16 fixed point.

C is loaded with A and B, by a lane per row with requests as wide as the stores, and added as the result is stored: a
shift and an adder for each element of a request. alpha is a multiplication by a constant in the same place.

With --b-rows, B is loaded by rows: a lane per row, depth of them, each with one request for the cols elements of its
row and a register that keeps them, which all the columns of the array read. --load is then for A only.

The external memories, in order: A<r>, row r of A; B<c>, column c of B, or with --b-rows B<k>, row k of B; C<r>, row r
of C, with --beta; out<r>, row r of out. So a row-major A, C or out is one array in memory, and B too with --b-rows;
without it, B has to be stored by columns (transposed). An element of an external memory is as wide as the request,
several of the matrix, so the files have wide integers.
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
p.add_argument("--load", type=int, default=32, help="bits a loading lane reads at a time")
p.add_argument("--store", type=int, default=32, help="bits a storing lane writes at a time")
p.add_argument("--beta", type=int, default=0, help="add beta * C to the product: a power of two, or 0 (default) for no C")
p.add_argument("--alpha", type=int, default=1, help="multiply the product by this constant (default 1)")
p.add_argument("--b-rows", action="store_true", help="load B by rows, a row per request, instead of by columns")
a = p.parse_args()
rows, cols, depth = a.rows, a.cols, a.depth
for name, bits, size in ("--load", a.load, depth), ("--store", a.store, cols):
    if bits not in (32, 64, 128, 256, 512) or size % (bits // 32):
        p.error("%s %d: has to be 32, 64, 128, 256 or 512, and to divide the %d elements a lane copies" % (name, bits, size))
if a.beta < 0 or a.beta & (a.beta - 1) or a.beta >= 1 << 31:
    p.error("--beta %d: has to be 0 or a power of two" % a.beta)
if not 1 <= a.alpha < 1 << 31:
    p.error("--alpha %d: has to be 1 or more and fit 32 bits" % a.alpha)
if a.b_rows and cols not in (1, 2, 4, 8, 16):
    p.error("--b-rows with %d columns: a row has to be a request of 32, 64, 128, 256 or 512 bits" % cols)
load, store = a.load // 32, a.store // 32
if "CALYX_LIB" not in os.environ:
    sys.exit("gen_systolic.py: set CALYX_LIB to a Calyx checkout")
calyx = pathlib.Path(os.environ["CALYX_LIB"])


def swap(text, old, new, count):
    """Replace old, which has to be there count times: another version of the generator may write something else."""
    if text.count(old) != count:
        sys.exit("gen_systolic.py: %r is %d times in what Calyx's generator wrote, not %d: has it changed?"
                 % (old, text.count(old), count))
    return text.replace(old, new)


def lane(ext, buf, size, words, load, c=None):
    """The lane that copies between external memory ext, words elements at a time, and the buffer that takes the place
    of the array's memory buf: words banks of 32 bits, all filled or read at once by the lane, one element at a time
    by the array. Returns its cells, groups and control, and what the array's group assigns to use the buffer.

    c, for a store: the buffer of the same shape whose beta-fold is added. It is filled by a load whose c is True: a
    lane for a buffer the array does not use."""
    n, shift = size // words, words.bit_length() - 1
    f = dict(e=ext, b=buf, n=n, w=n.bit_length(), full=size.bit_length(), wide=32 * words, shift=shift)   # widths as the generator has them
    banks = range(words)
    # the array's side: its address is the bank (low bits) and the element of the bank (the rest)
    side = "post_op_component" if not load else "systolic_array_component"
    cells = ["@external {e} = seq_mem_d1({wide}, {n}, {w});", "{e}_i = std_reg({w}); {e}_add = std_add({w});"]
    cells += ["{b}_%d = comb_mem_d1(32, {n}, {w});" % k for k in banks]
    use = []
    if load and c:
        pass
    elif words == 1:
        elem, is_bank = "%s.{b}_addr0" % side, [""]
    else:
        cells += ["{b}_bank = std_slice({full}, {shift}); {b}_elem = std_bit_slice({full}, {shift}, %d, {w});" % (f["full"] - 1)]
        use += ["{b}_bank.in = %s.{b}_addr0;" % side, "{b}_elem.in = %s.{b}_addr0;" % side]
        elem, is_bank = "{b}_elem.out", ["{b}_bank.out == {shift}'d%d ? " % k for k in banks]
    if not (load and c):
        use += ["{b}_%d.addr0 = %s;" % (k, elem) for k in banks]
    groups = ["group {e}_init {{ {e}_i.in = {w}'d0; {e}_i.write_en = 1'd1; {e}_init[done] = {e}_i.done; }}",
              "group {e}_next {{ {e}_add.left = {e}_i.out; {e}_add.right = {w}'d1; "
              "{e}_i.in = {e}_add.out; {e}_i.write_en = 1'd1; {e}_next[done] = {e}_i.done; }}"]
    addr = " ".join("{b}_%d.addr0 = {e}_i.out;" % k for k in banks)
    if load:
        if not c:
            use += [side + ".{b}_read_data = %s{b}_%d.read_data;" % (is_bank[k], k) for k in banks]
        cells += ["{e}_%d = std_bit_slice({wide}, %d, %d, 32);" % (k, 32 * k, 32 * k + 31) for k in banks]
        keep = " ".join("{e}_%d.in = {e}.read_data; {b}_%d.write_data = {e}_%d.out; {b}_%d.write_en = 1'd1;" % (k, k, k, k)
                        for k in banks)
        groups += ["group {e}_read {{ {e}.addr0 = {e}_i.out; {e}.content_en = 1'd1; {e}_read[done] = {e}.done; }}",
                   "group {e}_keep {{ " + addr + " " + keep + " {e}_keep[done] = {b}_0.done; }}"]
        control = "seq {{ {e}_init; repeat {n} {{ seq {{ {e}_read; par {{ {e}_keep; {e}_next; }} }} }} }}"
    else:
        use += ["{b}_%d.write_data = %s.{b}_write_data; {b}_%d.write_en = %s%s.{b}_write_en;" % (k, side, k, is_bank[k], side)
                for k in banks]
        elems, join = ["{b}_%d.read_data" % k for k in banks], ""
        if a.alpha != 1:
            cells += ["{e}_alpha_%d = std_const_mult(32, %d);" % (k, a.alpha) for k in banks]
            join += "".join("{e}_alpha_%d.in = %s; " % (k, elems[k]) for k in banks)
            elems = ["{e}_alpha_%d.out" % k for k in banks]
        if c:
            for k in banks:
                cells += ["{e}_scale_%d = std_lsh(32); {e}_sum_%d = std_add(32);" % (k, k)]
                join += ("%s_%d.addr0 = {e}_i.out; {e}_scale_%d.left = %s_%d.read_data; {e}_scale_%d.right = 32'd%d; "
                         % (c, k, k, c, k, k, a.beta.bit_length() - 1))
                join += "{e}_sum_%d.left = %s; {e}_sum_%d.right = {e}_scale_%d.out; " % (k, elems[k], k, k)
            elems = ["{e}_sum_%d.out" % k for k in banks]
        joined = elems[0]
        for k in banks[1:]:   # element 0 ends in the lowest bits, which memory has first
            cells += ["{e}_%d = std_cat(32, %d, %d);" % (k, 32 * k, 32 * k + 32)]
            join += "{e}_%d.left = %s; {e}_%d.right = %s; " % (k, elems[k], k, joined)
            joined = "{e}_%d.out" % k
        groups += ["group {e}_write {{ " + addr + " " + join + "{e}.addr0 = {e}_i.out; {e}.write_data = " + joined +
                   "; {e}.content_en = 1'd1; {e}.write_en = 1'd1; {e}_write[done] = {e}.done; }}"]
        control = "seq {{ {e}_init; repeat {n} {{ seq {{ {e}_write; {e}_next; }} }} }}"
    return ["".join(indent + line for line in lines).format(**f)
            for indent, lines in (("\n    ", cells), ("\n    ", groups), ("\n        ", [control]), ("\n      ", use))]


def b_row_lane(k):
    """The lane that loads row k of B into a register, in the form lane() returns. The array asks for element k of
    column c at t<c>_addr0 = k and gets it from this register."""
    wide, full = 32 * cols, depth.bit_length()
    cells = ["@external B%d = seq_mem_d1(%d, 1, 1);" % (k, wide), "B%d_row = std_reg(%d);" % (k, wide)]
    cells += ["B%d_%d = std_bit_slice(%d, %d, %d, 32);" % (k, c, wide, 32 * c, 32 * c + 31) for c in range(cols)]
    groups = ["group B%d_read { B%d.addr0 = 1'd0; B%d.content_en = 1'd1; B%d_read[done] = B%d.done; }" % ((k,) * 5),
              "group B%d_keep { B%d_row.in = B%d.read_data; B%d_row.write_en = 1'd1; B%d_keep[done] = B%d_row.done; }" % ((k,) * 6)]
    use = ["B%d_%d.in = B%d_row.out; systolic_array_component.t%d_read_data = systolic_array_component.t%d_addr0 == %d'd%d ? B%d_%d.out;"
           % (k, c, k, c, c, full, k, k, c) for c in range(cols)]
    return ["".join(indent + line for line in lines)
            for indent, lines in (("\n    ", cells), ("\n    ", groups), ("\n        ", ["seq { B%d_read; B%d_keep; }" % (k, k)]),
                                  ("\n      ", use))]


gen = calyx / "frontends/systolic-lang/gen-systolic.py"
made = subprocess.run(
    [sys.executable, "-B", str(gen), "-tl", str(cols), "-td", str(depth), "-ll", str(rows), "-ld", str(depth)],
    env={**os.environ, "PYTHONPATH": str(calyx / "calyx-py")}, stdout=subprocess.PIPE, text=True)
if made.returncode:
    sys.exit("gen_systolic.py: %s failed (it needs numpy)" % gen)
text = made.stdout[:made.stdout.index("metadata #{")]
text = re.sub(r'@pos\{\d+\} |<"pos"=\{\d+\}>', "", text)   # they point into the source table just cut off
text = swap(text, "(32, 16, 16)", "(32, 32, 0)", 2)

loads = [lane("A%d" % r, "l%d" % r, depth, load, True) for r in range(rows)]
loads += [b_row_lane(k) for k in range(depth)] if a.b_rows else [lane("B%d" % c, "t%d" % c, depth, load, True) for c in range(cols)]
if a.beta:
    loads += [lane("C%d" % r, "c_mem_%d" % r, cols, store, True, True) for r in range(rows)]
stores = [lane("out%d" % r, "out_mem_%d" % r, cols, store, False, "c_mem_%d" % r if a.beta else None) for r in range(rows)]
head, main = text.split("component main")
# the buffers take the place of the generator's memories, in the cells and in the group that runs the array
bufs = "|".join(re.findall(r"@external (\w+) =", main))
main = re.sub(r"    @external [^\n]*\n", "", main)
main = re.sub(r"      (?:(?:%s)\.\w+ = |\w+\.\w+ = (?:%s)\.)[^\n]*\n" % (bufs, bufs), "", main)
main = swap(main, "group perform_computation {", "group perform_computation {" + "".join(x[3] for x in loads + stores), 1)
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
// out = %sA x B%s, %d x %d x %d, on Calyx's systolic array: made by examples/calyx_systolic/gen_systolic.py
import "primitives/memories/seq.futil";
""" % ("%d * " % a.alpha if a.alpha != 1 else "", " + %d * C" % a.beta if a.beta else "", rows, cols, depth) + head + "component main" + main


def signed32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v >> 31 else v


rng = random.Random(1)
A = [[rng.randint(-1000, 1000) for _ in range(depth)] for _ in range(rows)]
B = [[rng.randint(-1000, 1000) for _ in range(depth)] for _ in range(cols)]   # by columns
# one pair of large values, whose product only fits if it wraps as int32 does
A[0][0], B[0][0] = 123456789, -987654321
inputs = {"A%d" % r: v for r, v in enumerate(A)}
C = [[rng.randint(-1000, 1000) for _ in range(cols)] for _ in range(rows)]
result = {"out%d" % r: [signed32(a.alpha * sum(x * y for x, y in zip(A[r], B[c])) + a.beta * C[r][c]) for c in range(cols)]
          for r in range(rows)}


def pack(values, words):
    """Elements of words 32-bit integers each, the first in the lowest bits."""
    return [sum((v & 0xFFFFFFFF) << (32 * k) for k, v in enumerate(values[i:i + words])) for i in range(0, len(values), words)]


def fmt(words):
    return {"numeric_type": "bitnum", "is_signed": False, "width": 32 * words}


inputs = {n: pack(v, load) for n, v in inputs.items()}
data = {n: {"data": v, "format": fmt(load)} for n, v in inputs.items()}
b_words = cols if a.b_rows else load
b_mems = {"B%d" % i: pack(v, b_words) for i, v in enumerate(zip(*B) if a.b_rows else B)}
inputs.update(b_mems)
data.update({n: {"data": v, "format": fmt(b_words)} for n, v in b_mems.items()})
result = {n: pack(v, store) for n, v in result.items()}
if a.beta:
    addends = {"C%d" % r: pack(v, store) for r, v in enumerate(C)}
    inputs.update(addends)
    data.update({n: {"data": v, "format": fmt(store)} for n, v in addends.items()})
data.update({n: {"data": [0] * len(v), "format": fmt(store)} for n, v in result.items()})

a.out_dir.mkdir(parents=True, exist_ok=True)
(a.out_dir / "systolic.futil").write_text(kernel)
(a.out_dir / "systolic.futil.data").write_text(json.dumps(data) + "\n")
(a.out_dir / "systolic.expect").write_text(json.dumps({**inputs, **result}) + "\n")
print("%s: systolic array %dx%d, depth %d, %d-bit loads, %d-bit stores%s%s%s"
      % (a.out_dir, rows, cols, depth, a.load, a.store, ", times %d" % a.alpha if a.alpha != 1 else "",
         ", + %d * C" % a.beta if a.beta else "", ", B by rows" if a.b_rows else ""))
