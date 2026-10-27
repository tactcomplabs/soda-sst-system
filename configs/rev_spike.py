#
# rev_spike.py
#
# A Rev core and a coprocessor (sodarev.RevSpikeCoProc), each with its own port into one L1 and
# one memory controller:
#
#   Rev core ── RevBasicMemCtrl ── std interface ──┐
#                                                  ├── bus ── L1 ── memory
#   coprocessor ──────────────── std interface ────┘
#
#   REV_EXE=sw/rev/spike.exe sst configs/rev_spike.py
#

import os

import sst

MEM_END = 0x7FFFFFFF
mem_size = 1 << 30   # Rev's own memory model; the program's addresses stay below 0x40000000

cpu = sst.Component("cpu", "revcpu.RevCPU")
cpu.addParams({
    "verbose": 0,
    "numCores": 1,
    "clock": "2.0GHz",
    "memSize": mem_size,
    "machine": "[0:RV64GC]",
    "startAddr": "[0:0x00000000]",
    "memCost": "[0:1:10]",
    "program": os.getenv("REV_EXE", "sw/rev/spike.exe"),
    "enableMemH": 1,
    "enableCoProc": 1,
    "splash": 0,
})
ctrl = cpu.setSubComponent("memory", "revcpu.RevBasicMemCtrl")
ctrl.addParams({"clock": "2.0GHz", "max_loads": 64, "max_stores": 64, "ops_per_cycle": 2})
cpu_if = ctrl.setSubComponent("memIface", "memHierarchy.standardInterface")

cp = cpu.setSubComponent("co_proc", "sodarev.RevSpikeCoProc")
cp.addParams({"verbose": int(os.getenv("COPROC_VERBOSE", "0")), "clock": "2.0GHz"})
cp_if = cp.setSubComponent("memory", "memHierarchy.standardInterface")

bus = sst.Component("bus", "memHierarchy.Bus")
bus.addParams({"bus_frequency": "2GHz"})

l1 = sst.Component("l1cache", "memHierarchy.Cache")
l1.addParams({
    "access_latency_cycles": "4",
    "cache_frequency": "2GHz",
    "replacement_policy": "lru",
    "coherence_protocol": "MESI",
    "associativity": "4",
    "cache_line_size": "64",
    "L1": "1",
    "cache_size": "16KiB",
})

mem = sst.Component("memory", "memHierarchy.MemController")
mem.addParams({"clock": "2GHz", "addr_range_start": 0, "addr_range_end": MEM_END, "backing": "malloc"})
be = mem.setSubComponent("backend", "memHierarchy.simpleMem")
be.addParams({"access_time": "50ns", "mem_size": "2GiB"})

sst.Link("cpu_bus").connect((cpu_if, "lowlink", "1ns"), (bus, "highlink0", "1ns"))
sst.Link("cp_bus").connect((cp_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))
sst.Link("bus_l1").connect((bus, "lowlink0", "1ns"), (l1, "highlink", "1ns"))
sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))
