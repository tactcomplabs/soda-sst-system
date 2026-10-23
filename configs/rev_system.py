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
#   sst configs/rev_system.py -- --exe sw/rev/gemm.exe --device gemm --model-dir build/gemm/model
#

import argparse
import os
import sys

import sst

parser = argparse.ArgumentParser()
parser.add_argument("--exe", required=True, help="Rev (riscv64) static executable")
parser.add_argument("--device", required=True, help="kernel device name (gemm)")
parser.add_argument("--model-dir", required=True, help="build_kernel.sh work directory of the kernel")
parser.add_argument("--cpu-clock", default="2.0GHz")
parser.add_argument("--kernel-clock", default="1GHz")
parser.add_argument("--mem-latency", default="50ns", help="DRAM access time")
parser.add_argument("--globals", default="", help="the kernel's constants, in bambu's testbench image format (gen_driver.py writes it)")
parser.add_argument("--verbose", type=int, default=0, help="verbosity of the coprocessor")
parser.add_argument("--max-cycles", type=int, default=200000000, help="kernel cycle limit")
args = parser.parse_args(sys.argv[1:])

md = os.path.abspath(args.model_dir)
libs = [p for p in os.environ.get("SST_LIB_PATH", "").split(":") if p]
libs += [os.path.join(md, "build"), os.path.join(md, "build", "verilator-sst-element")]
os.environ["SST_LIB_PATH"] = ":".join(libs)

MEM_END = 0x7FFFFFFF
mem_size = 1 << 30   # Rev's memory model; its stack ends just below 0x40000000

cpu = sst.Component("cpu", "revcpu.RevCPU")
cpu.addParams({
    "verbose": 0,
    "numCores": 1,
    "clock": args.cpu_clock,
    "memSize": mem_size,
    "machine": "[0:RV64GC]",
    "startAddr": "[0:0x00000000]",
    "memCost": "[0:1:10]",
    "program": os.path.abspath(args.exe),
    "enableMemH": 1,
    "enableCoProc": 1,
    "splash": 0,
})
ctrl = cpu.setSubComponent("memory", "revcpu.RevBasicMemCtrl")
ctrl.addParams({"clock": args.cpu_clock, "max_loads": 64, "max_stores": 64, "ops_per_cycle": 2})
cpu_if = ctrl.setSubComponent("memIface", "memHierarchy.standardInterface")

cp = cpu.setSubComponent("co_proc", "sodarev.BambuKernelRevCoProc")
cp.addParams({"verbose": args.verbose, "clockFreq": args.kernel_clock, "maxCycles": args.max_cycles})
if args.globals:
    cp.addParams({"globalsFile": os.path.abspath(args.globals)})
model = cp.setSubComponent("model", f"verilatorsst{args.device}Direct.VerilatorSST{args.device}Direct")
model.addParams({"clockPort": "clock", "clockFreq": args.kernel_clock, "useVPI": 1})
cp_if = cp.setSubComponent("memory", "memHierarchy.standardInterface")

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
be.addParams({"access_time": args.mem_latency, "mem_size": "2GiB"})

sst.Link("cpu_bus").connect((cpu_if, "lowlink", "1ns"), (bus, "highlink0", "1ns"))
sst.Link("cp_bus").connect((cp_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))
sst.Link("bus_l1").connect((bus, "lowlink0", "1ns"), (l1, "highlink", "1ns"))
sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))
