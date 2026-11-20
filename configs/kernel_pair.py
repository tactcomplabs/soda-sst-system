#
# kernel_pair.py
#
# Two instances of one bambu kernel (the same verilator-sst model, which has its heap at the fixed
# address bambu gave it), or two different kernels, in one memory system, each moved to its own address
# by relocation: both run at the same time on the same L1 and memory, and each checks its own result.
#
#   sst configs/kernel_pair.py -- --device gemm --run-dir build/gemm/exp/output/bambu-devpanda-tb/baseline \
#       --model-dir build/gemm/model [--target0 0x40000000] [--target1 0x50000000]
#   ... --device atax --run-dir <atax>/... --model-dir <atax>/model \
#       --device1 gesummv --run-dir1 <gesummv>/... --model-dir1 <gesummv>/model     (two different kernels)
#
# The model must be one whose VPI accesses go to its own instance (a verilator-sst that sets
# Verilated::threadContextp(ContextP) before them); with the plain one both instances drive one model.
# tests/relocate_test.sh compares each instance's request counts with a single run's.
#
# --run-dir and --model-dir are those of configs/kernel.py. Each instance's window is all of bambu's
# memory image (the heap and the argument data), so the two do not touch each other's data. Without
# relocation both would use the same addresses, and the instances would corrupt each other.
#

import argparse
import os
import sys

import sst

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_model  # noqa: E402  (the kernel's defaults, the same as the C++'s)

parser = argparse.ArgumentParser()
parser.add_argument("--device", required=True, help="device name the model was built with")
parser.add_argument("--run-dir", required=True, help="bambu output directory of the kernel")
parser.add_argument("--model-dir", required=True, help="build_kernel.sh work directory")
parser.add_argument("--device1", help="instance 1's kernel, if it is a different one (then --run-dir1 and --model-dir1 too)")
parser.add_argument("--run-dir1", help="bambu output directory of instance 1's kernel")
parser.add_argument("--model-dir1", help="build_kernel.sh work directory of instance 1's kernel")
parser.add_argument("--target0", type=lambda s: int(s, 0), default=0x40000000, help="where instance 0's memory goes")
parser.add_argument("--target1", type=lambda s: int(s, 0), default=0x50000000, help="where instance 1's memory goes")
parser.add_argument("--clock", default=bambu_model.KERNEL_CLOCK, help="kernel clock (default %s)" % bambu_model.KERNEL_CLOCK)
parser.add_argument("--mem-latency", default="50ns", help="DRAM access time (default 50ns)")
parser.add_argument("--runs", type=int, default=1, help="run each kernel this many times back to back")
parser.add_argument("--max-cycles", type=int, default=bambu_model.MAX_CYCLES)
parser.add_argument("--verbose", type=int, default=0)
args = parser.parse_args(sys.argv[1:])

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_check  # noqa: E402

MEM_START, MEM_END, BACKEND_SIZE = 0x40000000, 0x7FFFFFFF, "1GiB"
# instance 1 is the same kernel as instance 0 unless --device1 says otherwise
device1 = args.device1 or args.device
run_dir1 = args.run_dir1 or args.run_dir
model_dir1 = args.model_dir1 or args.model_dir
if os.path.abspath(model_dir1) == os.path.abspath(args.model_dir):
    bambu_check.check_instances(args.model_dir, [args.target0, args.target1], MEM_START, MEM_END, BACKEND_SIZE, host=True)
else:
    for md, t in ((args.model_dir, args.target0), (model_dir1, args.target1)):
        bambu_check.check(md, MEM_START, MEM_END, BACKEND_SIZE, heap_target=t, host=True)
    bambu_check.check_disjoint([(args.model_dir, args.target0), (model_dir1, args.target1)], host=True)

for md in (args.model_dir, model_dir1):
    bambu_model.add_library(md)


bus = sst.Component("bus", "memHierarchy.Bus")
bus.addParams({"bus_frequency": args.clock})

for i, (device, run_dir, model_dir, target) in enumerate(((args.device, args.run_dir, args.model_dir, args.target0),
                                                          (device1, run_dir1, model_dir1, args.target1))):
    run = os.path.abspath(run_dir)
    # where the kernel was built (--base-address; 0x40000000 by default): its requests below it are
    # ignored, and its window starts there
    heap = bambu_check.heap(model_dir)
    host = sst.Component("kernel%d" % i, "sodakernel.BambuKernelHost")
    host.addParams({
        "verbose": args.verbose,
        "baseAddr": heap[0] if heap else 0x40000000,
        "imageFile": os.path.join(run, "tb_init.mem"),
        "expectedFile": os.path.join(run, "tb_expected.mem"),
        "maxCycles": args.max_cycles,
        "runs": args.runs,
    })
    host.addParams(bambu_check.relocation_params(model_dir, target, host=True))   # all of bambu's image
    host.addParams(dict(zip(("validStart", "validEnd"), bambu_check.valid_range(MEM_START, MEM_END, BACKEND_SIZE))))
    bambu_model.add_model(host, device, model_dir, args.clock)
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
mem.addParams({"clock": "1GHz", "addr_range_start": MEM_START, "addr_range_end": MEM_END, "backing": "malloc",
               "backing_init_zero": True})
mem.setSubComponent("backend", "memHierarchy.simpleMem").addParams({"access_time": args.mem_latency, "mem_size": BACKEND_SIZE})

sst.Link("bus_l1").connect((bus, "lowlink0", "1ns"), (l1, "highlink", "1ns"))
sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))
