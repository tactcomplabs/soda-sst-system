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


def relocation_params(model_dir, heap_target):
    """The relocateFrom/Size/To parameters of a kernel component that move the kernel's memory to
    heap_target, from <model_dir>/kernel_memory.json; {} if heap_target is None."""
    if heap_target is None:
        return {}
    h = heap(model_dir)
    if h is None:
        sys.exit("bambu_check: relocation needs %s/kernel_memory.json (rebuild the model with "
                 "scripts/build_kernel.sh)" % model_dir)
    return {"relocateFrom": h[0], "relocateSize": h[1] - h[0], "relocateTo": heap_target}


def problems(heap_range, ctrl_start, ctrl_end, backend_size, rev_mem_size=None):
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
            warnings.append("%s is inside Rev's memSize (0x%X): safe only if the program's heap and "
                            "stack never reach it; the kernel's address is best at or above memSize"
                            % (mem, rev_mem_size))
    return errors, warnings


def check(model_dir, ctrl_start, ctrl_end, backend_size, rev_mem_size=None, heap_target=None, host=False):
    """Check the kernel's memory against the system; exit with the reasons if it cannot work."""
    check_instances(model_dir, [heap_target], ctrl_start, ctrl_end, backend_size, rev_mem_size, host)


def check_instances(model_dir, targets, ctrl_start, ctrl_end, backend_size, rev_mem_size=None, host=False):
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
        e, w = problems(moved(window, t), ctrl_start, ctrl_end, backend_size, rev_mem_size)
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
