#
# kernel_pair.py
#
# Two instances of one bambu kernel (the same verilator-sst model, which has its heap at the fixed
# address bambu gave it), or two different kernels, in one memory system, each moved to its own address
# by relocation: both run at the same time on the same L1 and memory, and each checks its own result.
#
#   sst configs/kernel_pair.py -- --device gemm --model build/gemm/model_dir \
#       --element-dir build/gemm/element [--target0 0x40000000] [--target1 0x50000000]
#   ... --device atax --model <atax>/model_dir --element-dir <atax>/element \
#       --device1 gesummv --model1 <gesummv>/model_dir --element-dir1 <gesummv>/element     (two different kernels)
#
# The model must be one whose VPI accesses go to its own instance (a verilator-sst that sets
# Verilated::threadContextp(ContextP) before them); with the plain one both instances drive one model.
# tests/relocate_test.sh compares each instance's request counts with a single run's.
#
# --model and --element-dir are those of configs/kernel.py. Each instance's window is all of bambu's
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
parser.add_argument("--model", required=True, help="the kernel's model directory (docs/ModelFormat.md)")
parser.add_argument("--element-dir", required=True, help="the kernel's SST element (prepare_kernel.sh's element/)")
parser.add_argument("--device1", help="instance 1's kernel, if it is a different one (then --model1 and --element-dir1 too)")
parser.add_argument("--model1", help="the model directory of instance 1's kernel (docs/ModelFormat.md)")
parser.add_argument("--element-dir1", help="the SST element of instance 1's kernel (prepare_kernel.sh's element/)")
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
model_dir1 = args.model1 or args.model
element_dir1 = args.element_dir1 or args.element_dir
if os.path.abspath(element_dir1) == os.path.abspath(args.element_dir):
    bambu_check.check_instances(args.element_dir, [args.target0, args.target1], MEM_START, MEM_END, BACKEND_SIZE, host=True)
else:
    for md, t in ((args.element_dir, args.target0), (element_dir1, args.target1)):
        bambu_check.check(md, MEM_START, MEM_END, BACKEND_SIZE, heap_target=t, host=True)
    bambu_check.check_disjoint([(args.element_dir, args.target0), (element_dir1, args.target1)], host=True)

for md in (args.element_dir, element_dir1):
    bambu_model.add_library(md)


bus = sst.Component("bus", "memHierarchy.Bus")
bus.addParams({"bus_frequency": args.clock})

for i, (device, model_dir, element_dir, target) in enumerate(((args.device, args.model, args.element_dir, args.target0),
                                                          (device1, model_dir1, element_dir1, args.target1))):
    run = os.path.abspath(model_dir)
    # where the kernel was built (--base-address; 0x40000000 by default): its requests below it are
    # ignored, and its window starts there
    heap = bambu_check.heap(element_dir)
    host = sst.Component("kernel%d" % i, "sodakernel.BambuKernelHost")
    host.addParams({
        "verbose": args.verbose,
        "baseAddr": heap[0] if heap else 0x40000000,
        "imageFile": os.path.join(run, "tb_init.mem"),
        "expectedFile": os.path.join(run, "tb_expected.mem"),
        "maxCycles": args.max_cycles,
        "runs": args.runs,
    })
    host.addParams(bambu_check.relocation_params(element_dir, target, host=True))   # all of bambu's image
    host.addParams(dict(zip(("validStart", "validEnd"), bambu_check.valid_range(MEM_START, MEM_END, BACKEND_SIZE))))
    bambu_model.add_model(host, device, element_dir, args.clock)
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
