"""Attach a bambu kernel to a Rev core. Import it from an SST Python config:

    import sys, os
    sys.path.insert(0, "<soda-sst-system>/configs")
    import bambu_rev

    cpu = sst.Component("cpu", "revcpu.RevCPU")
    cpu.addParams({... "enableMemH": 1, ...})            # the kernel needs memHierarchy
    ...                                                   # the core's own memory port, as usual
    kernel_if = bambu_rev.add_kernel(cpu, "gemm", element_dir="<work>/gemm/element")
    sst.Link("kernel_bus").connect((kernel_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))

add_kernel makes the kernel a coprocessor of the core and returns its memory interface. Connect that
interface to the memory system the way the core's is, so that both reach the same cache: the kernel
reads what the core has just written (still dirty in the cache), and the core reads the kernel's
results. The usual way is a memHierarchy Bus in front of the L1 with the core's interface on one of
its high links and the kernel's on another (see rev_system.py for the whole system).

What the system around it must provide:

  * a Rev with the coproc-ext branch (the Xcoproc extension, and init/setup/finish/complete forwarded
    to the coprocessor); the core's `machine` must include Xcoproc (RV64GC_Xcoproc),
    enableCoProc and enableMemH set on the RevCPU;
  * a memory controller whose range covers the kernel's own memory, which bambu places at 0x40000000
    and up (about 386 KiB for gemm; another address if the kernel was synthesised with bambu's --base-address),
    with zeroed backing ("backing_init_zero": True); the memory backend's mem_size must reach the
    end of that memory, and Rev's memSize must not (the heap above it, so the program's stack stays
    clear; docs/Addressing.md, "Where the heap can go");
  * the kernel's model library, built by scripts/build_kernel.sh (scripts/package_kernel.sh makes
    both that and the program's header).
"""
import os
import sys

import sst

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bambu_check  # noqa: E402  (relocation parameters)
import bambu_model  # noqa: E402
import bambu_stats  # noqa: E402


def add_kernel(cpu, device, element_dir, kernel_clock=bambu_model.KERNEL_CLOCK, globals_file=None, verbose=0,
               max_cycles=bambu_model.MAX_CYCLES, queue_size=bambu_model.QUEUE_SIZE, read_size=1, stats=False, heap_target=None, valid_range=None):
    """Make the bambu kernel `device` a coprocessor of the RevCPU component `cpu`.

    device        the kernel's name, as given to scripts/build_kernel.sh (gemm, atax, ...)
    element_dir   the kernel's SST element, prepare_kernel.sh's element/ (holds build/libverilatorsst<device>Direct)
    kernel_clock  the kernel's clock; the model is built for any, this sets the SST clock of both
    globals_file  the kernel's constants (trmm, symm and EELS have some) in bambu's testbench image format;
                  scripts/package_kernel.sh writes it when the kernel needs one
    max_cycles    stop the simulation if a run takes longer
    queue_size    requests a memory channel may have waiting: back pressure once queue_size - 1 are (models bambu's
                  testbench QUEUE_SIZE; no effect on these kernels, which wait for each answer: docs/DESIGN.md)
    read_size     1 (default): reads are the size the kernel asks for, which keeps a read of the last
                  element of a buffer from touching the next page; 0: as wide as the channel (8 bytes), as
                  in bambu's testbench

    heap_target   move the kernel's own memory (bambu's heap, 0x40000000 by default) to this address
                  at run time, without rebuilding the kernel: its requests in that range are
                  rewritten (docs/Addressing.md, "Relocating"). A multiple of 64 from the original base.
                  Needs <element_dir>/kernel_memory.json, which build_kernel.sh writes

    valid_range   (first, last) address the memory serves, from bambu_check.valid_range: a request of the
                  kernel outside it (a bad argument pointer) stops the run with the address and the
                  kernel's arguments

    Returns the kernel's memory interface subcomponent: connect its "lowlink" to the memory system.
    """
    md = os.path.abspath(element_dir)
    bambu_model.add_library(md)

    cpu.addParams({"enableCoProc": 1})
    cp = cpu.setSubComponent("co_proc", "sodarev.BambuKernelRevCoProc")
    if stats:  # after bambu_stats.output(file)
        bambu_stats.enable(cp)
    cp.addParams({"verbose": verbose, "maxCycles": max_cycles,
                  "queueSize": queue_size, "readSize": read_size})
    cp.addParams(bambu_check.relocation_params(md, heap_target))
    if valid_range:
        cp.addParams({"validStart": valid_range[0], "validEnd": valid_range[1]})
    if globals_file:
        cp.addParams({"globalsFile": os.path.abspath(globals_file)})
    bambu_model.add_model(cp, device, md, kernel_clock)
    return cp.setSubComponent("memory", "memHierarchy.standardInterface")


def add_array_kernel(cpu, device, element_dir, kernel_clock=bambu_model.KERNEL_CLOCK, verbose=0,
                     max_cycles=bambu_model.MAX_CYCLES, stats=False, valid_range=None):
    """Make the kernel `device` from Calyx or CIRCT (scripts/build_calyx_kernel.sh, build_circt_kernel.sh) a coprocessor
    of the RevCPU component `cpu`.

    The same as add_kernel, with the same parameters where they apply, and the same return value. Such a kernel has
    no memory of its own in the system, so there is nothing to relocate, preload or check before the run.
    """
    md = os.path.abspath(element_dir)
    kernel = bambu_model.array_kernel(md)
    if kernel is None:
        sys.exit("bambu_rev: no kernel_arguments.json in %s: not a kernel from Calyx or CIRCT" % md)
    bambu_model.add_library(md)

    cpu.addParams({"enableCoProc": 1})
    cp = cpu.setSubComponent("co_proc", "sodarev.%sKernelRevCoProc" % kernel["component"])
    if stats:
        bambu_stats.enable_component(cp, ["kernel_cycles", "kernel_reads", "kernel_writes"])
    cp.addParams({"verbose": verbose, "maxCycles": max_cycles, "arguments": bambu_model.argument_names(kernel)})
    if valid_range:
        cp.addParams({"validStart": valid_range[0], "validEnd": valid_range[1]})
    bambu_model.add_model(cp, device, md, kernel_clock, kernel["clock_port"])
    return cp.setSubComponent("memory", "memHierarchy.standardInterface")
