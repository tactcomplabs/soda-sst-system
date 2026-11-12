#
# kernel_pair.py
#
# Two instances of one bambu kernel (the same verilator-sst model, which has its heap at the fixed
# address bambu gave it) in one memory system, each moved to its own address by relocation: both
# run at the same time on the same L1 and memory, and each checks its own result.
#
#   sst configs/kernel_pair.py -- --device gemm --run-dir build/gemm/exp/output/bambu-devpanda-tb/baseline \
#       --model-dir build/gemm/model [--target0 0x40000000] [--target1 0x50000000]
#
# The model must be one whose VPI accesses go to its own instance (a verilator-sst that sets
# Verilated::threadContextp(ContextP) before them); with the plain one both instances drive one model.
# scripts/relocate_test.sh compares each instance's request counts with a single run's.
#
# --run-dir and --model-dir are those of configs/kernel.py. Each instance's window is all of bambu's
# memory image (the heap and the argument data), so the two do not touch each other's data. Without
# relocation both would use the same addresses, and the instances would corrupt each other.
#

import argparse
import os
import sys

import sst

parser = argparse.ArgumentParser()
parser.add_argument("--device", required=True, help="device name the model was built with")
parser.add_argument("--run-dir", required=True, help="bambu output directory of the kernel")
parser.add_argument("--model-dir", required=True, help="build_kernel.sh work directory")
parser.add_argument("--target0", type=lambda s: int(s, 0), default=0x40000000, help="where instance 0's memory goes")
parser.add_argument("--target1", type=lambda s: int(s, 0), default=0x50000000, help="where instance 1's memory goes")
parser.add_argument("--clock", default="1GHz", help="kernel clock (default 1GHz)")
parser.add_argument("--mem-latency", default="50ns", help="DRAM access time (default 50ns)")
parser.add_argument("--runs", type=int, default=1, help="run each kernel this many times back to back")
parser.add_argument("--max-cycles", type=int, default=200000000)
parser.add_argument("--verbose", type=int, default=0)
args = parser.parse_args(sys.argv[1:])

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_check  # noqa: E402

MEM_START, MEM_END, BACKEND_SIZE = 0x40000000, 0x7FFFFFFF, "1GiB"
bambu_check.check_instances(args.model_dir, [args.target0, args.target1], MEM_START, MEM_END, BACKEND_SIZE, host=True)

libs = [p for p in os.environ.get("SST_LIB_PATH", "").split(":") if p]
libs.append(os.path.join(os.path.abspath(args.model_dir), "build"))
libs.append(os.path.join(os.path.abspath(args.model_dir), "build", "verilator-sst-element"))
os.environ["SST_LIB_PATH"] = ":".join(libs)

run = os.path.abspath(args.run_dir)

bus = sst.Component("bus", "memHierarchy.Bus")
bus.addParams({"bus_frequency": args.clock})

for i, target in enumerate((args.target0, args.target1)):
    host = sst.Component("kernel%d" % i, "sodakernel.BambuKernelHost")
    host.addParams({
        "verbose": args.verbose,
        "clockFreq": args.clock,
        "imageFile": os.path.join(run, "tb_init.mem"),
        "expectedFile": os.path.join(run, "tb_expected.mem"),
        "maxCycles": args.max_cycles,
        "runs": args.runs,
        "relocateTo": target,   # the window is all of the image, from 0x40000000
    })
    host.addParams(dict(zip(("validStart", "validEnd"), bambu_check.valid_range(MEM_START, MEM_END, BACKEND_SIZE))))
    model = host.setSubComponent("model", f"verilatorsst{args.device}Direct.VerilatorSST{args.device}Direct")
    model.addParams({"clockPort": "clock", "clockFreq": args.clock, "useVPI": 1})
    iface = host.setSubComponent("memory", "memHierarchy.standardInterface")
    sst.Link("kernel%d_bus" % i).connect((iface, "lowlink", "1ns"), (bus, "highlink%d" % i, "1ns"))

l1 = sst.Component("l1cache0", "memHierarchy.Cache")
l1.addParams({
    "cache_frequency": args.clock,
    "access_latency_cycles": 2,
    "cache_size": "16KiB",
    "associativity": 4,
    "cache_line_size": 64,
    "L1": 1,
    "replacement_policy": "lru",
    "coherence_protocol": "MESI",
})
mem = sst.Component("memory0", "memHierarchy.MemController")
mem.addParams({"clock": "1GHz", "addr_range_start": MEM_START, "addr_range_end": MEM_END, "backing": "malloc"})
mem.setSubComponent("backend", "memHierarchy.simpleMem").addParams({"access_time": args.mem_latency, "mem_size": BACKEND_SIZE})

sst.Link("bus_l1").connect((bus, "lowlink0", "1ns"), (l1, "highlink", "1ns"))
sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))
