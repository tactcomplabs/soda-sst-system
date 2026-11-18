# Overview: how it fits together, and which path to use

Read this before the HOWTOs. It explains the parts of the repository, why each one exists, and how
to choose between the three ways of running a kernel. The other docs explain how to do each step.

## The problem this solves

soda-benchmarks turns a PyTorch kernel into Verilog (soda-opt, then bambu) and checks it with
bambu's own testbench. That testbench *is* the whole simulation: it holds the memory, starts the
kernel and checks the answer. It shows the RTL computes the right thing. It does not show the kernel works
**in a system**, where it shares memory with a core, goes through caches and has to wait for DRAM.

This repository puts the same Verilog into an SST system. A core (or a stand-in for one) sets up
the data, starts the kernel and checks the result, and the kernel's memory requests go through a
real memHierarchy.

## The pieces

![From a kernel to a system](img/flow_and_hosts.svg)

**1. The flow builds the kernel once.** `scripts/polybench_host.sh <kernel>` runs PyTorch → soda-opt
→ bambu → Verilator and leaves everything in `build/<kernel>/`. Every other step reads from there,
so this script always runs first, whichever core you use later.

| Artifact | What it is | Who reads it |
|---|---|---|
| `build/<kernel>/model/` | the Verilated kernel as an SST subcomponent library (`--model-dir`) | every SST configuration |
| `model/kernel_memory.json` | where the kernel's own memory is and how large it is (see [below](#the-kernels-own-memory)) | `bambu_check`, relocation, `kheap_size.py` |
| `exp/output/bambu-devpanda-tb/baseline/` | bambu's testbench: the input image and the expected output (`--run-dir`) | the no-core run; `gen_driver.py` for the generic programs |
| `build/<kernel>/package/` | a C header to call the kernel from your own program (`package_kernel.sh`) | your program |
| `build/elements/` | this repository's SST element libraries (`sodakernel`, `sodarev`) | SST, through `SST_LIB_PATH` |

**2. One engine, three owners.** `BambuKernelEngine` turns the kernel's native bambu memory ports into
SST memory requests. The engine is the same in every setup. What changes is the component that *owns* it,
meaning the component that starts the kernel and passes its arguments:

| Owner | SST library | Who starts the kernel | Configuration |
|---|---|---|---|
| `BambuKernelHost` | `sodakernel` | the component itself, standing in for bambu's testbench | `configs/kernel.py` |
| `BambuKernelRoCC` | `sodakernel` | a program on a Vanadis core, via RoCC instructions | `configs/system.py` |
| `BambuKernelRevCoProc` | `sodarev` | a program on a Rev core, via Rev's `Xcoproc` instructions | `configs/rev_system.py` |

The engine is shared, so a difference in cycles between the setups comes from the memory system
and not from the kernel model. With ideal memory the engine matches bambu's own cycle count to
within 2 cycles on all 13 PolyBench kernels ([Results](Results.md#the-engine-against-bambus-testbench)).

## Choose a path

Start without a core. Then choose a core only if you need software in the loop.

| | No core | Vanadis core | Rev core |
|---|---|---|---|
| **Use it to** | check the RTL in a memory system and see what memory latency costs it | run a program with an MMU, TLB and OS (page faults, virtual memory), or several kernels on one core | run a program on a simple core with a short setup, or put the kernel's memory above 2 GiB |
| **Configuration** | `configs/kernel.py` | `configs/system.py` | `configs/rev_system.py` |
| **Script** | `polybench_host.sh` | `polybench_vanadis.sh`, `polybench_vanadis_multi.sh` | `polybench_rev.sh` |
| **Step by step** | — | [HOWTO-Vanadis](HOWTO-Vanadis.md) | [HOWTO-Rev](HOWTO-Rev.md) |
| **Kernels per system** | 1 or 2 (`kernel_pair.py`) | 1 to 4, one per RoCC unit | 1 (Rev takes one coprocessor per core) |
| **Program** | none: bambu's test image | freestanding C, no libc (`riscv64-elf-gcc`) | newlib C (Rev's toolchain), but no `printf`/`malloc` |
| **Kernel addresses** | physical | virtual, through the core's data TLB | the program's addresses, passed straight to memory |
| **Address space** | the memory you configure | 2 GiB | up to 128 GiB tested |
| **Needs beyond SST** | nothing | `riscv64-elf-gcc` | Rev built from the `coproc-ext` branch |
| **Things to know** | the only path with an ideal-memory reference (`--ideal-latency 0`) | the first kernel run is slow: the OS maps each page on first touch | no MMU, so no page-mapping cost; Rev must be told the `Xcoproc` extension (`RV64GC_Xcoproc`, the default in the configs) |

In practice:

- **"Is my generated Verilog right, and how sensitive is it to memory?"** No core. It is the
  fastest path and needs no program. `--ideal-latency 0` reproduces bambu's testbench timing, so any extra
  cycles in a run with caches are memory-system cost.
- **"How does the kernel behave next to real software?"** Use a core. Choose **Rev** if you just want
  a program to drive the kernel and want the simplest setup. Choose **Vanadis** if virtual memory
  matters to the question, or if you need more than one kernel on a core.
- **"I have my own SST system."** Build the kernel with the flow, then follow [OwnSystem](OwnSystem.md).
  Rev has a one-call helper (`bambu_rev.add_kernel`). On Vanadis you copy the kernel parts of `configs/system.py`.

Both cores call the kernel through the same C API (`<kernel>_run`, `<kernel>_start`, `bk_wait`), so one
program source builds for either ([Integrating](Integrating.md)). Switching cores later costs little.
On both, `*_start` returns at once, so the core can do other work while the kernel runs, then poll with `bk_wait`.

## The kernel's own memory

Most of the addressing machinery exists because of this one fact. **A bambu kernel keeps its own data
at a fixed address chosen at synthesis**: bambu's `malloc` pool and any constant tables, at 0x40000000
and up, about 390 KiB for gemm. The program does not own that memory and cannot see it. The
system has to provide it anyway. That leads to:

| Mechanism | Why it exists | When you meet it |
|---|---|---|
| `kernel_memory.json` | records where that memory is, read from bambu's output | written by the flow; read by the tools below |
| `bambu_check` (`configs/bambu_check.py`) | catches a system that does not serve that memory, *before* the run, with a message saying what to change | the run stops at startup with `bambu_check: ...` |
| `validStart`/`validEnd`, `--valid-range` | catches a bad *argument pointer* while the kernel runs, since the static check cannot see pointers | a run stops naming an address and the arguments |
| `KHEAP` in `sw/link.ld` (Vanadis) | under an OS, memory only exists if the program maps it, so the program is linked with the kernel's range reserved | building a Vanadis program |
| `--heap-target` / `heap_target` (relocation) | moves the kernel's memory at run time without rebuilding the kernel | two kernels in one system (each wants 0x40000000), or a memory system without 0x40000000 |
| `bambu --base-address` | synthesises the kernel at another address | rarely; see below |

**Relocation or `--base-address`?** Use relocation (`--heap-target`). It needs no rebuild, adds no
cycles and moves constant tables with the heap. Rebuild with `--base-address` only if you need the
generated Verilog itself to use another address. Then the constant tables (trmm, symm) have to be
regenerated from that build, and bambu's own testbench fails at 4 GiB or above. Details:
[Addressing](Addressing.md).

**Several kernels in one system** each need their own memory range, so every kernel after the first
gets a `--heap-target` (`--kernel DEVICE:MODEL:TARGET` on Vanadis, `--target0`/`--target1` in
`kernel_pair.py`). Two instances of the *same* kernel also need a verilator-sst with the
per-instance VPI fix (commit e422a36 or later).

## Smaller choices

| Option | Default | Change it when |
|---|---|---|
| `--ideal-latency N` (no core only) | off | you want the memory-free reference: 0 is bambu's testbench timing. Kernel cycles grow linearly with N, so the slope shows how latency-bound the kernel is |
| `--runs N` / `RUNS=N` | 3 in the core scripts, 1 without a core | the first run has cold caches (and, on Vanadis, unmapped pages); compare later runs for steady state |
| `--read-size` | 1 on cores, 0 without a core | 0 reads the full 8-byte channel width, as bambu's testbench does; 1 reads only the bytes the kernel asks for, so it never reads past the end of the program's data |
| `--stats-file` | off | you want per-run cycles, reads, writes and stalls as a CSV instead of from the log |
| `--kernel-clock` / `kernel_clock` | 1 GHz | the kernel runs at a different clock from the core; `bk_cycles()` counts in the kernel's clock |

**Which program to run on the core?**

- The **generic driver** (`sw/driver.c`, `sw/rev/driver.c`) is generated from bambu's testbench for any
  kernel. Use it to check that a kernel works on a core. The `polybench_*` scripts use it.
- **Your own program** with the header from `package_kernel.sh`. Use it when the kernel is part of a larger
  computation. `examples/rev_user/` has worked examples for both cores.
- `sw/gemm.c` and `sw/rev/gemm.c` are the first hand-written gemm programs. `gemm_mini.sh` and the
  relocation test still use them, but they are not a template. Start from `examples/rev_user/` instead.

## What is not supported

- Two different kernels on one Rev core: Rev takes one coprocessor per core. Use Vanadis or the no-core path.
- More than one core.
- Kernels much larger than PolyBench MINI (ML models with weights). They fail in the soda-benchmarks flow
  before reaching anything in this repository.
- A core with neither RoCC nor a coprocessor interface. This would need a fourth owner, for example a
  memory-mapped device ([OwnSystem](OwnSystem.md#other-cores)).

What has been measured is in [Results](Results.md); why the system is built this way is in [DESIGN](DESIGN.md).
