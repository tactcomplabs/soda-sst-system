# A kernel in an SST system of your own

The scripts and `configs/` build fixed systems. This page is for when you have a system of your own (your
core's settings, caches and memory, other components around them) and want a kernel in it. What to do
depends on the core ([Rev](#on-a-rev-core), [Vanadis](#on-a-vanadis-core)); what the system must provide does not.

## What a system must provide

The kernel is a component with a memory port (see [DESIGN](DESIGN.md)). This is the complete list of what it needs
from the system; the other docs link here. The kernel's own memory is the part that differs by core, because on Rev
the kernel's addresses go to memory as they are, while on Vanadis they are virtual addresses that the core's TLB
translates.

| # | Requirement | Rev | Vanadis |
|---|---|---|---|
| 1 | **The kernel's port reaches the same cache as the core's**, so the kernel reads what the core just wrote (possibly still dirty in the L1) and the core sees the kernel's results | a `memHierarchy.Bus` joins the two ports in front of one L1 | the unit's memory interface joins the processor bus in front of the data TLB, so its requests are translated like the program's |
| 2 | **The kernel's own memory is served.** A bambu kernel with `malloc` or constant tables keeps them at a fixed address, 0x40000000 and up unless built elsewhere (about 386 KiB for gemm; `kernel_memory.json` in the model directory records it). It can be moved without rebuilding (`heap_target`, `--heap-target`: [Addressing](Addressing.md)) | the memory controller's range and the backend's `mem_size` reach the end of it, and Rev's `memSize` (its stack ends at the top of it) stays below it | the program is linked with it (`-Wl,--defsym=KHEAP=...` and `sw/link.ld`), so the OS maps it; the physical memory only needs room for the pages |
| 3 | **The kernel's memory starts zero** (bambu's `malloc` state; constants are written on top) | `"backing": "malloc", "backing_init_zero": True` on the memory controller | the same on the memory controller, as `configs/system.py` sets it |
| 4 | **The program's pointers are in memory that is served** | in the controller's range and clear of the kernel's memory | in the program's own mapped memory, as any pointer is |
| 5 | **The kernel's model library can be found**: `<element_dir>/build`, from `scripts/build_kernel.sh` | `bambu_rev.add_kernel` adds it to `SST_LIB_PATH` | add it as `configs/system.py` does |
| 6 | **The kernel's parameters are set as the configurations set them.** The kernel components' own defaults differ: `readSize` is 0 (read the whole 8-byte channel, as bambu's testbench does), while the configurations use 1 ([Addressing](Addressing.md#3-how-the-kernel-accesses-memory)) | `bambu_rev.add_kernel` sets them (`read_size=1` by default) | set `readSize: 1`, `clockFreq`, `maxCycles` and the rest as `configs/system.py` does |

[`configs/bambu_check.py`](../configs/README.md#helpers-for-your-own-configuration) catches a system that breaks 2
before the run starts, with a message naming the addresses and what to change. It does not see the argument pointers
(4). Those are caught while the kernel runs: it checks every request against the range the memory serves, if it is
given that range (`valid_range` on Rev; `validStart` and `validEnd` on Vanadis, where `configs/system.py` gives the
32-bit virtual address range).

## On a Rev core

![a Rev core with a kernel](img/topology/rev.svg)

One call makes the kernel a coprocessor of the `RevCPU` you built and returns its memory interface; you connect that
interface to the memory system. `add_kernel` sets `enableCoProc`, adds the model library to `SST_LIB_PATH` and
sets the kernel's parameters.

```python
import sys; sys.path.insert(0, "<soda-sst-system>/configs")   # where the helpers are
import bambu_rev, bambu_check
bambu_check.check(element_dir, ctrl_start=0, ctrl_end=MEM_END, backend_size=BACKEND_SIZE,
                  rev_mem_size=MEM_SIZE, rev_exe=exe)                       # 2, and the program's own image (rev_exe)
cpu = sst.Component("cpu", "revcpu.RevCPU")           # "machine" with _Xcoproc, "enableMemH": 1
...                                                   # the core's memory interface, core_if, as usual
kernel_if = bambu_rev.add_kernel(cpu, "gemm", element_dir,
                                 valid_range=bambu_check.valid_range(0, MEM_END, BACKEND_SIZE))
sst.Link("core_bus").connect((core_if, "lowlink", "1ns"), (bus, "highlink0", "1ns"))      # 1: one bus in
sst.Link("kernel_bus").connect((kernel_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))  # front of one L1
```

[`examples/rev_user/system.py`](../examples/rev_user/system.py) is a complete system built this way, with a different
core, L1 and memory from `configs/rev_system.py` and a 500 MHz kernel: it is the one to copy. With `--stats-file` it
writes the kernel's, the L1's and the memory's statistics ([Integrating](Integrating.md#statistics)). It needs a Rev
from the `coproc-ext` branch; see [HOWTO-Rev](HOWTO-Rev.md).

## On a Vanadis core

![a Vanadis core with a kernel](img/topology/vanadis.svg)

There is no helper: the kernel is a `sodakernel.BambuKernelRoCC` subcomponent of the Vanadis core, with the model
and a memory interface under it, and `configs/system.py` builds it inline. Copy that file, keep what concerns the
kernels and change the rest. The parts to keep:

* **The checks and the libraries** (near the top): `bambu_check.check_program` (the program maps the kernel's
  memory), `check_disjoint` (kernels do not overlap), and `SST_LIB_PATH` for each model.
* **The RoCC unit**, one per kernel on the core (`cpu.setSubComponent("rocc", "sodakernel.BambuKernelRoCC", n)`),
  with its parameters (`clockFreq`, `maxCycles`, `readSize`, `validStart`/`validEnd`,
  `bambu_check.relocation_params(element_dir, heap_target)`), its `model` and its `memory_interface`. For a kernel
  from Calyx or CIRCT it is `sodakernel.CalyxKernelRoCC` or `CirctKernelRoCC`, with `arguments`
  (`bambu_model.array_kernel` and `argument_names`) in place of `readSize` and the relocation, and the checks above do not
  apply.
* **The link** from each unit's memory interface to a high port of the processor bus that sits in front of the data
  TLB (`highlink1` for unit 0, `highlink2` for unit 1, ...).
* **The OS parameter** `program_header_address`, when a program has the kernel's memory linked high
  (`bambu_check.vanadis_phdr_address`).

Everything else (the core's parameters, the caches, the router, the directory, the memory) is yours to change.
Up to four kernels, one per unit; see [HOWTO-Vanadis](HOWTO-Vanadis.md).

## Other cores

The kernel is not tied to a core: `BambuKernelEngine` and `BambuKernelDevice` are shared by every way of starting it
(`BambuKernelHost` on the no-core path, the Vanadis RoCC unit, the Rev coprocessor). A core with neither a RoCC nor a
coprocessor interface would need another owner, for instance a memory-mapped device the core starts by writing
registers. That does not exist; the three owners are the ones in the picture in the [README](../README.md) (its fourth box is a system of your own, which uses one of them).
