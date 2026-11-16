#
# rev_plain.py
#
# A Rev core running a program, with Rev's own memory model and no memory system, no kernel:
#
#   sst configs/rev_plain.py -- --exe sw/rev/limits_stack.exe [--memsize 0x40000000] [--max-heap 0x4000000]
#
# For what a program does by itself (sw/rev/limits.c, scripts/rev_limits.sh).
#
import argparse, sst
p = argparse.ArgumentParser(); p.add_argument("--exe", required=True); p.add_argument("--memsize", type=lambda s: int(s, 0), default=1 << 30)
p.add_argument("--max-heap", type=lambda s: int(s, 0), default=0); a = p.parse_args()
cpu = sst.Component("cpu", "revcpu.RevCPU")
d = {"verbose": 0, "numCores": 1, "clock": "2.0GHz", "memSize": a.memsize, "machine": "[0:RV64GC]", "startAddr": "[0:0x00000000]",
     "memCost": "[0:1:10]", "program": a.exe, "enableMemH": 0, "splash": 0}
if a.max_heap: d["maxHeapSize"] = a.max_heap
cpu.addParams(d)
