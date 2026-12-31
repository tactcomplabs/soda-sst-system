#!/usr/bin/env python3
"""The arguments of a kernel for CIRCT's hlstool: those of its function, from the MLIR source.

    scripts/gen_circt_api.py <kernel.mlir> <name> <out_dir>       (scripts/build_circt_kernel.sh runs it)

Writes <out_dir>/kernel_arguments.json and <out_dir>/<name>_kernel.h (scripts/array_api.py), and prints the function's
name. The file has one function, which returns nothing. An argument is a memref of integers of 8, 16, 32 or 64 bits with
a fixed shape and no layout, row-major in memory as a C array is, or such an integer. An array has to be used.
"""
import math
import pathlib
import re
import sys

import array_api

if len(sys.argv) != 4:
    sys.exit(__doc__)
mlir, name, out = pathlib.Path(sys.argv[1]), sys.argv[2], pathlib.Path(sys.argv[3])
text = re.sub(r"//[^\n]*", "", mlir.read_text())
funcs = re.findall(r"func\.func\s+(?:public\s+|private\s+)?@(\w+)\s*\(([^)]*)\)\s*(->)?", text)
if len(funcs) != 1:
    sys.exit("gen_circt_api.py: %s has %d functions, not one" % (mlir, len(funcs)))
func, params, returns = funcs[0]
if returns:
    sys.exit("gen_circt_api.py: @%s returns a value, which is not handled: give it an array for its result" % func)
args = []
for p in re.findall(r"%[^%]+", params):
    m = re.fullmatch(r"%(\w+)\s*:\s*(?:memref<((?:\d+x)+)i(8|16|32|64)>|i(8|16|32|64))\s*,?\s*", p)
    if not m:
        sys.exit("gen_circt_api.py: argument '%s' is not handled: only integers of 8, 16, 32 or 64 bits and memrefs of "
                 "them with a fixed shape are" % p.strip().rstrip(","))
    size = math.prod(int(d) for d in m[2].split("x")[:-1]) if m[2] else 0
    if m[2] and size < 2:
        sys.exit("gen_circt_api.py: argument %%%s has one element, for which hlstool makes no address" % m[1])
    if m[2] and len(re.findall(r"%%%s\b" % re.escape(m[1]), text)) < 2:
        sys.exit("gen_circt_api.py: argument %%%s is an array that is not used, on which hlstool crashes" % m[1])
    arg = m[1] if not m[1][0].isdigit() else "arg" + m[1]
    args.append({"name": arg, "width": int(m[3] or m[4]), "size": size})
array_api.write_arguments(out, "circt", args)
array_api.write_header(out, "circt", name, args, "gen_circt_api.py")
print(func)
