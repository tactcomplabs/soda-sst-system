# Addressing: what a bambu kernel assumes about memory

The reference for where a kernel's memory is, what the system must provide for it, how to move it,
and the checks that catch a system that gets it wrong. Why this matters, in short, is in
[Overview](Overview.md#the-kernels-own-memory); using a kernel step by step is in
[HOWTO-Rev](HOWTO-Rev.md) and [HOWTO-Vanadis](HOWTO-Vanadis.md). Each statement says whether it was
checked; gemm (MINI) is the example throughout.

## The gemm kernel's files

`scripts/gemm_mini.sh` generates everything below into `build/gemm` (not in git; delete it and the
script makes it again).

| Stage | File |
|---|---|
| PyTorch source | `soda-benchmarks/benches/PolyBenchPyTorch/linear_algebra/blas/gemm/gemm.py` (`C := alpha*A*B + beta*C`) |
| Experiment (sb_cli) | `build/sb/gemm/` (`torchscript.py`, `Makefile`; MINI is NI=20, NJ=25, NK=30, float32) |
| LLVM IR from soda-opt | `build/sb/gemm/output/05_llvm_baseline.ll`: `forward_kernel(ptr x6)`, with `malloc`/`free` declared |
| Test data | `build/sb/gemm/output/testdata.h` (PolyBench's inputs and PyTorch's result) and `bambu_testbench.c`, the testbench bambu runs, made from it by soda-benchmarks' `scripts/gen_bambu_tb.py` |
| bambu output (the model directory) | `build/sb/gemm/output/bambu-devpanda-tb/baseline/`, linked from `build/gemm/model_dir`: `forward_kernel.v` (the kernel), `panda_libtech.v`, `tb_init.mem`, `tb_expected.mem`, `bambu-log`, `HLS_output/simulation/` (bambu's own testbench and the `mem_*.dat` initial values), and `model.json` ([ModelFormat](ModelFormat.md)) |
| verilator-sst model | `build/gemm/element/` (from `forward_kernel.v` and `panda_libtech.v`, by `scripts/build_kernel.sh` through `prepare_kernel.sh`), with `kernel_memory.json` |

The kernel module is `forward_kernel`: `clock`, `reset` (active low), `start_port`, `done_port`,
`idle_port`, arguments `P0..P5` (64-bit pointers) and two memory channels ([DESIGN](DESIGN.md)).

## 1. The kernel's own data is at fixed absolute addresses (checked)

bambu places the objects it allocates outside the top module from its base address, 0x40000000 by
default, and writes each address into the Verilog as a module parameter (`MEM_var_*`). For gemm they
are the objects of bambu's built-in `malloc`, which the IR calls for gemm's intermediate buffer:

| Address | Size | Object | Initial value (`HLS_output/simulation/mem_*.dat`) |
|---|---|---|---|
| 0x40000000 | 8 B | `freep` | 0 |
| 0x40000400 | 16 B | `base` | 0 |
| 0x40000800 | 384 KiB | `SAMM_pool` | 0 |
| 0x40060800 | 8 B | `SAMM_pool_free_pos` | 0 |

* **The system must provide that memory with those initial values.** For gemm they are all zero, so
  zeroed memory is enough.
* **Constant tables are nonzero there.** trmm and symm keep two 20x20 float tables at 0x40060c00 and
  0x40061400. bambu's image (`tb_init.mem`) carries them. On the no-core path they come with that image, which the
  host loads in the init phase; on Rev the coprocessor loads them in the init phase (`globalsFile`, a file
  `gen_driver.py` cuts from the image). On Vanadis the program writes them
  ([Relocating on Vanadis](#relocating-on-vanadis)).
* **The kernel stores absolute addresses in this memory** (`freep` holds 0x40000400). So the region
  cannot be moved by the program. It moves either at synthesis (below) or by translating the kernel's
  requests at run time ([Relocating the kernel's memory](#relocating-the-kernels-memory)).
* **The base can be changed at synthesis (checked).** `bambu --base-address=<addr>` moves all four
  objects together, keeping their layout. With `--base-address=1342177280` gemm's `MEM_var_*` parameters
  are 0x50000000, 0x50000400, 0x50000800 and 0x50060800, and the kernel runs on a Rev core with the
  same results and cycles as at 0x40000000. **Give the address in decimal**: `--base-address=0x50000000`
  is read as 0, which puts the objects at 0, 1024, 2048 and 395264 and turns bambu's null-pointer checks
  off. For the whole flow at another base, see [The flow at another base](#the-flow-at-another-base).

## 2. The argument pointers are free (checked)

`P0..P5` are plain 64-bit values given at start, and the kernel adds offsets to them. They can point
anywhere, including below 0x40000000. For gemm the order is A (600 floats), B (750), alpha, beta, C (500),
result (500), as soda-opt's outlining pass (`-soda-outline-bambu-code`) derived it from first use; a run with alpha and beta swapped fails, which confirms it.

bambu's testbench ignores requests below its base address, and so does `BambuKernelHost` (`baseAddr`).
On the core paths `baseAddr` is 0, since the program's data can be anywhere.

## 3. How the kernel accesses memory

* **Read size (checked).** bambu's testbench returns the channel width, 8 bytes, for every read, though a
  float needs 4. Reading 8 bytes for the last float of a buffer touches up to 4 bytes past it: harmless on
  flat memory, possibly an unmapped page under an MMU. With `readSize=1` the engine reads the size the
  kernel asks for (8, 32 or 64 bits). All 13 PolyBench kernels pass either way, with identical request
  counts and cycles within 1%. `readSize=1` is the default on the core paths (`bambu_rev.add_kernel`,
  `rev_system.py`, `system.py`); the no-core path keeps 0 to match bambu's testbench.
  `tests/pageend_test.sh <kernel>...` ends the generic driver's data exactly at a page boundary on Vanadis
  (`sw/driver.c -DARENA_AT_END`; the core itself faults on the next page, `-DPROBE_AFTER_ARENA`) and runs
  read size 1 and 0: all 13 kernels pass both ways. A kernel read of the last 8 bytes was not observed
  (the last argument is mostly a result), so an 8-byte read crossing the page end has not been seen to
  fail or succeed; read size 1 never reads past what the kernel uses.
* **Alignment (checked).** Addresses may be unaligned. The engine splits requests at cache-line
  boundaries, which also keeps each one within a page.
* **Virtual or physical.** The kernel sends whatever address it was given. Behind Vanadis's data TLB
  these are the program's virtual addresses, so the kernel's memory must be mapped in the process. On Rev
  they go to memory as they are.

## Where the heap can go in a Rev system

The gemm example on `configs/rev_system.py`, with the default base 0x40000000 (the program's arrays are
what the arguments point at):

![Memory layout of the gemm example on a Rev core](img/gemm_rev_memory.svg)

Three things in the system must agree with the kernel's memory, `B` to `B + 0x61000` (`B` is its base; 0x61000,
about 388 KiB, is gemm's 0x60808 bytes rounded up to whole pages):

| Constraint | Rule | If it is broken |
|---|---|---|
| The memory controller's range (`addr_range_start` .. `addr_range_end`) | covers `B` to `B + 0x61000` | `response to a request that was not sent` |
| The backend's size (`mem_size` of `simpleMem`; the range starts at 0, so this is the highest usable address) | at least `B + 0x61000`, and at least the top of Rev's stack | the same message |
| Rev's own address space, `[0, memSize)`: the program's static data and heap segment (up to `maxHeapSize`) from the bottom, the stack ending at `memSize - 1024` | `B` outside the stack and the heap segment; safest is `B >= memSize` | the stack and the kernel's memory overlap: wrong cycle counts, then the same fatal error |

The kernel's port bypasses Rev's segment checks, so Rev never reports a kernel memory inside its own
range. The overlap is silent until something uses both.

`configs/rev_system.py`'s default (`memSize` 1 GiB, kernel memory at 0x40000000, controller range to
0x7FFFFFFF, backend 2 GiB) is one consistent choice: the kernel's memory sits just above Rev's range and
inside the controller's. To move it, change `B` and the memory settings together:

* below 2 GiB: nothing else to change if `B + 0x61000 < 2 GiB` and `B >= memSize`;
* above 2 GiB: raise `addr_range_end` and the backend's `mem_size` past `B + 0x61000`;
* with a larger `memSize`: keep `B >= memSize`, or be sure the program never reaches `B`.

Checked with gemm on `configs/rev_system.py` (controller range 0 to 0x7FFFFFFF, backend 2 GiB,
`memSize` 1 GiB) and variations of it. "Passes" is 0 of 1500 results wrong and the normal cycles:

| Kernel memory at | System | Result |
|---|---|---|
| 0x40000000 | default | passes |
| 0x50000000 | default | passes |
| 0x20000000 | default (inside Rev's 1 GiB, below the stack and clear of its heap segment) | passes, with a `bambu_check` warning |
| 0x40000000 | `memSize` 2 GiB (the stack moves to 0x7FFFFC00, so the kernel's memory is inside Rev's range) | passes (the program never reaches it) |
| 0x3FFFF000 | default (overlaps the top of Rev's stack at 0x3FFFFC00) | wrong cycle counts, then fatal |
| 0x80000000 | default (above the controller's range) | fatal |
| 0x80000000, 0x100000000 | range to 0x1FFFFFFFF, backend 8 GiB, kernel built at that base | passes |
| 0x80000000, 0x100000000, 0x1FFF00000 | the same system, the default model relocated there | passes |
| 0x40000000 | backend 1 GiB | fatal |
| 0x50000000 | backend 1 GiB or 1280 MiB | fatal |
| 0x40000000 | backend 256 MiB | fatal (Rev's stack, ending at 0x3FFFFC00, is above it) |

### The checks

**Before the run (static).** `scripts/build_kernel.sh` records the kernel's memory in
`<element_dir>/kernel_memory.json` (`base`, `end` and each object: the starts are the Verilog's `MEM_var_*`
parameters, the sizes those of bambu's `mem_*.dat` files; `scripts/kernel_memory.py`).
`configs/bambu_check.py` compares it with the system when the configuration is read, and stops with the
numbers if the memory is outside the controller's range, past the backend's `mem_size`, or overlapping Rev's
stack (the top 1 MiB + 1 KiB of `memSize`). Given the program (`rev_exe`), it also stops on an overlap
with the program's code, data or bss, and warns about memory inside Rev's heap segment (up to
`maxHeapSize`, which Rev compares as an address; `rev_system.py --max-heap` sets it and passes it on as
`rev_max_heap`, and a system that sets it itself must pass the same value. Checked: gemm at `--heap-target
0x08000000` warns about the heap segment with `--max-heap` 0x10000000 and 0x20000000, and only about
`memSize` with 0x1000000; all pass). A
system of your own calls it the same way `configs/rev_system.py`, `configs/kernel.py` and
`examples/rev_user/system.py` do:

```python
import bambu_check
bambu_check.check(element_dir, ctrl_start=0, ctrl_end=0x7FFFFFFF, backend_size="2GiB", rev_mem_size=1 << 30)
```

It does not see the argument pointers (the program chooses them at run time). A model built before
`kernel_memory.json` existed gets a notice and no check; rebuild it with `build_kernel.sh`. It catches the
simple mistakes; it is not a proof.

**During the run.** The kernel checks what the static check cannot see. The three kernel components take
`validStart` and `validEnd` (inclusive: the addresses the memory actually serves, after relocation), and a
request outside them stops the simulation with

```
the kernel read 8 bytes at 0x14598, outside the memory that is served, 0x40000000-0x7fffffff.
Its arguments: P0=0x14598, P1=0x139e0, ... A pointer that is not in that memory, or a kernel memory (its heap) the system does not provide
```

(a relocated address also gives the kernel's own address), instead of the later `response to a request
that was not sent`, which names nothing. `bambu_check.valid_range(ctrl_start, ctrl_end, backend_size)`
computes the range (the controller's, cut at the backend's size); `bambu_rev.add_kernel(...,
valid_range=...)` or `host.addParams({"validStart": ..., "validEnd": ...})` passes it. `rev_system.py`,
`kernel.py`, `kernel_pair.py` and `examples/rev_user/system.py` do this, and `rev_system.py --valid-range
FIRST,LAST` overrides it to try the check. It costs a comparison per request and no cycles. It finds a bad
pointer only when the kernel reaches it, and it cannot tell that the memory system itself is configured
differently from the range it was given.

### When Rev's own heap or stack grows too large

What a Rev program can and cannot do with memory (`tests/rev_limits.sh`, `sw/rev/limits.c`, a Rev core
with `memSize` 1 GiB and no memory system):

* **`malloc` does not work.** newlib's first `brk(0)` is fatal (`Out of memory / Unable to expand system
  break (brk)`), so programs use static arrays, as the examples do.
* **`brk` memory is not mapped.** `rev_brk(end + 16 MiB)` returns, and touching the new memory stops with
  `Segmentation Fault: Virtual address 0x1012f9f ... was not found in any mem segments`.
* **`mmap` is the heap, capped at `maxHeapSize`** (an address; a quarter of `memSize` by default, 0x10000000
  for 1 GiB). It hands out 16 MiB at a time from the end of the static data, then stops with `Out Of Memory
  --- Attempted to expand heap to 0x10012fa1 which goes beyond the maxHeapSize = 0x10000000`. (The
  addresses repeat after the first 16 calls; not investigated.) Nothing a program does reaches 0x40000000,
  the kernel's memory.
* **The stack is a 1 MiB segment below the stack top**, of which a program gets about 1 MiB less 1 KiB.
  The first access below it stops the run (`Segmentation Fault: Virtual address 0x3feffee8 ...`), so a
  small overrun is not silent.
* **The kernel's accesses are not checked against Rev's segments**, so a kernel memory inside Rev's range
  shows up only as wrong data (the 0x3FFFF000 case above).

### Kernel memory above 2 GiB

Two ways work, and both pass with gemm's normal cycles: the default kernel relocated there (simpler, no
rebuild), or a kernel built at that base. The memory system must reach it, for example
`rev_system.py --mem-end 0x1FFFFFFFF --backend-size 8GiB` for anything up to 8 GiB; Rev's `memSize`
(`--mem-size`, 1 GiB by default) can stay below it. Also run (`tests/relocate_test.sh`): `memSize` 4 GiB
with the kernel's memory at 4 GiB (Rev's stack then at 0xFFFFFC00), the kernel's memory at 12 GiB with a
16 GiB backend, and `memSize` and the kernel's memory at 64 GiB with a 128 GiB backend.

**A kernel built at 2 GiB or more needs sized address parameters.** bambu writes each object's address as
an unsized decimal, in the declaration (`parameter MEM_var_12_0=2147483648`) and in the override at the
instantiation. An unsized decimal is a signed 32-bit value, and a parameter without a range takes the type
of its override, so 2147483648 becomes negative and is sign-extended to 64 bits: the kernel's first request
goes to 0xFFFFFFFF80000000. A width (`64'd2147483648`) fixes it. bambu from the
`spike/devpanda-macos-testbench` branch of the fork writes the sized form (`write_module_parametrization_decl`
and `write_module_parametrization` in `src/design_flows/backend/ToHDL/writer/verilog_writer.cpp`), and
`scripts/build_kernel.sh` sizes any parameter still unsized before building the model, so Verilog from an
older bambu works too.

### The flow at another base

`BAMBU_BASE_ADDRESS` (decimal or 0x...; soda-benchmarks' `c_to_verilog_devpanda_tb.sh` converts it, since
bambu reads 0x... as 0) makes the whole flow, bambu's own simulation included, use another base, and
`kernel.py` takes the base and its 1 GiB memory window from `kernel_memory.json`. gemm through
`scripts/polybench_host.sh` at 0x50000000 and at 0x80000000 gives the same cycles as at the default
(testbench 123,484, ideal memory 123,482, L1 272,327 in the third run). At 0x100000000 (4 GiB) bambu's own
testbench reports a failure, so the flow stops there; a kernel built at that base still runs on Rev, so
the limit is in bambu's simulation.

## Relocating the kernel's memory

![Relocation: the engine translates the window's addresses, the arguments pass unchanged](img/relocation.svg)

The kernel can be moved without being rebuilt: its component translates the address of every request in a
window, and only the address. Three parameters of `BambuKernelHost`, `BambuKernelRoCC` and the Rev
coprocessor (default: off):

| Parameter | Meaning |
|---|---|
| `relocateFrom` | start of the window, in the kernel's own addresses (default `baseAddr`) |
| `relocateSize` | its size; 0 is no relocation |
| `relocateTo` | where it lands in the system; `relocateTo - relocateFrom` must be a multiple of the cache line size (64), checked at setup |

An address `a` in the window is sent as `a - relocateFrom + relocateTo`; anything else is unchanged.
`BambuKernelEngine::translate` applies it to each request, to the constants and image loaded in the init
phase, and to the ideal memory, so the kernel's data and constants move together. The "ignored below
`baseAddr`" filter acts on the kernel's own address, before translation. No cycles are added.

**Why it is consistent:** the pointers the kernel stores in its own memory (`freep` holds 0x40000400) stay
in the kernel's address space, and only the kernel reads them back, so each use is translated again on
the way out. Responses carry no address the kernel uses.

* **Core paths (Rev, RoCC):** the window is the kernel's own memory. `bambu_rev.add_kernel(...,
  heap_target=0x50000000)` and `rev_system.py --heap-target 0x50000000` set the three parameters from
  `kernel_memory.json`. The program's argument pointers are outside the window and pass unchanged.
  `bambu_check` checks the moved range.
* **No-core path:** the arguments live in bambu's image above the kernel's memory, so the window is the
  whole image, from the kernel's base to the end of its highest region (`image_end` in `kernel_memory.json`).
  `bambu_check.relocation_params(..., host=True)` works it out, and `kernel.py --heap-target` and `kernel_pair.py`
  pass it to the host; `bambu_check` checks the same window, so the check and the run cannot disagree.
* **Several instances:** each gets its own target, and `bambu_check.check_instances` checks them (each
  against the system, none overlapping). `configs/kernel_pair.py` runs two instances of one model on one
  L1 and memory, at 0x40000000 and 0x50000000 by default.

**Several instances of one model need verilator-sst at commit e422a36 or later.** The model reads and
writes its ports through VPI, which looks names up in the thread's *current* Verilated context. Before that
commit both instances' accesses went to the same context, so both engines drove one model: the runs still
pass, but both report the same cycles and the second makes fewer requests than a single run (34,554 or
34,443 reads against 34,555). The commit sets the context before each access
(`verilator-sst-element/verilatorSSTSubcomponent.cpp.in`); models must be rebuilt after updating. This is
why `tests/relocate_test.sh` compares request counts, not only PASSED.

Checked (`tests/relocate_test.sh`, and the runs listed): on a Rev core gemm moved to 0x50000000 gives the
cycles of the unmoved run, and so does trmm with its constant tables. With a 1 GiB backend, where
0x40000000 is not backed, the unmoved kernel is stopped by `bambu_check` and the one moved to 0x20000000
passes. On the no-core path, a memory that starts at 0x50000000 runs the kernel moved there, so no request
keeps the old address. Two instances give the request counts of a single run for gemm, trmm and symm
(constant tables), bicg (two results) and syrk (e.g. trmm 29,667 reads and 16,844 writes), including a
second instance placed right after the first, at the end of bambu's image (0x40062d00).

**Limits.** A kernel that returned a pointer into its own memory to the program would hand it a
kernel-space address (the PolyBench kernels return results through their arguments). No argument pointer
may lie in the window. Rev takes one coprocessor per core, so several instances are a no-core or Vanadis
arrangement.

### Relocating on Vanadis

![The address space of a Vanadis program with up to four kernel memories](img/vanadis_address_space.svg)

Behind Vanadis's data TLB the kernel's requests are the program's virtual addresses, so the kernel's memory
must be mapped in the process, and the program says so when it is linked:

* `sw/link.ld` places the kernel's memory (`.kheap`, NOLOAD) at `KHEAP` (default 0x40000000) for
  `KHEAP_SIZE` bytes (default 0x61000) and defines `__kheap_start` and `__kheap_end`, which the program
  touches page by page (the OS maps a page on first touch, about 9 µs each). `make -C sw KHEAP=0x50000000
  [KHEAP_SIZE=...] [OUT=gemm_k50]` links it elsewhere. A kernel with constants (trmm, symm) extends past
  0x61000 and needs `KHEAP_SIZE` (`scripts/kheap_size.py` gives it).
* `configs/system.py --heap-target 0x50000000` sets the RoCC unit's `relocateFrom`/`Size`/`To`, and
  `validStart`/`validEnd` to the core's 32-bit address range.
* `bambu_check.check_program` reads the program's ELF segments and stops the run, naming the address and
  the `make` line, if they do not map the kernel's (relocated) memory. Without it the run completes and is
  wrong: with the program linked at 0x50000000 and the kernel not relocated, 486 of 500 results are wrong
  and nothing says why.
* **Constants are written by the program.** `globalsFile` writes memory behind the cache at the kernel's
  addresses, which on Vanadis are virtual and map to other physical pages (6,888 of 19,212 bytes wrong). So
  `gen_driver.py` puts them in `kernel_data.h` and the program writes them into its kernel memory; the
  generated `<kernel>_start` does the same.

**Vanadis's address space is 0x1000 to 0x7FFFFFFF (2 GiB).** The loader puts a 256 MiB brk heap right after
the program's highest segment, then the program headers at `program_header_address` (default 0x60000000),
then the stack. With the kernel's memory above about 0x4FF9F000 the brk heap would run into the headers, so
`system.py` moves `program_header_address` above it (`bambu_check.vanadis_phdr_address`), and stops with the
highest usable address, about 0x6FEFEFF0, if even that does not fit. There is no memory above 2 GiB on
Vanadis; the arrangements above 2 GiB are Rev ones.

The limit is fixed in the Vanadis OS model (SST 16.0 elements, `vanadis/os/`), not by a parameter or by this
repository's configuration:

* `VirtMemMap` allocates a process's virtual addresses from `FreeList(0x1000, 0x80000000)`
  (`include/virtMemMap.cc`), whatever the program is linked for.
* `vnodeos.cc` sets the stack top to 0x7FFFFFF0, the 32-bit MIPS layout (its comment says it is "used for
  RISCV as well").
* The OS maps its devices above it, `/dev/rdmaNic` at 0x80000000 and `/dev/balar` at 0x80100000.
* The brk heap (`initBrk`) is a fixed 256 MiB region after the program's highest segment.
* The only layout setting is the node OS's `program_header_address`, which `system.py` sets when needed.

Not the limit: the physical memory (4 GiB here, `physMemSize`) and the memory controller's range, which are
this repository's settings. The load/store queue's `address_mask` is Vanadis's 64 bits by default; `system.py`
sets it to 32 bits (0xFFFFFFFF) to match the 2 GiB address space, and gives the kernel the same 32-bit range
(`validStart`/`validEnd`). Raising it alone would not help: going higher would mean changing and rebuilding
Vanadis.

If you hit it: a kernel memory linked too high ends the run before the first instruction with `Error: phdr,
unable to allocate a block for addr=0x60000000 size=4096` and `Assertion failed: (0), function addRegion,
file virtMemMap.cc`; `bambu_check` reports it first (`system.py` runs it). A program with its kernel memory
at 0x80000000 or above does not link: `relocation truncated to fit: R_RISCV_HI20` (with `-mcmodel=medany`,
`R_RISCV_PCREL_HI20`), since the program, at 0x10000, cannot address a symbol that far up.

Checked by `tests/relocate_test.sh`: gemm linked at 0x50000000 with the kernel relocated there gives the cycles
of the unrelocated run, and the static check stops a run whose kernel is relocated but whose program is not linked
there. Checked by hand: gemm at 0x68000000 (with the program headers moved to 0x78061000) gives the same cycles, the
check stops one at 0x70000000, and trmm, symm, bicg and syrk relocated to 0x50000000 give exactly their unrelocated
cycles.

### Several kernels on one Vanadis core

A Vanadis core has four RoCC units, one per custom opcode (custom-0 to custom-3), where Rev has one
coprocessor. `configs/system.py` attaches `--device`/`--element-dir` to custom-0 and each `--kernel
DEVICE:MODEL_DIR[:HEAP_TARGET]` to the next unit, each with its own memory interface on the processor bus.
`bambu_check.check_disjoint` stops a configuration whose kernels' memories overlap (two kernels built for
0x40000000 need different targets), and `check_program` checks the program maps each one. `sw/link.ld`
reserves `KHEAP1` to `KHEAP3` (with `KHEAPn_SIZE`) for the second to fourth kernel.

`scripts/polybench_vanadis_multi.sh <A> <B> [<C> [<D>]]` (`sw/drivern.c`) runs two to four kernels at once:
A on custom-0 where it was built, the others on custom-1 to custom-3 moved to 0x50000000, 0x51000000 and
0x52000000 (`T1` to `T3`), each with its own data from bambu's testbench (`gen_driver.py` with a name
prefix), arena and constants. All pass, every result right (checked by hand; two gemm instances, atax + gesummv
and atax + gesummv + bicg are also in `tests/relocate_test.sh`):

| Kernels | Notes |
|---|---|
| two gemm instances (`sw/gemm2.c`) | first runs 453,809 and 455,356 cycles, against 455,280 alone (`sw/gemm.c`) |
| atax + gesummv | atax 126,998 / 84,826 / 84,805 (alone 128,077 / 83,309 / 83,335); gesummv 36,614 / 31,964 / 31,545 (alone 36,253 / 31,735 / 31,351) |
| trmm + atax, symm + trmm | constant tables in one kernel and in both |
| bicg + mvt | two results each |
| threemm + syr2k, gemver + doitgen, gemm + twomm | |
| trmm + atax + bicg | three units |
| gemm + symm + mvt + syrk | all four units |

The kernels slow each other little. Two kernels given the same memory are stopped by `check_disjoint`.

**On the no-core path** two different kernels run the same way (`kernel_pair.py --device1 --model1
--element-dir1`). atax + gesummv, trmm + atax and bicg + mvt pass, each kernel with exactly the request counts
of its single run (atax 8,276 reads and 3,511 writes), so the models are independent. Their cycles are not a
measure of contention alone: `kernel_pair.py` puts a `memHierarchy.Bus` in front of the shared L1, which the
single-kernel `kernel.py` does not have, so atax's 70,627 cycles alone against 105,608 with gesummv include the
extra hop as well as the sharing. On Vanadis both kernels already share the processor bus, the TLB and the caches
alone or together, and the kernels slow each other little.

## How each core sees addresses

* **Vanadis:** virtual addresses through the core's TLB. The kernel's memory must be mapped in the process
  (`KHEAP` at link time), and relocation needs the program linked at the target.
* **Rev:** a segment-checked virtual address space whose addresses go to memHierarchy as they are. The
  kernel, with its own port on the core's cache, uses the program's pointers directly. Its memory at
  0x40000000 needs nothing from the program: it is memory above Rev's stack (which ends at `memSize - 1024`,
  0x3FFFFC00 for 1 GiB). A program that wanted that range for itself would have to `mmap` it, which only
  succeeds inside Rev's heap segment, so it would need a larger `maxHeapSize` (`rev_system.py --max-heap`) or
  a kernel built at a lower base. The kernel's port bypasses Rev's segment checks, which is one reason the
  core paths read only the size the kernel asks for.
* **More than one kernel:** every bambu kernel that uses `malloc` expects its memory at the same address,
  so kernels need different bases (rebuild with `--base-address`) or, without rebuilding, a relocation
  target each, in a memory system that covers all of them. This holds on any core, including Vanadis,
  where all kernels serve one process.

## Not checked

What has not been checked about the kernel's memory is listed with the rest of the open work, in
[Overview, "Limits and open work"](Overview.md#limits-and-open-work). The details are in the sections above.
