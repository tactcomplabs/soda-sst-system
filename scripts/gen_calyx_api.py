#!/usr/bin/env python3
"""The arguments of a Calyx kernel: its external memories, in the order the kernel declares them.

    scripts/gen_calyx_api.py <kernel.futil> <name> <out_dir>      (scripts/build_calyx_kernel.sh runs it)

Writes <out_dir>/kernel_arguments.json and <out_dir>/<name>_kernel.h (scripts/array_api.py). Only integer seq_mem_d1
memories of 8 to 512 bits, a power of two, as CalyxKernelEngine takes them.
"""
import pathlib
import re
import sys

import array_api

if len(sys.argv) != 4:
    sys.exit(__doc__)
futil, name, out = pathlib.Path(sys.argv[1]), sys.argv[2], pathlib.Path(sys.argv[3])
text = re.sub(r"//[^\n]*|/\*.*?\*/", "", futil.read_text(), flags=re.S)
mems = []
for m, prim, args in re.findall(r"@external(?:\(\d+\))?\s+(\w+)\s*=\s*(\w+)\(([^)]*)\)", text):
    width, size = [int(a) for a in args.split(",")[:2]] if prim == "seq_mem_d1" else (0, 0)
    if width not in (8, 16, 32, 64, 128, 256, 512):
        sys.exit("gen_calyx_api.py: memory %s is %s(%s), which is not handled" % (m, prim, args))
    mems.append({"name": m, "width": width, "size": size})
if not mems:
    sys.exit("gen_calyx_api.py: %s has no @external memory" % futil)
array_api.write_arguments(out, "calyx", mems)
array_api.write_header(out, "calyx", name, mems, "gen_calyx_api.py")
