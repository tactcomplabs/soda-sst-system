#
# kernel.py
#
# A bambu kernel (verilator-sst Direct model) on a memory system, through BambuKernelHost.
#
#   sst configs/kernel.py -- --device gemm --model build/gemm/model_dir \
#       --element-dir build/gemm/element [--no-cache] [--mem-latency 50ns]
#
# --model is the kernel's model directory (docs/ModelFormat.md; bambu's tb_init.mem, tb_expected.mem);
# --element-dir is its SST element (scripts/prepare_kernel.sh's element/).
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
parser.add_argument("--clock", default=bambu_model.KERNEL_CLOCK, help="kernel clock (default %s)" % bambu_model.KERNEL_CLOCK)
parser.add_argument("--no-cache", action="store_true", help="kernel straight on the memory controller")
parser.add_argument("--mem-latency", default="50ns", help="DRAM access time (default 50ns)")
parser.add_argument("--read-size", type=int, default=0, help="1: use the size the kernel gives for reads")
parser.add_argument("--queue-size", type=int, default=bambu_model.QUEUE_SIZE,
                    help="requests a memory channel may have waiting (default 4, bambu's testbench QUEUE_SIZE): the memory side's model")
parser.add_argument("--ideal-latency", type=int, default=-1,
                    help="serve memory from the host (ideal memory, no memory system); 0 is the timing of bambu's own testbench")
parser.add_argument("--runs", type=int, default=1, help="run the kernel this many times back to back")
parser.add_argument("--max-cycles", type=int, default=bambu_model.MAX_CYCLES)
parser.add_argument("--heap-target", type=lambda s: int(s, 0), default=None,
                    help="move all of bambu's memory image (the heap and the argument data, from 0x40000000) to this address")
parser.add_argument("--stats-file", default="", help="write the kernel statistics (cycles, reads, writes, ...) to this CSV file")
parser.add_argument("--verbose", type=int, default=0)
args = parser.parse_args(sys.argv[1:])

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_check  # noqa: E402
import bambu_stats  # noqa: E402

if args.stats_file:
    bambu_stats.output(args.stats_file)

bambu_model.add_library(args.element_dir)

run = os.path.abspath(args.model)

# the memory is the 1 GiB window that holds bambu's image: from where the kernel was built (--base-address,
# 0x40000000 by default; BAMBU_BASE_ADDRESS in the flow), rounded down to 1 GiB
heap = bambu_check.heap(args.element_dir)
KERNEL_BASE = heap[0] if heap else 0x40000000
MEM_START = KERNEL_BASE & ~0x3FFFFFFF
MEM_END = MEM_START + (1 << 30) - 1
BACKEND_SIZE = "1GiB"
bambu_check.check(args.element_dir, MEM_START, MEM_END, BACKEND_SIZE, heap_target=args.heap_target, host=True)

host = sst.Component("kernel0", "sodakernel.BambuKernelHost")
if args.stats_file:
    bambu_stats.enable(host)
host.addParams({
    "verbose": args.verbose,
    "imageFile": os.path.join(run, "tb_init.mem"),
    "expectedFile": os.path.join(run, "tb_expected.mem"),
    "readSize": args.read_size,
    "queueSize": args.queue_size,
    "maxCycles": args.max_cycles,
    "runs": args.runs,
    "idealLatency": args.ideal_latency,
    "baseAddr": KERNEL_BASE,
})
host.addParams(dict(zip(("validStart", "validEnd"), bambu_check.valid_range(MEM_START, MEM_END, BACKEND_SIZE))))
if args.heap_target is not None:
    host.addParams(bambu_check.relocation_params(args.element_dir, args.heap_target, host=True))   # all of the image
bambu_model.add_model(host, args.device, args.element_dir, args.clock)
host_mem = host.setSubComponent("memory", "memHierarchy.standardInterface")

mem = sst.Component("memory0", "memHierarchy.MemController")
mem.addParams({
    "clock": "1GHz",
    "addr_range_start": MEM_START,
    "addr_range_end": MEM_END,
    "backing": "malloc",
    "backing_init_zero": True,     # the kernel's own memory starts zero (docs/OwnSystem.md)
})
backend = mem.setSubComponent("backend", "memHierarchy.simpleMem")
backend.addParams({"access_time": args.mem_latency, "mem_size": BACKEND_SIZE})

if args.no_cache:
    sst.Link("host_mem").connect((host_mem, "lowlink", "1ns"), (mem, "highlink", "1ns"))
else:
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
    sst.Link("host_l1").connect((host_mem, "lowlink", "1ns"), (l1, "highlink", "1ns"))
    sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))
