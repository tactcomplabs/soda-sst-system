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


def check(model_dir, ctrl_start, ctrl_end, backend_size, rev_mem_size=None):
    """Check the kernel's memory against the system; exit with the reasons if it cannot work."""
    h = heap(model_dir)
    if h is None:
        return
    errors, warnings = problems(h, ctrl_start, ctrl_end, backend_size, rev_mem_size)
    for w in warnings:
        print("bambu_check: warning: " + w, file=sys.stderr)
    if errors:
        sys.exit("bambu_check: " + "\nbambu_check: ".join(errors) + "\n"
                 "bambu_check: the kernel was synthesised for this address (bambu --base-address); "
                 "change the memory system or rebuild the kernel (docs/Addressing.md)")
