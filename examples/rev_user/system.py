#
# system.py -- an SST system of your own with a bambu kernel on a Rev core
#
# This is the configuration a user of the kernel writes, here with settings different from
# configs/rev_system.py (slower core, bigger and wider L1, slower memory, a 500 MHz kernel) to show
# that nothing but bambu_rev.add_kernel is specific to the kernel:
#
#   Rev core ── RevBasicMemCtrl ── std interface ──┐
#                                                  ├── bus ── L1 ── memory
#   kernel (coprocessor) ──────── std interface ───┘
#
#   sst examples/rev_user/system.py -- --exe gemm_chain.exe --device gemm --element-dir build/gemm/element
#
import argparse
import os
import sys

import sst

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "configs"))
import bambu_check  # noqa: E402
import bambu_rev  # noqa: E402
import bambu_stats  # noqa: E402

parser = argparse.ArgumentParser()
parser.add_argument("--exe", required=True)
parser.add_argument("--device", required=True)
parser.add_argument("--element-dir", required=True)
parser.add_argument("--globals", default="", help="the kernel's constants, if it has some (<kernel>_globals.mem)")
parser.add_argument("--stats-file", default="", help="write the statistics of the kernel, the L1 and the memory to this CSV file")
args = parser.parse_args(sys.argv[1:])
if args.stats_file:
    bambu_stats.output(args.stats_file)        # before the components are made

CORE_CLOCK = "1.5GHz"
MEM_SIZE = 1 << 30        # Rev's memSize
MEM_END = 0x7FFFFFFF      # the memory controller's range is 0 to this
BACKEND_SIZE = "2GiB"
# the kernel's own memory must be inside the memory and above Rev's memSize (docs/Addressing.md)
bambu_check.check(args.element_dir, 0, MEM_END, BACKEND_SIZE, rev_mem_size=MEM_SIZE, rev_exe=args.exe)

# the core: memHierarchy for its memory, and a stack that ends below the kernel's own memory
cpu = sst.Component("cpu", "revcpu.RevCPU")
cpu.addParams({
    "verbose": 0, "numCores": 1, "clock": CORE_CLOCK, "memSize": MEM_SIZE,
    "machine": "[0:RV64GC_Xcoproc]", "startAddr": "[0:0x00000000]", "memCost": "[0:1:10]",
    "program": os.path.abspath(args.exe), "enableMemH": 1, "splash": 0,
})
ctrl = cpu.setSubComponent("memory", "revcpu.RevBasicMemCtrl")
ctrl.addParams({"clock": CORE_CLOCK, "max_loads": 64, "max_stores": 64, "ops_per_cycle": 2})
core_if = ctrl.setSubComponent("memIface", "memHierarchy.standardInterface")

# the kernel, a coprocessor of the core with a memory interface of its own
kernel_if = bambu_rev.add_kernel(cpu, args.device, args.element_dir, kernel_clock="500MHz",
                                 globals_file=args.globals or None, stats=bool(args.stats_file),
                                 valid_range=bambu_check.valid_range(0, MEM_END, BACKEND_SIZE))

# both interfaces on one bus, in front of one L1: what the core writes is what the kernel reads
bus = sst.Component("bus", "memHierarchy.Bus")
bus.addParams({"bus_frequency": CORE_CLOCK})
l1 = sst.Component("l1cache", "memHierarchy.Cache")
l1.addParams({"access_latency_cycles": "3", "cache_frequency": CORE_CLOCK, "replacement_policy": "lru",
              "coherence_protocol": "MESI", "associativity": "8", "cache_line_size": "64", "L1": "1",
              "cache_size": "32KiB"})

# memory: the range covers the kernel's own memory (0x40000000 and up) and starts zeroed
mem = sst.Component("memory", "memHierarchy.MemController")
mem.addParams({"clock": CORE_CLOCK, "addr_range_start": 0, "addr_range_end": MEM_END,
               "backing": "malloc", "backing_init_zero": True})
mem.setSubComponent("backend", "memHierarchy.simpleMem").addParams({"access_time": "80ns", "mem_size": BACKEND_SIZE})

sst.Link("core_bus").connect((core_if, "lowlink", "1ns"), (bus, "highlink0", "1ns"))
sst.Link("kernel_bus").connect((kernel_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))
sst.Link("bus_l1").connect((bus, "lowlink0", "1ns"), (l1, "highlink", "1ns"))
sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))

# statistics of the other components go in the same CSV, enabled per component (by type or for all
# components gives an empty file with SST 16.0)
if args.stats_file:
    bambu_stats.enable_component(l1, ["CacheHits", "CacheMisses"])
    bambu_stats.enable_component(mem)
