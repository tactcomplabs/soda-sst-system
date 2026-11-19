# A kernel in an SST system of your own

The scripts and `configs/` build fixed systems. This page is for when you have a system of your own (your
core's settings, caches and memory, other components around them) and want a kernel in it. What to do
depends on the core ([Rev](#on-a-rev-core), [Vanadis](#on-a-vanadis-core)); what the system must provide does not.

## What a system must provide

The kernel is a component with a memory port (see [DESIGN](DESIGN.md)); what it needs from the system is the
same on every core:

1. **The kernel's port reaches the same cache as the core's.** What the core has just written is still dirty
   in its cache when the kernel reads it, and the core must see the kernel's results. In both systems below a
   `memHierarchy.Bus` joins the two ports in front of one L1 (on Vanadis, in front of the data TLB, so the
   kernel's requests are virtual addresses like the program's).
2. **The memory serves the kernel's own memory.** A bambu kernel with `malloc` or constant tables has a heap
   at a fixed address, 0x40000000 and up unless it was synthesised elsewhere (about 390 KiB for gemm;
   `kernel_memory.json` in the model directory records it). The memory controller's range and its backend's
   `mem_size` must reach the end of it. It can be moved without rebuilding the kernel (`heap_target`,
   `--heap-target`: [Addressing](Addressing.md)).
3. **The program's pointers are in memory that is served.** On Rev they are the program's own addresses,
   passed to memory as they are, and Rev's `memSize` (its stack ends at the top of it) must stay below the kernel's memory. On Vanadis the program must be linked with the kernel's
   memory (`sw/link.ld`), so the OS maps it.
4. **The kernel's model library can be found.** It is the one `scripts/build_kernel.sh` made in
   `<model_dir>/build`, on `SST_LIB_PATH` (the helpers below add it).

[`configs/bambu_check.py`](../configs/README.md#helpers-for-your-own-configuration) catches a system that does not
provide 2 before the run starts, and on Vanadis a program not linked with the kernel's memory (part of 3), with a message
naming the addresses and what to change. It does not see the argument pointers themselves. Those are caught while the
kernel runs: it checks every request against the range the memory serves, if it is given that range (`valid_range` on
Rev, `validStart` and `validEnd` on Vanadis).

## On a Rev core

![a Rev core with a kernel](img/topology/rev.svg)

One call makes the kernel a coprocessor of the `RevCPU` you built and returns its memory interface; you connect that
interface to the memory system. `add_kernel` sets `enableCoProc`, adds the model library to `SST_LIB_PATH` and
sets the kernel's parameters.

```python
import sys; sys.path.insert(0, "<soda-sst-system>/configs")   # where the helpers are
import bambu_rev, bambu_check
bambu_check.check(model_dir, ctrl_start=0, ctrl_end=MEM_END, backend_size=BACKEND_SIZE,
                  rev_mem_size=MEM_SIZE, rev_exe=exe)                       # 2, and 3 for the program's image
cpu = sst.Component("cpu", "revcpu.RevCPU")           # "machine" with _Xcoproc, "enableMemH": 1
...                                                   # the core's memory interface, core_if, as usual
kernel_if = bambu_rev.add_kernel(cpu, "gemm", model_dir,
                                 valid_range=bambu_check.valid_range(0, MEM_END, BACKEND_SIZE))
sst.Link("core_bus").connect((core_if, "lowlink", "1ns"), (bus, "highlink0", "1ns"))      # 1: one bus in
sst.Link("kernel_bus").connect((kernel_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))  # front of one L1
```

[`examples/rev_user/system.py`](../examples/rev_user/system.py) is a complete system built this way, with a different
core, L1 and memory from `configs/rev_system.py` and a 500 MHz kernel: it is the one to copy. It needs a Rev from the
`coproc-ext` branch; see [HOWTO-Rev](HOWTO-Rev.md).

## On a Vanadis core

![a Vanadis core with a kernel](img/topology/vanadis.svg)

There is no helper: the kernel is a `sodakernel.BambuKernelRoCC` subcomponent of the Vanadis core, with the model
and a memory interface under it, and `configs/system.py` builds it inline. Copy that file, keep what concerns the
kernels and change the rest. The parts to keep:

* **The checks and the libraries** (near the top): `bambu_check.check_program` (the program maps the kernel's
  memory), `check_disjoint` (kernels do not overlap), and `SST_LIB_PATH` for each model.
* **The RoCC unit**, one per kernel on the core (`cpu.setSubComponent("rocc", "sodakernel.BambuKernelRoCC", n)`),
  with its parameters (`clockFreq`, `maxCycles`, `readSize`, `validStart`/`validEnd`,
  `bambu_check.relocation_params(model_dir, heap_target)`), its `model` and its `memory_interface`.
* **The link** from each unit's memory interface to a high port of the processor bus that sits in front of the data
  TLB (`highlink1` for unit 0, `highlink2` for unit 1, ...).
* **The OS parameter** `program_header_address`, when a program has the kernel's memory linked high
  (`bambu_check.vanadis_phdr_address`).

Everything else (the core's parameters, the caches, the router, the directory, the memory) is yours to change.
Up to four kernels, one per unit; see [HOWTO-Vanadis](HOWTO-Vanadis.md).

## Other cores

The kernel is not tied to a core: `BambuKernelEngine` and `BambuKernelDevice` are shared by every way of starting it
(the stand-alone `BambuKernelHost`, the Vanadis RoCC unit, the Rev coprocessor). A core with neither a RoCC nor a
coprocessor interface would need another owner, for instance a memory-mapped device the core starts by writing
registers. That does not exist; the three owners are the ones in the picture in the [README](../README.md) (its fourth box is a system of your own, which uses one of them).
