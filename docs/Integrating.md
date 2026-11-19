# Using a kernel in your own program and system

This is the reference. For the steps from nothing to a running kernel, start with
[HOWTO-Rev](HOWTO-Rev.md) or [HOWTO-Vanadis](HOWTO-Vanadis.md).

How to take a kernel the flow has generated and call it from your own code on a Rev core, in an SST
system you configure yourself. Everything here is exercised by `scripts/example_user.sh`
(`examples/rev_user/`), on a system that is not the one the flow's scripts use:

* `gemm_chain.c` calls the gemm kernel twice on its own data, feeding the first result into the
  second call, and works on the core while the first call runs;
* `bicg_pair.c` calls bicg, which returns two results and takes its parameters in a different order
  than the PyTorch module lists them, and shows the generated header hiding both.

Both compare with the same computation on the core, and fail if it differs.

## The pieces

| You need | Where it comes from |
|---|---|
| the kernel's hardware model (a verilator-sst library) | `scripts/polybench_host.sh <kernel>` (PyTorch, soda-opt, bambu, Verilator); lands in `build/<kernel>/model` |
| a header to call it from C | `scripts/package_kernel.sh <kernel>`: `build/<kernel>/package/<kernel>_kernel.h` and `bambu_kernel.h` |
| the kernel's constants, if it has any (trmm, symm) | the same step: `<kernel>_globals.mem` |
| the SST elements (`sodarev`) | built by CMake (`cmake -S . -B build/elements -DVERILATOR_SST_SRC=...`; the scripts do it) |
| a Rev with the `coproc-ext` branch | `tactcomplabs/rev`, branch `coproc-ext` (contains `coproc-init`): the Xcoproc extension, and Rev forwarding init, setup, finish and complete to its coprocessor |

`package/USE.txt` has the paths filled in for the kernel.

## In your program

```c
#include "gemm_kernel.h"          /* generated; brings in bambu_kernel.h */

static float A[600], B[750], C[500], out[500];   /* your data: ordinary static arrays */
static float alpha = 1.5f, beta = 0.5f;

gemm_run(&alpha, &beta, C, A, B, out);           /* start the kernel and wait for it */

gemm_start(&alpha, &beta, C, A, B, out);         /* or start it ... */
/* ... work on the core, not touching the kernel's results or writing its inputs ... */
bk_wait();                                       /* ... and wait; bk_cycles() is the kernel's cycles */
```

The generated functions take the arguments in the order of the **PyTorch module's `forward()`**, the
results last; the header lists the names, shapes and element counts (`GEMM_A_ELEMS`, ...). That hides
the order the kernel itself takes its parameters in: bambu orders them by first use, which for gemm
turns `(alpha, beta, C, A, B, out)` into `(A, B, alpha, beta, C, out)`. If you call the kernel through
`bk_set_arg` yourself you need that order (the header comment gives it).

Compile for a Rev core with `riscv64-unknown-elf-gcc -march=rv64gc -static`, with `-I` for the
package directory and for `sw/rev` (`bambu_kernel.h`). Use Rev's own syscall wrappers for output
(`syscalls.h`, `rev_write`): newlib's `printf` and `malloc` need `brk(0)`, which Rev treats as out of
memory.

### The rules (the interface has no interlocks)

* Every argument is a pointer to contiguous, naturally aligned memory the program owns. Scalars are
  one-element arrays. Element type is what the header says (float32 or float64).
* From `*_start` until `bk_wait` returns, do not write the kernel's inputs and do not read or write
  its results. Reading the inputs is fine.
* The kernel's own memory (bambu's malloc pool and tables) is at 0x40000000 and up by default,
  about 390 KiB: keep your data out of it. Rev's stack ends just below, for `memSize` up to 1 GiB.
  The address is fixed when the kernel is synthesised (`bambu --base-address=<decimal>`), and the
  memory system must be built for it: see "Where the heap can go" in [Addressing.md](Addressing.md).
* One kernel run at a time; `*_start` while it runs stops the simulation. Running it again after
  `bk_wait` is fine (the arguments stay set).
* Kernels differ in size (MINI dataset here): the generated header has the element counts, and a
  `_Static_assert` on them in your program catches a kernel built for other dimensions.

## In your SST configuration

(What a system must provide for any core, and how to add the kernel on Vanadis too: [OwnSystem](OwnSystem.md).)

```python
sys.path.insert(0, "<soda-sst-system>/configs")
import bambu_rev

cpu = sst.Component("cpu", "revcpu.RevCPU")
cpu.addParams({..., "enableMemH": 1, "memSize": 1 << 30})     # memHierarchy for the core's memory
ctrl = cpu.setSubComponent("memory", "revcpu.RevBasicMemCtrl")
core_if = ctrl.setSubComponent("memIface", "memHierarchy.standardInterface")

kernel_if = bambu_rev.add_kernel(cpu, "gemm", model_dir="build/gemm/model")   # globals_file=... if it has
                                                                              # constants; kernel_clock=...
bus = sst.Component("bus", "memHierarchy.Bus")                # both ports in front of ONE cache
sst.Link("core_bus").connect((core_if, "lowlink", "1ns"), (bus, "highlink0", "1ns"))
sst.Link("kernel_bus").connect((kernel_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))
sst.Link("bus_l1").connect((bus, "lowlink0", "1ns"), (l1, "highlink", "1ns"))
...
import bambu_check                                           # once the memory is configured
bambu_check.check("build/gemm/model", ctrl_start=0, ctrl_end=0x7FFFFFFF, backend_size="2GiB",
                  rev_mem_size=1 << 30)                       # stops with the reasons if the kernel's memory
                                                              # does not fit (docs/Addressing.md)
```

`examples/rev_user/system.py` is the whole thing. What the system must provide:

* both memory ports reach the **same cache** (a `Bus` in front of the L1, or any common point), so
  the kernel sees what the core just wrote and the core sees the kernel's results;
* a memory controller whose range covers 0x40000000 and up, and zeroed backing
  (`"backing_init_zero": True`): the kernel's own memory starts zero;
* the SST elements on `SST_LIB_PATH` (`build/elements`); `add_kernel` adds the kernel's model library.

The kernel's clock is a parameter of `add_kernel` (`kernel_clock`), independent of the core's; the
cycles `bk_cycles()` reports are in that clock. Cache sizes, memory latency, core clock and so on are
yours to choose: none of them is specific to the kernel.

## How it behaves

* Reads and writes of the kernel go through its port into your memory system with its real latencies;
  with an ideal memory the kernel takes exactly what bambu's own testbench says ([Results](Results.md#the-engine-against-bambus-testbench)).
* `START` first waits, inside the coprocessor, for every store the core has queued, so the kernel
  sees the data the program has just written.
* The instructions are ordinary instructions of the core (Rev's `Xcoproc` extension): operands are
  read and `rd` written by the core, and the core does not stall while the kernel runs. `bk_wait`
  polls, there is no interrupt.
* The core's `machine` must include the extension: `RV64GC_Xcoproc` (the example config does).
  A program that reads the core's cycle counter (`rdcycle`) also needs `Zicntr`:
  `RV64GC_Zicntr_Xcoproc` (`--machine` in `configs/rev_system.py`).
* The core can work while the kernel runs: `scripts/overlap.sh` measures it ([Results](Results.md#the-core-works-while-the-kernel-runs)); the
  time of start, work and wait is the longer of the work and the kernel, plus about 1.5% when the
  work shares the L1 with it.

## Statistics

The kernel component registers five SST statistics, with one value added per run (so the count is
the number of runs, and sum, min and max are there too): `kernel_cycles`, `kernel_reads`,
`kernel_writes`, `kernel_stalls` (requests held up by back pressure) and `kernel_ignored`
(requests below `baseAddr`). In a config:

```python
import bambu_stats
bambu_stats.output("stats.csv")      # before the components are made
bambu_stats.enable(coproc)           # bambu_rev.add_kernel(..., stats=True) does this for you
```

`configs/rev_system.py`, `kernel.py` and `system.py` take `--stats-file stats.csv`.

## When it does not work

One table for both cores, roughly in the order you would meet the problems: building the program, before
the run, at start, during the run, then the results. The rules behind the memory rows are in
[Addressing](Addressing.md).

| You see | Core | Cause and fix |
|---|---|---|
| `relocation truncated to fit: R_RISCV_HI20` when linking | Vanadis | the kernel's memory is linked at 0x80000000 or above, which Vanadis's 2 GiB address space does not have: choose a lower `KHEAP` ([Addressing](Addressing.md#relocating-on-vanadis)) |
| `bambu_check: the program ... does not map the kernel's memory` | Vanadis | the program was not linked with the kernel's memory where `--heap-target` (or 0x40000000) puts it: link with `KHEAP` and `KHEAP_SIZE` there; the message gives the `make` line |
| `bambu_check: kernels 0 and 1 overlap` | Vanadis | two kernels with the same memory: give each its own target (`--kernel DEVICE:MODEL:TARGET`) |
| any other `bambu_check: ...`, and the run stops before it starts | both | the kernel's memory (recorded when the model was built) does not fit the memory system you configured: the message has the addresses and what to change. To move the kernel's memory instead, use `heap_target` / `--heap-target` ([Addressing](Addressing.md#relocating-the-kernels-memory)) |
| `Error: phdr, unable to allocate a block for addr=0x60000000` before the first instruction | Vanadis | the kernel's memory is linked too high for the program headers: `system.py` moves them, so this means a configuration of your own did not (`bambu_check.vanadis_phdr_address`) |
| `failed to decode instruction` at the first `bk_` call | Rev | the core's `machine` lacks `_Xcoproc`, or the Rev was not built from the `coproc-ext` branch |
| `cannot find a destination for address ...` at start | Rev | a Rev without the `coproc-ext` branch (the kernel's memory interface never took part in the init phases), or the kernel's interface is not connected |
| `Out of memory / Unable to expand system break` | Rev | newlib's `printf` or `malloc` in the program: use `rev_write` and static arrays |
| `the kernel read/wrote N bytes at 0x..., outside the memory that is served` | both | the kernel's run-time check: it names the address and the arguments `P0=...`; one of them (or the kernel's own memory) is not in the memory you configured |
| `response to a request that was not sent` | Rev | an address the memory does not serve: the controller's range or the backend's `mem_size` does not cover the kernel's memory (0x40000000 and up by default), or a pointer is outside the memory. Pass the range to the kernel (`valid_range`) to get the clearer message above |
| wrong cycle counts, then `response to a request that was not sent` | Rev | the kernel's memory overlaps Rev's stack: its base is below `memSize` |
| `SETARG n: the kernel has m arguments`, `START while the kernel is running` | both | the program broke the interface ([the rules](#the-rules-the-interface-has-no-interlocks)) |
| `kernel did not finish in N cycles` | both | a run longer than `max_cycles` (default 200 million kernel cycles): raise it (`--max-cycles`) if the kernel is just large, otherwise suspect the arguments |
| the first call is much slower than the rest | Vanadis | normal: the OS maps each page on first touch. `bk_touch(ptr, bytes)` maps a buffer's pages beforehand |
| results wrong only for trmm or symm (kernels with constant tables) | both | the constants were not loaded. Rev: pass `globals_file=` to `add_kernel` (`--globals`). Vanadis: call the generated `<kernel>_start`, which writes them, not `bk_set_arg` directly |
| results wrong or stale | both | read before `bk_wait`; inputs written while the kernel ran; a kernel built for other dimensions (a `_Static_assert` on the header's element counts catches this); the core's and the kernel's ports on different caches |

## On a Vanadis core

`package_kernel.sh` also writes `package/vanadis/`: its own `bambu_kernel.h` (`sw/vanadis/bambu_kernel.h`, the same
`bk_*` functions on Vanadis's RoCC instructions) and a `<kernel>_kernel.h` with the same `<kernel>_run` and
`<kernel>_start`, so a program is the same source on a Rev core and on a Vanadis core: `scripts/example_user.sh`
builds `examples/rev_user/gemm_chain.c` and `bicg_pair.c` for both (Vanadis: freestanding, `sw/link.ld`, no libc;
the configuration is `configs/system.py`). What differs: the kernel's own memory is reserved by the linker script
and mapped by the generated `<kernel>_start()` (it also writes the constants trmm and symm have), the first call is
slower (the OS maps a page on its first touch), and `USE.txt` in that directory has the compile and `sst` lines.
trmm and symm, which have constant tables, run through it from `examples/rev_user/trmm_symm.c` (checked against the
core's own computation; without the constants written trmm fails, with them it passes). The unit (`BK_UNIT` 0 to 3) selects which of up to four kernels the program calls; for several kernels in one program, each kernel's calls go in a file of its own compiled with its unit (`examples/rev_user/two_kernels.c`, gemm on unit 0 and bicg on unit 1 at once, in `scripts/example_user.sh`).

## Your own kernel (not a PolyBench one)

The flow takes any kernel that soda-benchmarks knows. `vadd_relu` (`out = relu(a + b)` on 64 floats; soda-benchmarks
commit 6cafe63 or later, `benches/Custom/vadd_relu/`) was written to try it, and it went through with nothing changed
here: bambu's testbench and PyTorch agree, and the kernel passes on the stand-alone host, a Rev core and a Vanadis core
(`scripts/polybench_host.sh vadd_relu`, then `polybench_rev.sh` and `polybench_vanadis.sh`), and from a program of
its own on both (`examples/rev_user/vadd_relu.c`, in `scripts/example_user.sh`). It has a comparison and a select, which
no PolyBench kernel has.

To add a kernel of your own, copy that one:

1. In soda-benchmarks, make `benches/<suite>/<name>/<name>.py` with an `nn.Module` whose constructor takes the
   dimensions by name, an `init_array(**dims, dtype=...)` returning the inputs in the order `forward` takes them
   (one tensor, or a tuple of them, comes back), and a `utils.py` next to or above it providing `generate_mlir`,
   `get_dataset_dimensions(kernel, dataset)` and `resolve_dtype` (`benches/Custom/utils.py` shows one with a
   dataset table of its own). `sb_cli list` then shows it; nothing else is registered.
2. `scripts/polybench_host.sh <name>`: it passes `--dataset MINI --dtype float32` to `sb_cli init`, so the kernel needs a
   `MINI` entry and float32 (float64 is the other type the test data supports; others are not tried).
3. `scripts/package_kernel.sh <name>` and [HOWTO-Rev](HOWTO-Rev.md) or [HOWTO-Vanadis](HOWTO-Vanadis.md) as for any kernel.

Not tried: kernels with constants of their own other than trmm and symm, more than one result besides bicg and mvt,
element types other than float32, and kernels much larger than the PolyBench ones (ML models, with weights and a heap that
never frees, fail in the flow before anything here is involved: see "Not covered").

## Not covered

Your own coprocessor, which is not a bambu kernel (see `examples/rev_memcoproc`). Two different
kernels in one system on a Rev core (each bambu kernel with `malloc` expects its heap at 0x40000000; the
kernel's memory can be moved, `heap_target` and [docs/Addressing.md](Addressing.md), but Rev takes one coprocessor per core;
a Vanadis core runs up to four, `scripts/polybench_vanadis_multi.sh`),
kernels with weights large enough to need loading at scale, other cores than Rev
and Vanadis, and your own PyTorch kernels
(the scripts build the PolyBench ones; `sb_cli` is the way to scaffold others, and then
`package_kernel.sh` applies to its experiment).
