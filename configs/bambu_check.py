#
# bambu_check.py
#
# A static check, before the simulation starts, that the kernel's own memory (the heap bambu
# allocated at synthesis, recorded by scripts/build_kernel.sh in <model_dir>/kernel_memory.json)
# lies where the system provides memory. It catches the simple misconfigurations that otherwise
# show up as "response to a request that was not sent" or, with Rev, as silent corruption.
#
#   import bambu_check
#   bambu_check.check(model_dir, ctrl_start=0, ctrl_end=0x7FFFFFFF, backend_size="2GiB",
#                     rev_mem_size=1 << 30)
#
# ctrl_start, ctrl_end   the memory controller's addr_range_start and addr_range_end (inclusive)
# backend_size           the backend's mem_size ("2GiB" or bytes); its range starts at ctrl_start
# rev_mem_size           the RevCPU's memSize, if the core is a Rev: the kernel's memory must not be
#                        in the top of it, where Rev keeps its stack
# rev_exe, rev_max_heap  the Rev program (its ELF) and the RevCPU's maxHeapSize (an address; default memSize / 4): the
#                        kernel's memory must not overlap the program's own memory (error), and inside
#                        Rev's heap segment above it is a warning
#
# heap_target            where the kernel's memory is moved to at run time (relocation, see
#                        relocation_params and docs/Addressing.md); the check is then on the moved range
# host=True              BambuKernelHost: the memory is all of bambu's image, not just the heap
#
#   bambu_check.check_instances(model_dir, [t0, t1], ...)    several instances of one kernel in one
#                        system: each checked as above, and no two overlapping
#
# valid_range(ctrl_start, ctrl_end, backend_size) is the same system's served range for the kernel's
# own check at run time (the argument pointers, which this static check cannot see).
#
# Errors stop the run (SystemExit); a warning is printed and the run goes on. A model built before
# kernel_memory.json existed gets a notice and no check. What it cannot see: the argument pointers
# (the program chooses them) and the program's own layout. docs/Addressing.md, "Where the heap can go".
#

import json
import os
import re
import sys

STACK_SEGMENT = (1 << 20) + 1024   # Rev's main-thread stack (1 MiB) and program header area (1 KiB)

_UNITS = {"": 1, "B": 1, "KiB": 1 << 10, "MiB": 1 << 20, "GiB": 1 << 30, "TiB": 1 << 40}


def size(value):
    """A size given as bytes or as a string such as "2GiB"."""
    if isinstance(value, int):
        return value
    m = re.fullmatch(r"\s*(\d+)\s*([KMGT]?i?B?)\s*", value)
    if not m or m.group(2) not in _UNITS:
        raise ValueError("cannot read the size %r" % (value,))
    return int(m.group(1)) * _UNITS[m.group(2)]


def valid_range(ctrl_start, ctrl_end, backend_size):
    """(first, last) address the memory serves: the controller's range, cut at the backend's size.
    Give it to the kernel (add_kernel(..., valid_range=...), or validStart/validEnd on a host) and a
    request outside it, such as a bad argument pointer, stops the run naming the address and the
    kernel's arguments, in place of "response to a request that was not sent" later."""
    return ctrl_start, min(ctrl_end, ctrl_start + size(backend_size) - 1)


def heap(model_dir):
    """(base, end) of the kernel's own memory, [base, end), or None if it has none or is not recorded."""
    path = os.path.join(model_dir, "kernel_memory.json")
    try:
        with open(path) as f:
            info = json.load(f)
    except OSError:
        print("bambu_check: %s not found (rebuild the model with scripts/build_kernel.sh); "
              "the kernel's memory is not checked" % path, file=sys.stderr)
        return None
    if "base" not in info:
        return None
    return info["base"], info["end"]


def moved(heap_range, heap_target):
    """The kernel's memory [base, end) after relocation to heap_target (None: where it is)."""
    base, end = heap_range
    return (base, end) if heap_target is None else (heap_target, heap_target + end - base)


def relocation_params(model_dir, heap_target, host=False):
    """The relocateFrom/Size/To parameters of a kernel component that move the kernel's memory to
    heap_target, from <model_dir>/kernel_memory.json; {} if heap_target is None. With host=True (BambuKernelHost)
    the window is all of bambu's image, the heap and the argument data above it, as window(host=True) gives: the
    static checks and the run then use the same window, computed here only."""
    if heap_target is None:
        return {}
    w = window(model_dir, host)
    if w is None:
        sys.exit("bambu_check: relocation needs %s/kernel_memory.json (rebuild the model with "
                 "scripts/build_kernel.sh)" % model_dir)
    return {"relocateFrom": w[0], "relocateSize": w[1] - w[0], "relocateTo": heap_target}


def problems(heap_range, ctrl_start, ctrl_end, backend_size, rev_mem_size=None, rev_exe=None, rev_max_heap=None):
    """(errors, warnings) for a kernel memory [base, end) in this memory system."""
    base, end = heap_range
    mem = "the kernel's memory 0x%X-0x%X" % (base, end - 1)
    errors, warnings = [], []
    if base < ctrl_start or end - 1 > ctrl_end:
        errors.append("%s is not inside the memory controller's range 0x%X-0x%X" % (mem, ctrl_start, ctrl_end))
    limit = ctrl_start + size(backend_size)
    if end > limit:
        errors.append("%s is beyond the end of the memory backend, 0x%X (mem_size %s from 0x%X)"
                      % (mem, limit - 1, backend_size, ctrl_start))
    if rev_mem_size is not None and base < rev_mem_size:
        stack = rev_mem_size - STACK_SEGMENT
        if end > stack:
            errors.append("%s overlaps Rev's stack (0x%X-0x%X, the top of memSize 0x%X)"
                          % (mem, stack, rev_mem_size - 1, rev_mem_size))
        else:
            program = None
            if rev_exe:
                try:
                    program = load_segments(rev_exe)
                except (OSError, ValueError) as e:
                    print("bambu_check: cannot read the program's segments: %s" % e, file=sys.stderr)
            if program:
                for lo, hi in program:
                    if base < hi and lo < end:
                        errors.append("%s overlaps the program's own memory, 0x%X-0x%X (its code, data and bss)"
                                      % (mem, lo, hi - 1))
                static_end = program[-1][1]
                heap_end = rev_max_heap if rev_max_heap is not None else rev_mem_size // 4   # an address, not a size
                if base < heap_end and end > static_end and not errors:
                    warnings.append("%s is inside Rev's heap segment, 0x%X-0x%X (up to maxHeapSize, an address, from the end of the "
                                    "program's static data): the program's malloc or brk could be given it" %
                                    (mem, static_end, heap_end - 1))
            if not errors and not any("heap segment" in w for w in warnings):
                warnings.append("%s is inside Rev's memSize (0x%X): safe only if the program's heap and "
                                "stack never reach it; the kernel's address is best at or above memSize"
                                % (mem, rev_mem_size))
    return errors, warnings


def check(model_dir, ctrl_start, ctrl_end, backend_size, rev_mem_size=None, heap_target=None, host=False,
          rev_exe=None, rev_max_heap=None):
    """Check the kernel's memory against the system; exit with the reasons if it cannot work."""
    check_instances(model_dir, [heap_target], ctrl_start, ctrl_end, backend_size, rev_mem_size, host,
                    rev_exe, rev_max_heap)


def check_instances(model_dir, targets, ctrl_start, ctrl_end, backend_size, rev_mem_size=None, host=False,
                    rev_exe=None, rev_max_heap=None):
    """Check several instances of the kernel in one system: each against the system, and no two
    overlapping. targets are where each instance's memory goes (None: where it was built).
    host: the memory is all of bambu's image (BambuKernelHost), the heap and the argument data
    above it, not just the heap; a model without image_end in kernel_memory.json is checked as the heap."""
    h = heap(model_dir)
    if h is None:
        return
    window = h
    if host:
        try:
            with open(os.path.join(model_dir, "kernel_memory.json")) as f:
                window = (h[0], json.load(f).get("image_end", h[1]))
        except OSError:
            pass
    errors, warnings, spans = [], [], []
    for i, t in enumerate(targets):
        label = "instance %d: " % i if len(targets) > 1 else ""
        e, w = problems(moved(window, t), ctrl_start, ctrl_end, backend_size, rev_mem_size, rev_exe, rev_max_heap)
        if t is not None and (t - h[0]) % 64:
            e.append("the relocation offset 0x%X is not a multiple of the cache line size (64)"
                     % ((t - h[0]) % (1 << 64)))
        errors += [label + x for x in e]
        warnings += [label + x for x in w]
        spans.append(moved(window, t))
    for i in range(len(spans)):
        for j in range(i + 1, len(spans)):
            if spans[i][0] < spans[j][1] and spans[j][0] < spans[i][1]:
                errors.append("instances %d and %d overlap: 0x%X-0x%X and 0x%X-0x%X (the kernel's memory is "
                              "0x%X bytes); move them at least that far apart"
                              % (i, j, spans[i][0], spans[i][1] - 1, spans[j][0], spans[j][1] - 1,
                                 window[1] - window[0]))
    for w in warnings:
        print("bambu_check: warning: " + w, file=sys.stderr)
    if errors:
        sys.exit("bambu_check: " + "\nbambu_check: ".join(errors) + "\n"
                 "bambu_check: the kernel was synthesised for the address 0x%X (bambu --base-address); "
                 "change the memory system, relocate it (heap_target) or rebuild the kernel "
                 "(docs/Addressing.md)" % h[0])


def load_segments(exe):
    """[(first, end)] of the memory a static ELF64 executable maps (its PT_LOAD segments, memsz > 0),
    merged where they touch."""
    import struct
    with open(exe, "rb") as f:
        head = f.read(64)
        if head[:4] != b"\x7fELF" or head[4] != 2:
            raise ValueError("%s is not an ELF64 file" % exe)
        endian = "<" if head[5] == 1 else ">"
        phoff, = struct.unpack_from(endian + "Q", head, 32)
        phentsize, phnum = struct.unpack_from(endian + "HH", head, 54)
        segs = []
        for i in range(phnum):
            f.seek(phoff + i * phentsize)
            p_type, _flags, _off, vaddr, _paddr, _filesz, memsz, _align = struct.unpack(endian + "IIQQQQQQ", f.read(56))
            if p_type == 1 and memsz:
                segs.append((vaddr, vaddr + memsz))
    merged = []
    for lo, hi in sorted(segs):
        if merged and lo <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], hi))
        else:
            merged.append((lo, hi))
    return merged


def check_program(model_dir, exe, heap_target=None, unit=0):
    """For a core whose memory is mapped by the program (Vanadis): the program must map the kernel's
    own memory (where it is, or at heap_target) in its ELF segments, or the kernel's first access is to
    an unmapped page. Exit with the address and the link flags if it does not (sw/link.ld). unit is the
    kernel's RoCC unit: its memory is KHEAP (unit 0) or KHEAP1 to KHEAP3 in sw/link.ld."""
    h = heap(model_dir)
    if h is None:
        return
    base, end = moved(h, heap_target)
    try:
        segs = load_segments(exe)
    except (OSError, ValueError) as e:
        print("bambu_check: cannot read the program's segments: %s" % e, file=sys.stderr)
        return
    if not any(lo <= base and end <= hi for lo, hi in segs):
        sym = "KHEAP" if unit == 0 else "KHEAP%d" % unit
        sys.exit("bambu_check: the program %s does not map the kernel's memory 0x%X-0x%X (it maps %s).\n"
                 "bambu_check: link it with sw/link.ld and the kernel's memory there: "
                 "-Wl,--defsym=%s=0x%X -Wl,--defsym=%s_SIZE=0x%X (for a program in sw/: make -C sw %s=0x%X %s_SIZE=0x%X)"
                 % (os.path.basename(exe), base, end - 1,
                    ", ".join("0x%X-0x%X" % (lo, hi - 1) for lo, hi in segs) or "nothing",
                    sym, base, sym, end - base, sym, base, sym, end - base))


# Vanadis's virtual address space (vanadis/os/vnodeos.cc, virtMemMap.cc): addresses 0x1000 to
# 0x7FFFFFFF, the program's segments from where it is linked, its brk heap (a 256 MiB region) right
# after the highest segment, then the program headers at program_header_address (default 0x60000000)
# and the stack above them up to 0x7FFFFFF0.
VANADIS_PHDR = 0x60000000
VANADIS_BRK_HEAP = 0x10000000
VANADIS_STACK_TOP = 0x7FFFFFF0
VANADIS_MIN_STACK = 1 << 20


def vanadis_phdr_address(exe):
    """The program_header_address a Vanadis node OS needs for this executable: the default if the brk
    heap that follows the highest segment ends below it, otherwise just above that heap. Exit if there
    is no room left for the stack: the program (the kernel's memory, relocated) is too high for
    Vanadis's 2 GiB address space."""
    try:
        end = load_segments(exe)[-1][1]
    except (OSError, ValueError, IndexError):
        return VANADIS_PHDR
    end = (end + 0xFFF) & ~0xFFF
    phdr = max(VANADIS_PHDR, end + VANADIS_BRK_HEAP)
    if phdr + 0x1000 + VANADIS_MIN_STACK > VANADIS_STACK_TOP:
        sys.exit("bambu_check: the program's highest segment ends at 0x%X; Vanadis puts a 256 MiB heap after it and "
                 "the program headers and the stack above that (up to 0x%X), which does not fit: link the "
                 "kernel's memory lower (-Wl,--defsym=KHEAP=..., at most about 0x%X)"
                 % (end, VANADIS_STACK_TOP, VANADIS_STACK_TOP - VANADIS_MIN_STACK - 0x1000 - VANADIS_BRK_HEAP))
    return phdr


def window(model_dir, host=False):
    """(base, end) of a kernel's memory: its heap, or with host=True all of bambu's image (the heap and the
    argument data above it, what BambuKernelHost moves); None if it is not recorded."""
    h = heap(model_dir)
    if h is None or not host:
        return h
    try:
        with open(os.path.join(model_dir, "kernel_memory.json")) as f:
            return (h[0], json.load(f).get("image_end", h[1]))
    except OSError:
        return h


def check_disjoint(kernels, host=False):
    """Several kernels in one system (one per RoCC unit of a Vanadis core, or the host instances of
    kernel_pair.py): [(model_dir, heap_target)]. The memory of no two may overlap, each as it will be (moved to
    its heap_target; host=True: all of bambu's image). Kernels built for the same address (the default
    0x40000000) need different targets."""
    spans = []
    for i, (model_dir, target) in enumerate(kernels):
        h = window(model_dir, host)
        if h is not None:
            spans.append((i, moved(h, target)))
    errors = []
    for a in range(len(spans)):
        for b in range(a + 1, len(spans)):
            (i, (lo1, hi1)), (j, (lo2, hi2)) = spans[a], spans[b]
            if lo1 < hi2 and lo2 < hi1:
                errors.append("kernels %d and %d overlap: 0x%X-0x%X and 0x%X-0x%X (give them different heap targets)"
                              % (i, j, lo1, hi1 - 1, lo2, hi2 - 1))
    if errors:
        sys.exit("bambu_check: " + "\nbambu_check: ".join(errors))

