#
# system.py
#
# One Vanadis (RISC-V) core with its caches, MMU and memory, running a program, and optionally a
# bambu kernel attached to it as a RoCC accelerator. The structure follows SST's own
# vanadis/tests/rocc_vanadis.py; with --cores N each further core is a copy of core 0 (without the
# kernels), its L2 on the same router:
#
#   core ── processor bus ── data TLB ── L1D ──┐
#     │          │                             ├── bus ── L2 ── router ── directory ── memory
#     │       kernel (RoCC)         core ── instruction TLB ── L1I ──┘
#
# The kernel shares the core's data TLB and caches, so the program's pointers are the kernel's
# pointers and what the core has just written (still in a cache) is what the kernel reads.
#
# A kernel may be a Calyx one (scripts/build_calyx_kernel.sh; docs/HLSGenerators.md): its element directory says so, and
# bambu's and Calyx's can be on the same core.
#
#   sst configs/system.py -- --exe sw/gemm [--device gemm --element-dir build/gemm/element]
#

import argparse
import os
import sys

import sst

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_model  # noqa: E402  (the kernel's defaults, the same as the C++'s)

parser = argparse.ArgumentParser()
parser.add_argument("--exe", required=True, action="append",
                    help="RISC-V (riscv64) static executable to run; with --per-core, give it once per core for a "
                         "different program in each process (process p runs the p-th), for example each driving a "
                         "different one of the kernels that every core has")
parser.add_argument("--device", help="kernel device name (gemm): attaches the kernel as a RoCC accelerator")
parser.add_argument("--element-dir", help="the kernel's SST element (prepare_kernel.sh's element/)")
parser.add_argument("--kernel", action="append", default=[],
                    help="another kernel, DEVICE:ELEMENT_DIR[:HEAP_TARGET], on the next RoCC unit (custom-1, then custom-2, custom-3; up to 3)")
parser.add_argument("--heap-target", type=lambda s: int(s, 0), default=None,
                    help="move the kernel's own memory (default 0x40000000) to this address at run time; link the program with -Wl,--defsym=KHEAP=<address> and sw/link.ld (docs/Addressing.md)")
parser.add_argument("--read-size", type=int, default=1, help="1 (default): the kernel reads the size it asks for; 0: the channel width (8 bytes), as bambu's testbench does")
parser.add_argument("--queue-size", type=int, default=bambu_model.QUEUE_SIZE,
                    help="requests a memory channel may have waiting (default 4, bambu's testbench QUEUE_SIZE): the memory side's model")
parser.add_argument("--cores", type=int, default=1,
                    help="Vanadis cores, each with its own L1s and L2 on the router to the directory (default 1); the kernels are on core 0 "
                         "(every core with --per-core). OMP_NUM_THREADS is set to this; a program with more threads needs a libc with threads (riscv64-linux-musl)")
parser.add_argument("--per-core", action="store_true",
                    help="every core runs its own copy of --exe, as its own process (pids 100 to 100 + cores - 1, output in stdout-<pid>; "
                         "the OS picks which core each gets, so use --stats-file, by core, for numbers per core), "
                         "with its own copy of the kernels on its RoCC units")
parser.add_argument("--cpu-clock", default="2.3GHz")
parser.add_argument("--kernel-clock", default=bambu_model.KERNEL_CLOCK)
parser.add_argument("--stop-at", default="0 ns", help="stop the simulation at this time (0 ns: when the program exits)")
parser.add_argument("--verbose", type=int, default=0, help="verbosity of the core and the OS")
parser.add_argument("--max-cycles", type=int, default=bambu_model.MAX_CYCLES, help="kernel cycle limit")
parser.add_argument("--stats-file", default="", help="write the kernel statistics (cycles, reads, writes, ...) and each core's L2 "
                                                     "misses (cpu<c>.l2cache, CacheMisses) to this CSV file")
parser.add_argument("--l2-ways", type=int, default=16,
                    help="each L2's associativity (default 16). Its size stays 1 MB; at 256 its 64 sets are one page's "
                         "worth, so where the OS puts a process's pages cannot crowd a set (configs/README.md, --per-core)")
args = parser.parse_args(sys.argv[1:])
if args.cores < 1:
    sys.exit("--cores must be at least 1")
if len(args.exe) > 1 and not (args.per_core and len(args.exe) == args.cores):
    sys.exit("several --exe need --per-core and one per core (%d given, %d cores)" % (len(args.exe), args.cores))

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_check  # noqa: E402
import bambu_stats  # noqa: E402

if args.stats_file:
    bambu_stats.output(args.stats_file)

# the kernels: --device is the first (custom-0), each --kernel the next (custom-1, ...)
kernels = []
if args.device:
    kernels.append({"device": args.device, "element_dir": args.element_dir, "heap_target": args.heap_target})
for spec in args.kernel:
    f = spec.split(":")
    kernels.append({"device": f[0], "element_dir": f[1], "heap_target": int(f[2], 0) if len(f) > 2 and f[2] else None})
if len(kernels) > 4:
    sys.exit("a Vanadis core has four RoCC units (custom-0 to custom-3): at most four kernels")
for unit, k in enumerate(kernels):
    if not k["element_dir"]:
        sys.exit("--element-dir is needed with --device (and DEVICE:ELEMENT_DIR with --kernel)")
    k["memories"] = bambu_model.calyx_memories(k["element_dir"])   # None: a bambu kernel
    if k["memories"] is not None:   # it has no memory of its own to map, check or move
        if k["heap_target"] is not None:
            sys.exit("%s is a Calyx kernel: it has no memory of its own to move with a heap target" % k["device"])
        continue
    # the program must map the kernel's memory, where it is or where relocation puts it (sw/link.ld)
    for exe in args.exe:
        bambu_check.check_program(k["element_dir"], exe, k["heap_target"], unit)
bambu_check.check_disjoint([(k["element_dir"], k["heap_target"]) for k in kernels if k["memories"] is None])
for k in kernels:
    bambu_model.add_library(k["element_dir"])

cpu_clock = args.cpu_clock
protocol = "MESI"
phys_mem = "4GiB"

sst.setProgramOption("timebase", "1ps")
sst.setProgramOption("stop-at", args.stop_at)

# ---------------------------------------------------------------- parameters
osParams = {
    "dbgLevel": args.verbose, "dbgMask": 8, "cores": args.cores, "hardwareThreadCount": 1,
    "page_size": 4096, "physMemSize": phys_mem, "useMMU": True,
}
# the loader puts the program headers (and the stack above them) above the 256 MiB heap that follows
# the program's highest segment; a program with the kernel's memory linked high needs them moved
# one address for every process: the highest any of the programs needs
phdr = max(bambu_check.vanadis_phdr_address(exe) for exe in args.exe)
if phdr != bambu_check.VANADIS_PHDR:
    osParams["program_header_address"] = phdr
def process(exe):
    return {"env_count": 1, "env0": "OMP_NUM_THREADS=%d" % (1 if args.per_core else args.cores),
            "exe": os.path.abspath(exe), "arg0": os.path.basename(exe), "argc": 1}
# with one hardware thread per core, each process gets a core of its own; the OS chooses which (not in pid order)
processes = args.cores if args.per_core else 1
cpuParams = {
    "clock": cpu_clock, "verbose": args.verbose, "hardware_threads": 1,
    "physical_fp_registers": 168, "physical_integer_registers": 180,
    "integer_arith_cycles": 2, "integer_arith_units": 2, "fp_arith_cycles": 8, "fp_arith_units": 2,
    "branch_unit_cycles": 2, "reorder_slots": 64, "decodes_per_cycle": 4, "issues_per_cycle": 4,
    "retires_per_cycle": 4, "pause_when_retire_address": 0, "core_id": 0,
}
lsqParams = {"verbose": args.verbose, "address_mask": 0xFFFFFFFF, "max_stores": 8, "max_loads": 16}
l1d = {"access_latency_cycles": "2", "cache_frequency": cpu_clock, "replacement_policy": "lru",
       "coherence_protocol": protocol, "associativity": "8", "cache_line_size": "64",
       "cache_size": "32 KB", "L1": "1"}
l1i = dict(l1d, prefetcher="cassini.NextBlockPrefetcher", **{"prefetcher.reach": 1})
l2 = {"access_latency_cycles": "14", "cache_frequency": cpu_clock, "replacement_policy": "lru",
      "coherence_protocol": protocol, "associativity": str(args.l2_ways), "cache_line_size": "64",
      "cache_size": "1MB", "mshr_latency_cycles": 3}
osl1 = dict(l1d)
tlbParams = {"debug_level": 0, "hit_latency": 1, "num_hardware_threads": 1,
             "num_tlb_entries_per_thread": 64, "tlb_set_size": 4}

# ---------------------------------------------------------------- OS, MMU, memory
node_os = sst.Component("os", "vanadis.VanadisNodeOS")
node_os.addParams(osParams)
for p in range(processes):
    node_os.addParams({"process%d.%s" % (p, k): v for k, v in process(args.exe[p % len(args.exe)]).items()})
mmu = node_os.setSubComponent("mmu", "mmu.simpleMMU")
mmu.addParams({"debug_level": 0, "num_cores": args.cores, "num_threads": 1, "page_size": 4096})
os_if = node_os.setSubComponent("mem_interface", "memHierarchy.standardInterface")

os_cache = sst.Component("node_os.cache", "memHierarchy.Cache")
os_cache.addParams(osl1)
os_cache_low = os_cache.setSubComponent("lowlink", "memHierarchy.MemNIC")
os_cache_low.addParams({"group": 1, "network_bw": "25GB/s"})

# the router's ports: core 0's L2 on 0, the directory on 1, the OS's cache on 2, core c's L2 (c >= 1) on c + 2
def rtr_port(c):
    return 0 if c == 0 else c + 2

rtr = sst.Component("chiprtr", "merlin.hr_router")
rtr.addParams({"xbar_bw": "1GB/s", "link_bw": "1GB/s", "input_buf_size": "2KB", "num_ports": str(args.cores + 2),
               "flit_size": "72B", "output_buf_size": "2KB", "id": "0"})
rtr.setSubComponent("topology", "merlin.singlerouter")

dirctrl = sst.Component("dirctrl", "memHierarchy.DirectoryController")
dirctrl.addParams({"coherence_protocol": protocol, "entry_cache_size": "1024",
                   "addr_range_start": "0x0", "addr_range_end": "0xFFFFFFFF"})
dir_nic = dirctrl.setSubComponent("highlink", "memHierarchy.MemNIC")
dir_nic.addParams({"network_bw": "25GB/s", "group": 2})

memctrl = sst.Component("memory", "memHierarchy.MemController")
memctrl.addParams({"clock": cpu_clock, "backend.mem_size": phys_mem, "backing": "malloc",
                   "backing_init_zero": True, "addr_range_start": 0, "addr_range_end": 0xFFFFFFFF})
mem_be = memctrl.setSubComponent("backend", "memHierarchy.simpleMem")
mem_be.addParams({"mem_size": phys_mem, "access_time": "1 ns"})

sst.Link("dir_rtr").connect((rtr, "port1", "1ns"), (dir_nic, "port", "1ns"))
sst.Link("dir_mem").connect((dirctrl, "lowlink", "1ns"), (memctrl, "highlink", "1ns"))
sst.Link("os_l1").connect((os_if, "lowlink", "1ns"), (os_cache, "highlink", "1ns"))
sst.Link("os_cache_rtr").connect((os_cache_low, "port", "1ns"), (rtr, "port2", "1ns"))

# ---------------------------------------------------------------- the cores
def link(name, a, b, lat="1ns"):
    l = sst.Link(name)
    l.connect((a[0], a[1], lat), (b[0], b[1], lat))
    l.setNoCut()


def build_core(c, kernels):
    """Core c with its TLBs, L1s and private L2 on router port rtr_port(c), and the kernels on its RoCC units.
    Core 0 keeps the names of the one-core system, so a one-core run is the system it always was."""
    cn = "cpu%d" % c                                   # component names
    ln = "" if c == 0 else "cpu%d_" % c                # link names
    cpu = sst.Component(cn, "vanadis.core")
    cpu.addParams(cpuParams)
    cpu.addParams({"core_id": c})
    dec = cpu.setSubComponent("decoder", "vanadis.VanadisRISCV64Decoder", 0)
    dec.addParams({"loader_mode": 0, "uop_cache_entries": 1536, "predecode_cache_entries": 4})
    dec.setSubComponent("os_handler", "vanadis.VanadisRISCV64OSHandler")
    bp = dec.setSubComponent("branch_unit", "vanadis.VanadisBasicBranchUnit")
    bp.addParams({"branch_entries": 32})
    lsq = cpu.setSubComponent("lsq", "vanadis.VanadisBasicLoadStoreQueue")
    lsq.addParams(lsqParams)
    dcache_if = lsq.setSubComponent("memory_interface", "memHierarchy.standardInterface")
    icache_if = cpu.setSubComponent("mem_interface_inst", "memHierarchy.standardInterface")

    proc_bus = sst.Component("processorBus" if c == 0 else cn + ".processorBus", "memHierarchy.Bus")
    proc_bus.addParams({"bus_frequency": cpu_clock})
    cache_bus = sst.Component(cn + ".bus", "memHierarchy.Bus")
    cache_bus.addParams({"bus_frequency": cpu_clock})

    dtlb_w = sst.Component(cn + ".dtlb", "mmu.tlb_wrapper")
    dtlb_w.addParams({"debug_level": 0})
    dtlb = dtlb_w.setSubComponent("tlb", "mmu.simpleTLB")
    dtlb.addParams(tlbParams)
    itlb_w = sst.Component(cn + ".itlb", "mmu.tlb_wrapper")
    itlb_w.addParams({"debug_level": 0, "exe": True})
    itlb = itlb_w.setSubComponent("tlb", "mmu.simpleTLB")
    itlb.addParams(tlbParams)

    l1d_c = sst.Component(cn + ".l1dcache", "memHierarchy.Cache")
    l1d_c.addParams(l1d)
    l1d_high = l1d_c.setSubComponent("highlink", "memHierarchy.MemLink")
    l1d_low = l1d_c.setSubComponent("lowlink", "memHierarchy.MemLink")
    l1i_c = sst.Component(cn + ".l1icache", "memHierarchy.Cache")
    l1i_c.addParams(l1i)
    l1i_high = l1i_c.setSubComponent("highlink", "memHierarchy.MemLink")
    l1i_low = l1i_c.setSubComponent("lowlink", "memHierarchy.MemLink")
    l2_c = sst.Component(cn + ".l2cache", "memHierarchy.Cache")
    l2_c.addParams(l2)
    if args.stats_file:
        bambu_stats.enable_component(l2_c, ["CacheMisses"])
    l2_high = l2_c.setSubComponent("highlink", "memHierarchy.MemLink")
    l2_low = l2_c.setSubComponent("lowlink", "memHierarchy.MemNIC")
    l2_low.addParams({"group": 1, "network_bw": "25GB/s"})

    # the kernels, one RoCC unit each
    rocc_ifs = []
    for n, k in enumerate(kernels):
        calyx = k["memories"] is not None
        rocc = cpu.setSubComponent("rocc", "sodakernel.%sKernelRoCC" % ("Calyx" if calyx else "Bambu"), n)
        rocc.addParams({"maxCycles": args.max_cycles, "max_instructions": 8})
        if calyx:
            rocc.addParams({"memories": k["memories"]})
            if args.stats_file:
                bambu_stats.enable_component(rocc, ["kernel_cycles", "kernel_reads", "kernel_writes"])
        else:
            rocc.addParams({"readSize": args.read_size, "queueSize": args.queue_size})
            rocc.addParams(bambu_check.relocation_params(k["element_dir"], k["heap_target"]))
            if args.stats_file:
                bambu_stats.enable(rocc)
        # the kernel's requests are virtual addresses, 32 bits as the core's load/store queue masks them
        rocc.addParams({"validStart": 0, "validEnd": 0xFFFFFFFF})
        model = bambu_model.add_model(rocc, k["device"], k["element_dir"], args.kernel_clock)
        if calyx:
            model.addParams({"clockPort": "clk"})
        rocc_ifs.append(rocc.setSubComponent("memory_interface", "memHierarchy.standardInterface"))

    link(ln + "cpu_dbus", (dcache_if, "lowlink"), (proc_bus, "highlink0"))
    for n, rocc_if in enumerate(rocc_ifs):
        link(ln + ("rocc%d_dbus" % n if n else "rocc_dbus"), (rocc_if, "lowlink"), (proc_bus, "highlink%d" % (n + 1)))
    link(ln + "bus_dtlb", (proc_bus, "lowlink0"), (dtlb_w, "highlink"))
    link(ln + "dtlb_l1d", (dtlb_w, "lowlink"), (l1d_high, "port"))
    link(ln + "cpu_itlb", (icache_if, "lowlink"), (itlb_w, "highlink"))
    link(ln + "itlb_l1i", (itlb_w, "lowlink"), (l1i_high, "port"))
    link(ln + "l1d_bus", (l1d_low, "port"), (cache_bus, "highlink0"))
    link(ln + "l1i_bus", (l1i_low, "port"), (cache_bus, "highlink1"))
    link(ln + "bus_l2", (cache_bus, "lowlink0"), (l2_high, "port"))
    sst.Link(ln + "l2_rtr").connect((l2_low, "port", "1ns"), (rtr, "port%d" % rtr_port(c), "1ns"))
    sst.Link(ln + "mmu_dtlb").connect((mmu, "core%d.dtlb" % c, "1ns"), (dtlb, "mmu", "1ns"))
    sst.Link(ln + "mmu_itlb").connect((mmu, "core%d.itlb" % c, "1ns"), (itlb, "mmu", "1ns"))
    sst.Link(ln + "core_os").connect((cpu, "os_link", "5ns"), (node_os, "core%d" % c, "5ns"))


# the kernels are on core 0, and the other cores run the program's other threads; with --per-core every core
# runs its own process with its own kernels. Each process has its own page table, so every copy of a kernel keeps
# its own memory at the same virtual address (0x40000000, or its --heap-target) in different physical pages.
for c in range(args.cores):
    build_core(c, kernels if c == 0 or args.per_core else [])
