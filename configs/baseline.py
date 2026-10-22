#
# baseline.py
#
# The memory system every later configuration builds on, with no accelerator yet: a traffic
# generator standing in for a core, one private L1, and a DRAM-backed memory controller.
# It checks that the SST install and its elements work, and gives the cycle/latency numbers the
# accelerator configurations are compared against.
#
#   sst configs/baseline.py
#

import sst

CORE_CLOCK = "2GHz"

core = sst.Component("core0", "miranda.BaseCPU")
core.addParams({
    "verbose": 0,
    "clock": CORE_CLOCK,
    "maxmemreqpending": 8,
    "generator": "miranda.STREAMBenchGenerator",
    "generatorParams.verbose": 0,
    "generatorParams.n": 256,
    "generatorParams.operandwidth": 8,
})
core_mem = core.setSubComponent("memory", "memHierarchy.standardInterface")

l1 = sst.Component("l1cache0", "memHierarchy.Cache")
l1.addParams({
    "cache_frequency": CORE_CLOCK,
    "access_latency_cycles": 2,
    "cache_size": "16KiB",
    "associativity": 4,
    "cache_line_size": 64,
    "L1": 1,
    "replacement_policy": "lru",
    "coherence_protocol": "MESI",
})

mem = sst.Component("memory0", "memHierarchy.MemController")
mem.addParams({
    "clock": "1GHz",
    "addr_range_end": 0x3FFFFFFF,
})
backend = mem.setSubComponent("backend", "memHierarchy.simpleMem")
backend.addParams({"access_time": "50ns", "mem_size": "1GiB"})

sst.Link("core_l1").connect((core_mem, "lowlink", "1ns"), (l1, "highlink", "1ns"))
sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))

sst.setStatisticLoadLevel(4)
sst.setStatisticOutput("sst.statOutputConsole")
for stat in ("CacheHits", "CacheMisses", "GetS_recv", "Write_recv"):
    l1.enableStatistics([stat])
