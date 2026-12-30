#
# rev_system.py
#
# A Rev core with a bambu kernel as its coprocessor. The kernel has a memory port of its own, joined
# to the core's at one L1:
#
#   Rev core ── RevBasicMemCtrl ── std interface ──┐
#                                                  ├── bus ── L1 ── memory
#   kernel (coprocessor) ──────── std interface ───┘
#
# The kernel's addresses are the program's: Rev passes its virtual addresses straight to
# memHierarchy, and the kernel's own heap (0x40000000 and up for bambu's default base address) is
# just memory above the program's stack.
#
#   sst configs/rev_system.py -- --exe sw/rev/gemm.exe --device gemm --element-dir build/gemm/element
#
# --calyx: the kernel is a Calyx one (scripts/build_calyx_kernel.sh; docs/HLSGenerators.md) in the same system.
#

import argparse
import os
import sys

import sst

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_model  # noqa: E402  (the kernel's defaults, the same as the C++'s)

parser = argparse.ArgumentParser()
parser.add_argument("--exe", required=True, help="Rev (riscv64) static executable")
parser.add_argument("--device", required=True, help="kernel device name (gemm)")
parser.add_argument("--element-dir", required=True, help="the kernel's SST element (prepare_kernel.sh's element/)")
parser.add_argument("--machine", default="RV64GC_Xcoproc", help="the core's extensions (RV64GC_Zicntr_Xcoproc for a program that reads rdcycle)")
parser.add_argument("--cpu-clock", default="2.0GHz")
parser.add_argument("--kernel-clock", default=bambu_model.KERNEL_CLOCK)
parser.add_argument("--mem-latency", default="50ns", help="DRAM access time")
parser.add_argument("--globals", default="", help="the kernel's constants, in bambu's testbench image format (gen_driver.py writes it)")
parser.add_argument("--verbose", type=int, default=0, help="verbosity of the coprocessor")
parser.add_argument("--max-cycles", type=int, default=bambu_model.MAX_CYCLES, help="kernel cycle limit")
parser.add_argument("--heap-target", type=lambda s: int(s, 0), default=None,
                    help="move the kernel's own memory (default 0x40000000) to this address at run time")
parser.add_argument("--read-size", type=int, default=1, help="1 (default): the kernel reads the size it asks for; 0: the channel width (8 bytes), as bambu's testbench does")
parser.add_argument("--queue-size", type=int, default=bambu_model.QUEUE_SIZE,
                    help="requests a memory channel may have waiting (default 4, bambu's testbench QUEUE_SIZE): the memory side's model")
parser.add_argument("--valid-range", default="", help="FIRST,LAST: the addresses the kernel may access, in place of the memory's own range (to try the run-time check)")
parser.add_argument("--mem-end", type=lambda s: int(s, 0), default=0x7FFFFFFF,
                    help="the memory controller's last address (raise it, and --backend-size, for a kernel memory above 2 GiB)")
parser.add_argument("--mem-size", type=lambda s: int(s, 0), default=1 << 30,
                    help="Rev's own memSize (the stack ends at its top); the kernel's memory must be above it or clear of the stack")
parser.add_argument("--max-heap", type=lambda s: int(s, 0), default=None,
                    help="Rev's maxHeapSize, the heap segment above the program's static data (default memSize / 4)")
parser.add_argument("--backend-size", default="2GiB", help="the memory backend's mem_size")
parser.add_argument("--stats-file", default="", help="write the kernel statistics (cycles, reads, writes, ...) to this CSV file")
parser.add_argument("--calyx", action="store_true", help="the kernel is a Calyx one (build_calyx_kernel.sh's element); it has no memory of its own, so --heap-target, --globals, --read-size and --queue-size do not apply")
args = parser.parse_args(sys.argv[1:])
if args.calyx and (args.heap_target is not None or args.globals):
    sys.exit("rev_system.py: --heap-target and --globals are for bambu's kernels, not with --calyx")

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_stats  # noqa: E402

if args.stats_file:
    bambu_stats.output(args.stats_file)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_check  # noqa: E402  (the kernel's memory against the system's, before the run)
import bambu_rev  # noqa: E402  (add_kernel attaches the kernel to the core)

# The kernel's heap (0x40000000 and up, 0x61000 bytes for gemm rounded to pages, unless it was synthesised with another
# --base-address) must be above Rev's memSize and inside both MEM_END and the backend's mem_size
# below; docs/Addressing.md, "Where the heap can go".
MEM_END = args.mem_end
mem_size = args.mem_size   # Rev's memory model; its stack ends just below it (0x40000000 for 1 GiB)
BACKEND_SIZE = args.backend_size
if not args.calyx:   # a Calyx kernel has no memory of its own
    bambu_check.check(args.element_dir, 0, MEM_END, BACKEND_SIZE, rev_mem_size=mem_size, heap_target=args.heap_target,
                      rev_exe=args.exe, rev_max_heap=args.max_heap)

cpu = sst.Component("cpu", "revcpu.RevCPU")
cpu.addParams({
    "verbose": 0,
    "numCores": 1,
    "clock": args.cpu_clock,
    "memSize": mem_size,
    "machine": "[0:%s]" % args.machine,
    "startAddr": "[0:0x00000000]",
    "memCost": "[0:1:10]",
    "program": os.path.abspath(args.exe),
    "enableMemH": 1,
    "splash": 0,
})
if args.max_heap is not None:
    cpu.addParam("maxHeapSize", args.max_heap)
ctrl = cpu.setSubComponent("memory", "revcpu.RevBasicMemCtrl")
ctrl.addParams({"clock": args.cpu_clock, "max_loads": 64, "max_stores": 64, "ops_per_cycle": 2})
cpu_if = ctrl.setSubComponent("memIface", "memHierarchy.standardInterface")

valid_range = (tuple(int(x, 0) for x in args.valid_range.split(",")) if args.valid_range
               else bambu_check.valid_range(0, MEM_END, BACKEND_SIZE))
common = dict(kernel_clock=args.kernel_clock, verbose=args.verbose, max_cycles=args.max_cycles,
              stats=bool(args.stats_file), valid_range=valid_range)
if args.calyx:
    cp_if = bambu_rev.add_calyx_kernel(cpu, args.device, args.element_dir, **common)
else:
    cp_if = bambu_rev.add_kernel(cpu, args.device, args.element_dir, globals_file=args.globals or None,
                                 read_size=args.read_size, queue_size=args.queue_size,
                                 heap_target=args.heap_target, **common)

bus = sst.Component("bus", "memHierarchy.Bus")
bus.addParams({"bus_frequency": args.cpu_clock})

l1 = sst.Component("l1cache", "memHierarchy.Cache")
l1.addParams({
    "access_latency_cycles": "4",
    "cache_frequency": args.cpu_clock,
    "replacement_policy": "lru",
    "coherence_protocol": "MESI",
    "associativity": "4",
    "cache_line_size": "64",
    "L1": "1",
    "cache_size": "16KiB",
})

mem = sst.Component("memory", "memHierarchy.MemController")
mem.addParams({"clock": args.cpu_clock, "addr_range_start": 0, "addr_range_end": MEM_END,
               "backing": "malloc", "backing_init_zero": True})
be = mem.setSubComponent("backend", "memHierarchy.simpleMem")
be.addParams({"access_time": args.mem_latency, "mem_size": BACKEND_SIZE})

sst.Link("cpu_bus").connect((cpu_if, "lowlink", "1ns"), (bus, "highlink0", "1ns"))
sst.Link("cp_bus").connect((cp_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))
sst.Link("bus_l1").connect((bus, "lowlink0", "1ns"), (l1, "highlink", "1ns"))
sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))
