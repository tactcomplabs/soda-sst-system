#
# array_kernel.py
#
# A kernel from Calyx or CIRCT (verilator-sst Direct model, scripts/build_calyx_kernel.sh or build_circt_kernel.sh) on a
# memory system with no core, through CalyxKernelHost or CirctKernelHost.
#
#   sst configs/array_kernel.py -- --device dot --element-dir build/calyx-dot/element \
#       --data kernel.futil.data [--expect kernel.expect] [--no-cache] [--mem-latency 50ns]
#
# --data is in the format of Calyx's own input files (the JSON fud2 takes with -s sim.data), --expect the arrays the
# kernel should end with (the JSON of a Calyx test's .expect). Each array is placed at its own cache line from
# 0x40000000, in the order the data file lists them; the host gets those addresses and the two files turned into images
# in the format of bambu's tb_init.mem. An integer argument is given with --scalar.
#

import argparse
import json
import os
import sys

import sst

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_model  # noqa: E402  (the kernel clock default, and SST_LIB_PATH)

parser = argparse.ArgumentParser()
parser.add_argument("--device", required=True, help="device name the model was built with")
parser.add_argument("--element-dir", required=True, help="the kernel's SST element (the build script's out_dir)")
parser.add_argument("--work-dir", default="", help="where the memory images are written (default: the element directory)")
parser.add_argument("--data", required=True, help="Calyx data file: the arrays' initial values")
parser.add_argument("--scalar", action="append", default=[], metavar="NAME=VALUE", help="the value of an integer argument")
parser.add_argument("--expect", default="", help="Calyx expect file: the arrays' final values")
parser.add_argument("--clock", default=bambu_model.KERNEL_CLOCK)
parser.add_argument("--no-cache", action="store_true", help="kernel straight on the memory controller")
parser.add_argument("--l1-requests", type=int, default=-1,
                    help="requests the L1 takes per cycle (default -1: any number, memHierarchy's own default)")
parser.add_argument("--mem-latency", default="50ns", help="DRAM access time (default 50ns)")
parser.add_argument("--max-cycles", type=int, default=bambu_model.MAX_CYCLES)
parser.add_argument("--verbose", type=int, default=0)
args = parser.parse_args(sys.argv[1:])

BASE = 0x40000000
LINE = 64


def to_bytes(values, fmt):
    """An array's values as little-endian bytes; integers only (Calyx's bitnum)."""
    if fmt.get("numeric_type") != "bitnum":
        sys.exit("array_kernel.py: only bitnum arrays are handled, not %s" % fmt.get("numeric_type"))
    width = (fmt["width"] + 7) // 8
    out = bytearray()
    for v in values:
        out += (int(v) & ((1 << (8 * width)) - 1)).to_bytes(width, "little")
    return bytes(out)


def write_image(path, regions):
    """regions: (address, bytes); the m lines of bambu's image format, most significant byte first."""
    with open(path, "w") as f:
        for i, (addr, data) in enumerate(regions):
            f.write("m 0 %d %x %d %s\n" % (i, addr, len(data), data[::-1].hex()))


with open(args.data) as f:
    data = json.load(f)
layout, addr = {}, BASE
for name, mem in data.items():
    layout[name] = addr
    addr += (len(to_bytes(mem["data"], mem["format"])) + LINE - 1) // LINE * LINE

kernel = bambu_model.array_kernel(args.element_dir)
if kernel is None:
    sys.exit("array_kernel.py: no kernel_arguments.json in %s: not a kernel from Calyx or CIRCT" % args.element_dir)
values = dict(layout)
for s in args.scalar:
    name, _, v = s.partition("=")
    values[name] = int(v, 0) & (1 << 64) - 1
missing = [a["name"] for a in kernel["arguments"] if a["name"] not in values]
if missing:
    sys.exit("array_kernel.py: no value for the kernel's %s: arrays come from --data, integers from --scalar" % ", ".join(missing))

work = os.path.abspath(args.work_dir or args.element_dir)
image = os.path.join(work, "kernel_init.mem")
write_image(image, [(layout[n], to_bytes(m["data"], m["format"])) for n, m in data.items()])
expected = ""
if args.expect:
    with open(args.expect) as f:
        exp = json.load(f)
    expected = os.path.join(work, "kernel_expected.mem")
    write_image(expected, [(layout[n], to_bytes(v, data[n]["format"])) for n, v in exp.items()])

host = sst.Component("kernel0", "sodakernel.%sKernelHost" % kernel["component"])
host.addParams({
    "verbose": args.verbose,
    "arguments": ",".join("%s:0x%x" % (a["name"], values[a["name"]]) for a in kernel["arguments"]),
    "imageFile": image,
    "expectedFile": expected,
    "maxCycles": args.max_cycles,
})
bambu_model.add_model(host, args.device, args.element_dir, args.clock, kernel["clock_port"])
host_mem = host.setSubComponent("memory", "memHierarchy.standardInterface")

mem = sst.Component("memory0", "memHierarchy.MemController")
mem.addParams({
    "clock": "1GHz",
    "addr_range_start": BASE,
    "addr_range_end": BASE + (1 << 30) - 1,
    "backing": "malloc",
    "backing_init_zero": True,
})
backend = mem.setSubComponent("backend", "memHierarchy.simpleMem")
backend.addParams({"access_time": args.mem_latency, "mem_size": "1GiB"})

if args.no_cache:
    sst.Link("host_mem").connect((host_mem, "lowlink", "1ns"), (mem, "highlink", "1ns"))
else:
    l1 = sst.Component("l1cache0", "memHierarchy.Cache")
    l1.addParams({
        "cache_frequency": args.clock,
        "access_latency_cycles": 2,
        "cache_size": "16KiB",
        "associativity": 4,
        "cache_line_size": LINE,
        "L1": 1,
        "max_requests_per_cycle": args.l1_requests,
        "replacement_policy": "lru",
        "coherence_protocol": "MESI",
    })
    sst.Link("host_l1").connect((host_mem, "lowlink", "1ns"), (l1, "highlink", "1ns"))
    sst.Link("l1_mem").connect((l1, "lowlink", "10ns"), (mem, "highlink", "10ns"))
