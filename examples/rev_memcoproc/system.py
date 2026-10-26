#
# system.py -- a Rev core with SumCoProc, a coprocessor built on RevMemCoProc, as its coprocessor
#
#   Rev core ── RevBasicMemCtrl ── std interface ──┐
#                                                  ├── bus ── L1 ── memory
#   SumCoProc ─────────────────── std interface ───┘
#
# What a RevMemCoProc needs from the configuration: the coprocessor (a subcomponent "co_proc" of the
# core, with enableCoProc), its memory interface (the subcomponent slot "memory"), and that
# interface on the same bus or cache as the core's, so it sees what the core has written. The core's
# `machine` has Xcoproc, for the coprocessor's instructions.
#
#   sst examples/rev_memcoproc/system.py -- --exe build/memcoproc/sum.exe
#
import argparse
import os
import sys

import sst

parser = argparse.ArgumentParser()
parser.add_argument("--exe", required=True)
parser.add_argument("--clock", default="1GHz", help="the coprocessor's own clock")
parser.add_argument("--max-outstanding", type=int, default=4, help="reads the coprocessor keeps in flight")
parser.add_argument("--verbose", type=int, default=0)
args = parser.parse_args(sys.argv[1:])

CORE_CLOCK = "2GHz"

cpu = sst.Component("cpu", "revcpu.RevCPU")
cpu.addParams({
    "verbose": 0, "numCores": 1, "clock": CORE_CLOCK, "memSize": 1 << 30,
    "machine": "[0:RV64GC_Xcoproc]", "startAddr": "[0:0x00000000]", "memCost": "[0:1:10]",
    "program": os.path.abspath(args.exe), "enableMemH": 1, "enableCoProc": 1, "splash": 0,
})
ctrl = cpu.setSubComponent("memory", "revcpu.RevBasicMemCtrl")
ctrl.addParams({"clock": CORE_CLOCK, "max_loads": 64, "max_stores": 64, "ops_per_cycle": 2})
core_if = ctrl.setSubComponent("memIface", "memHierarchy.standardInterface")

# the coprocessor, and its memory interface
cop = cpu.setSubComponent("co_proc", "sodaexample.SumCoProc")
cop.addParams({"verbose": args.verbose, "clock": args.clock, "maxOutstanding": args.max_outstanding})
cop_if = cop.setSubComponent("memory", "memHierarchy.standardInterface")

bus = sst.Component("bus", "memHierarchy.Bus")
bus.addParams({"bus_frequency": CORE_CLOCK})
l1 = sst.Component("l1cache", "memHierarchy.Cache")
l1.addParams({"access_latency_cycles": "4", "cache_frequency": CORE_CLOCK, "replacement_policy": "lru",
              "coherence_protocol": "MESI", "associativity": "4", "cache_line_size": "64", "L1": "1",
              "cache_size": "16KiB"})
mem = sst.Component("memory", "memHierarchy.MemController")
mem.addParams({"clock": CORE_CLOCK, "addr_range_start": 0, "addr_range_end": 0x7FFFFFFF,
               "backing": "malloc", "backing_init_zero": True})
mem.setSubComponent("backend", "memHierarchy.simpleMem").addParams({"access_time": "50ns", "mem_size": "2GiB"})

sst.Link("core_bus").connect((core_if, "lowlink", "1ns"), (bus, "highlink0", "1ns"))
sst.Link("cop_bus").connect((cop_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))
sst.Link("bus_l1").connect((bus, "lowlink0", "1ns"), (l1, "highlink", "1ns"))
sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))
