#!/usr/bin/env python3
"""The memory a bambu kernel allocates for itself, from bambu's output.

    scripts/kernel_memory.py <bambu_dir> <out.json>

bambu_dir is the output/bambu-devpanda-tb/<strategy> directory of a soda-benchmarks experiment.
The start of each object is its MEM_var_<id>_0 parameter in <top>.v, its size the size of
HLS_output/simulation/mem_<id>.<name>.dat. Writes {"base", "end", "objects"}: the kernel's memory
is [base, end), empty (no objects) for a kernel that allocates none.
"""
import glob
import json
import os
import re
import sys

top = os.environ.get("TOP_FNAME", "forward_kernel")
bambu_dir, out = sys.argv[1], sys.argv[2]

with open(os.path.join(bambu_dir, top + ".v")) as f:
    start = {m.group(1): int(m.group(2)) for m in re.finditer(r"MEM_var_(\d+)_0\s*=\s*(\d+)", f.read())}

objects = []
for dat in sorted(glob.glob(os.path.join(bambu_dir, "HLS_output", "simulation", "mem_*.dat"))):
    m = re.match(r"mem_(\d+)\.(.*)\.dat$", os.path.basename(dat))
    if m and m.group(1) in start:
        objects.append({"name": m.group(2), "start": start[m.group(1)], "size": os.path.getsize(dat)})
objects.sort(key=lambda o: o["start"])

info = {"objects": objects}
if objects:
    info["base"] = objects[0]["start"]
    info["end"] = max(o["start"] + o["size"] for o in objects)
with open(out, "w") as f:
    json.dump(info, f, indent=1)
    f.write("\n")
