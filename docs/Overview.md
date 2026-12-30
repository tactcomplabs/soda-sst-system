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

## SST in brief

For readers from the hardware side who have not used SST. The terms in the order these docs use them:

| Term | What it is here |
|---|---|
| SST | the Structural Simulation Toolkit: a discrete-event simulator. A simulation is a graph of components joined by links, built by a Python *configuration* and run with `sst config.py -- <its options>` |
| component, subcomponent | a simulated object, a C++ class from an element library. A subcomponent sits in a named *slot* of a component: the kernel's Verilator model is a subcomponent in the slot `model` of its owner |
| element library | a shared library of components (this repository builds `sodakernel`, `sodarev`, `sodaexample` into `build/elements`); SST finds them on `SST_LIB_PATH` and in its own install |
| link, port, latency | a connection between two components' named ports, with a latency: a message on a `1ns` link arrives 1 ns later. In memHierarchy, `highlink` faces the core and `lowlink` faces memory |
| memHierarchy | SST's library of caches and memory: `Cache`, `Bus` (joins several ports in front of one cache), `MemController` with a backend (`simpleMem`: a fixed access time), a directory for coherence |
| StandardMem, `standardInterface` | memHierarchy's request interface (read, write, response) and the subcomponent that turns those requests into memHierarchy messages. The engine turns bambu's memory ports into StandardMem requests |
| init, setup, run, complete, finish | a simulation's phases. In *init*, before time starts, components exchange messages and memory can be written without taking time: that is how bambu's image and a kernel's constants are loaded. *finish* is where results are printed |
| statistic | a named counter a component registers (`kernel_cycles`, `CacheHits`); enabled per component and written to a CSV file |
| Vanadis | a RISC-V core in sst-elements: out of order, with an emulated Linux (virtual memory, pages mapped on first touch, a program's output to `stdout-<pid>` files). It takes accelerators through *RoCC*, the custom-0 to custom-3 opcodes |
| Rev | a RISC-V core for SST from Tactical Computing Labs: simpler timing (a cost per instruction), no MMU. It takes a coprocessor; this repository uses its `coproc-ext` branch (the `Xcoproc` extension and `RevMemCoProc`) |
| owner | this repository's term: the component that holds the kernel and starts it (`BambuKernelHost`, `BambuKernelRoCC`, `BambuKernelRevCoProc`) |
| "device" | several things: the kernel's name in the configurations (`--device gemm`, the model's library name); bambu's target library (`BAMBU_DEVICE`, nangate45); the `BambuKernelDevice` helper class; and, in [Extension](Extension.md), the coprocessor a custom opcode selects. The text says which |
| Verilator "Direct" model | verilator-sst's subcomponent around the Verilated kernel that its owner drives through function calls (read and write a port), not through SST links; built by `scripts/build_kernel.sh` as `verilatorsst<kernel>Direct` |
| Miranda, merlin | a memory-traffic generator (`configs/baseline.py`), and SST's network library (the router in the Vanadis system) |
| `sst-info <library>.<Component>` | lists a component's parameters, ports and statistics |

## The pieces

![From a kernel to a system](img/flow_and_hosts.svg)

**1. The flow builds the kernel once.** `scripts/polybench_host.sh <kernel>` has soda-benchmarks run PyTorch →
soda-opt → bambu, which leaves the kernel's model directory ([ModelFormat](ModelFormat.md)) in its experiment,
`build/sb/<kernel>/`. `scripts/prepare_kernel.sh` then makes the kernel's work directory, `build/<kernel>/`, from that
model directory, wherever it came from. Every other step reads from the work directory, so a kernel is prepared first,
whichever core you use later.

| Artifact | What it is | Who reads it |
|---|---|---|
| `build/<kernel>/model_dir` | a link to the kernel's model directory: bambu's Verilog, its testbench's input image and expected output, and `model.json` (`--model`) | the no-core run; `gen_driver.py` and `gen_kernel_api.py` |
| `build/<kernel>/element/` | the Verilated kernel as an SST subcomponent library, built by `prepare_kernel.sh` (`--element-dir`) | every SST configuration |
| `element/kernel_memory.json` | where the kernel's own memory is and how large it is (see [below](#the-kernels-own-memory)) | `bambu_check`, relocation, `kheap_size.py` |
| `build/<kernel>/package/` | a C header to call the kernel from your own program (`package_kernel.sh`) | your program |
| `build/sb/<kernel>/` | soda-benchmarks' experiment, where `polybench_host.sh` has the model directory made | `polybench_host.sh` only |
| `build/elements/` | this repository's SST element libraries (`sodakernel`, `sodarev`, and `sodaexample` for `examples/rev_memcoproc`) | SST, through `SST_LIB_PATH` |

**2. One engine, three owners.** `BambuKernelEngine` turns the kernel's native bambu memory ports into
SST memory requests. The engine is the same in every setup. What changes is the component that *owns* it,
meaning the component that starts the kernel and passes its arguments:

| Owner | SST library | Who starts the kernel | Configuration |
|---|---|---|---|
| `BambuKernelHost` | `sodakernel` | the component itself, standing in for bambu's testbench | `configs/kernel.py` |
| `BambuKernelRoCC` | `sodakernel` | a program on a Vanadis core, via RoCC instructions | `configs/system.py` |
| `BambuKernelRevCoProc` | `sodarev` | a program on a Rev core, via Rev's `Xcoproc` instructions | `configs/rev_system.py` |

The engine is shared, so a difference in cycles between the setups comes from the system around the kernel,
not from the kernel model. That system differs in more than the core: memory, links, clocks and read width
all differ between the configurations ([configs](../configs/README.md#what-each-configuration-simulates)), so a
cross-path comparison compares whole systems. With ideal memory the engine takes bambu's own cycle count less the
2 cycles of the reset/start handshake, on all 13 PolyBench kernels ([Results](Results.md#the-engine-against-bambus-testbench)).

## Choose a path

Start without a core. Then choose a core only if you need software in the loop.

These docs call the first column the **no-core path**: `configs/kernel.py`, whose `BambuKernelHost` component
plays the testbench's part. Script and log output call it the host (`BambuKernelHost: PASSED`). Its two-kernel
form, `configs/kernel_pair.py`, has no script of its own: run it by hand ([configs](../configs/README.md#kernel_pairpy))
to check that two kernels share one memory correctly before any software is involved.

| | No core | Vanadis core | Rev core |
|---|---|---|---|
| **Use it to** | check the RTL in a memory system and see what memory latency costs it | run a program with an MMU, TLB and OS (page faults, virtual memory), or several kernels on one core | run a program on a simple core with a short setup, or put the kernel's memory above 2 GiB |
| **Configuration** | `configs/kernel.py` | `configs/system.py` | `configs/rev_system.py` |
| **Script** | `polybench_host.sh` | `polybench_vanadis.sh`, `polybench_vanadis_multi.sh`, `polybench_vanadis_mixed.sh` | `polybench_rev.sh` |
| **Step by step** | — | [HOWTO-Vanadis](HOWTO-Vanadis.md) | [HOWTO-Rev](HOWTO-Rev.md) |
| **Kernels per system** | 1 or 2 (`kernel_pair.py`) | 1 to 4 per core, one per RoCC unit; several cores with `--per-core` | 1 (Rev takes one coprocessor per core) |
| **Program** | none: bambu's test image | freestanding C, no libc (`riscv64-elf-gcc`) | newlib C (Rev's toolchain), but no `printf`/`malloc` |
| **Kernel addresses** | physical | virtual, through the core's data TLB | the program's addresses, passed straight to memory |
| **Address space** | the memory you configure | 2 GiB | up to 128 GiB tested |
| **Needs beyond the [common setup](../README.md#needs)** | nothing | `riscv64-elf-gcc` | Rev built from the `coproc-ext` branch, and its newlib compiler |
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
and up, about 386 KiB for gemm. The program does not own that memory and cannot see it. The
system has to provide it anyway. (The options call it the "heap": `--heap-target` and `heap_target` move the
kernel's own memory, its `malloc` heap and constant tables; without a core they move all of bambu's image, the
argument data included.) That leads to:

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

## The bambu side

What the flow passes to bambu, where each setting is, how to change it, and what it does here. The settings reach
bambu through soda-benchmarks' `scripts/c_to_verilog_devpanda_tb.sh`; those marked as environment variables can be
set when you run `scripts/polybench_host.sh`, which passes them on. Build a kernel with other settings in a work
directory of its own (`scripts/polybench_host.sh <kernel> <work_dir>`; `polybench_rev.sh` and
`polybench_vanadis.sh` take the same second argument), since `build/<kernel>/` is reused as it is.

| Setting | In this flow | How to change it | Effect here |
|---|---|---|---|
| clock period | 5 ns (200 MHz) | `BAMBU_CLOCK_PERIOD=<ns>` | bambu's schedule, so the kernel's cycle count. The simulation's kernel clock is separate (1 GHz by default): pass `--kernel-clock` (`--clock` without a core) to match ([configs](../configs/README.md#what-each-configuration-simulates)) |
| target library | nangate45 | `BAMBU_DEVICE=<device>` | the delays bambu schedules with; nothing else here |
| memory allocation | `NO_BRAM`: every array in the system's memory | `BAMBU_MEMPOLICY=<policy>` | every array access is a memory request ([DESIGN](DESIGN.md#every-array-access-is-a-memory-request-and-the-kernel-waits-for-each-answer)). With on-chip memory the kernel's own memory, `kernel_memory.json` and the checks follow bambu's output; not tried |
| memory channels | 2 | edit `--channels-number` in soda-benchmarks' script | the engine reads the channel count from the kernel's ports (each up to 64 bits), so another count would load; not tried |
| interface | `--generate-interface=INFER`: bambu's native memory ports | — | required: the engine drives `Mout_*`/`M_*`, `start_port`, `done_port` and `P0..Pn`. An AXI (`m_axi`) kernel has none of them, and the run stops with "the kernel has no port ..." |
| architecture setup | `BAMBU-BALANCED-MP`; if bambu fails in mux binding, the script retries with `BAMBU-BALANCED` and prints a warning | `BAMBU_SETUP=<setup>` | the datapath, so the cycle count; check `bambu-log` for which one was used |
| base address | 0x40000000 | `BAMBU_BASE_ADDRESS=<address>` | where the kernel's own memory is; moving it at run time instead is usually better ([Overview](#the-kernels-own-memory)) |
| testbench | `--testbench-style=verilog`: `tb_init.mem`, `tb_expected.mem` | — | required (the bambu branch in the README): every no-core run and generic driver reads them |
| testbench queue | `QUEUE_SIZE` 4, in bambu's generated testbench | `--queue-size` (the engine models the testbench's memory side) | none for these kernels: they wait for each answer, so the queue never fills |
| dataset, data type | MINI, float32 | edit the `sb_cli init` line in `scripts/polybench_host.sh` | the kernel's sizes; int32 (soda-benchmarks 9c0e7c5 or later) gives a kernel without floating-point latency, to compare with a tool that has no floating point; float64 is supported by the test data, not tried |

**Kernels that enter the flow:** the engine sees only bambu's output (the Verilog and the testbench's memory
images), not the framework the kernel came from, so any kernel bambu builds with the native ports and
`--testbench-style=verilog` runs here. What differs is how much of the way there this repository automates:

- **PyTorch modules:** all of it. soda-benchmarks makes the model directory (`sb_cli`'s `bambu-tb` backend, stage
  `model`), with the check against PyTorch's result in its `model.json` ([ModelFormat](ModelFormat.md)); this
  repository adds the generic driver and the header for your own program
  ([Integrating](Integrating.md#your-own-kernel-not-a-polybench-one)).
- **The TensorFlow model EELS:** all of it, from its own Makefile. `make model` in soda-benchmarks'
  `models/tensorflow/EELS` (with TensorFlow's Python first on `PATH`) makes the model directory, with the check
  against what TensorFlow computes from the model's inputs in its `model.json`, and with the settings of
  [The bambu side](#the-bambu-side); `scripts/prepare_kernel.sh <that directory>` prepares it here (`build/eels`).
  It passes without a core, on a Vanadis core and on a Rev core (`polybench_vanadis.sh eels`,
  `polybench_rev.sh eels`), and called from a program of your own on both (`scripts/example_eels.sh`,
  [examples/rev_user](../examples/rev_user/README.md)). It is slow: about an hour on Vanadis.
- **The TFLite models with a float32 interface** (soda-benchmarks' `models/tflite`: `anomaly_detection`,
  `keyword_spotting`, `visual_wake_words`): the same way, `make model` in the model's directory. The check is against
  TFLite's interpreter running the same `.tflite` file. These models are quantized inside, so two things differ
  from EELS ([ModelFormat](ModelFormat.md#why-the-reference-is-required)): the inputs are drawn
  from the range the model's input quantization represents, because tf-opt's lowering wraps outside it where TFLite
  saturates; and a result passes within two quantization steps as well, because TOSA's integer softmax is not
  TFLite's. All three pass without a core, behind an L1 and on both cores ([Results](Results.md#the-tflite-models)).
  `image_classification` has an int8 interface, which the model format does not describe yet.
- **Any other bambu output directory:** soda-benchmarks' `models/` Makefiles make one
  (tf-opt in place of torch-mlir, the same soda-opt and bambu after it) with
  `make output/bambu-devpanda-tb/baseline/07_results.txt BAMBU_DEVICE=nangate45 BAMBU_MEMPOLICY=NO_BRAM`; their own
  defaults are an FPGA device and `ALL_BRAM`. It has no `model.json`, so `prepare_kernel.sh` refuses it. By hand,
  `scripts/build_kernel.sh <bambu_dir> <name> <work_dir>/element` builds the element (and its `kernel_memory.json`),
  a link `<work_dir>/model_dir` to the bambu directory makes the work directory the scripts for a core take, and
  `configs/kernel.py -- --device <name> --model <bambu_dir> --element-dir <work_dir>/element` runs it without a
  core. It is checked against bambu's `tb_expected.mem` only, not against the framework's own result.
- **C kernels** have no route in the scripts: soda-benchmarks' C route needs `m_axi` pragmas, so bambu gives the kernel
  AXI ports instead of the native ones. By hand, a C function compiled to LLVM IR with clang
  (`-fdiscard-value-names`, see [Integrating](Integrating.md#when-it-does-not-work)) and given to bambu does get the
  native ports; an int32 gemm made this way passes without a core. It is then like any other bambu output directory.

**Two builds of one kernel** in one system do not work: both build `libverilatorsst<kernel>Direct`, SST loads one
library for both, and the kernel that gets the other build's model never finishes (checked with gemm built at
0x40000000 and at 0x50000000 in `kernel_pair.py`: each passes alone, together the run stops at the cycle limit).

## Smaller choices

| Option | Default | Change it when |
|---|---|---|
| `--ideal-latency N` (no core only) | off | you want the memory-free reference: 0 is bambu's testbench timing. Kernel cycles grow linearly with N, so the slope shows how latency-bound the kernel is |
| runs back to back: `kernel.py --runs N` without a core; on a core, `RUNS=N` for the scripts (compiled into the program as `-DRUNS=N`) | 1 without a core, 3 in the core scripts | the first run has cold caches (and, on Vanadis, unmapped pages); compare later runs for steady state |
| `--read-size` | 1 on cores, 0 without a core | 0 reads the full 8-byte channel width, as bambu's testbench does; 1 reads only the bytes the kernel asks for, so it never reads past the end of the program's data |
| `--stats-file` | off | you want per-run cycles, reads, writes and stalls as a CSV instead of from the log |
| the kernel's clock: `--kernel-clock` (`system.py`, `rev_system.py`), `kernel_clock` (`bambu_rev.add_kernel`), `--clock` (`kernel.py`, `kernel_pair.py`) | 1 GHz | the kernel runs at a different clock from the core; `bk_cycles()` counts in the kernel's clock |

**Which program to run on the core?**

- The **generic driver** (`sw/driver.c`, `sw/rev/driver.c`) is generated from bambu's testbench for any
  kernel. Use it to check that a kernel works on a core. The `polybench_*` scripts use it.
- **Your own program** with the header from `package_kernel.sh`. Use it when the kernel is part of a larger
  computation. `examples/rev_user/` has worked examples for both cores.
- `sw/gemm.c` and `sw/rev/gemm.c` are hand-written gemm programs that `gemm_mini.sh` and the relocation test
  use; they are not a template. Start from `examples/rev_user/` instead.

## Limits and open work

The one list of what the system does not do, what has not been tried, and what is still open. The other
docs link here instead of keeping lists of their own.

### Not supported

- **AXI kernels, which includes C kernels from soda-benchmarks' C route.** The engine needs bambu's native memory
  ports ([The bambu side](#the-bambu-side)).
- **Per-channel or per-request detail.** The statistics are per run and summed over the channels; there is no
  waveform or request trace (a statistic of your own: [Integrating](Integrating.md#statistics)).
- **More than one kernel on a Rev core.** Rev takes one coprocessor per core, so two different kernels,
  or a second coprocessor next to a kernel, do not fit. Use a Vanadis core (up to four kernels) or the
  no-core path (two). The ways Rev could take several are an open question (below).
- **More than one Rev core.** Vanadis takes several ([configs](../configs/README.md#systempy)).
- **Threads of one program that each drive a kernel on their own core.** With `--per-core` each core runs a process of
  its own; threads share one address space, so their kernels would share one memory
  ([configs](../configs/README.md#systempy)).
- **Kernels whose live buffers exceed bambu's `malloc` pool** (`squeezenet` needs about 25 MB). They fail in the
  soda-benchmarks flow before anything in this repository is involved (its `docs/FlowSurvey.md`). Large models that
  fit do run, up to `visual_wake_words` ([Results](Results.md#the-tflite-models)).
- **Cores other than Rev and Vanadis.** A core with neither a RoCC nor a coprocessor interface would need a
  fourth owner, for example a memory-mapped device ([OwnSystem](OwnSystem.md#other-cores)).
- **The kernel's memory above 2 GiB on Vanadis**, whose address space ends there; it works on Rev
  ([Addressing](Addressing.md#relocating-on-vanadis)).
- **A Rev coprocessor that answers later than the instruction executes.** `Xcoproc` takes the answer at
  execute ([Extension](Extension.md#status)).

### Not tried

- **Kernels unlike the ones run so far:** constants other than trmm's and symm's
  tables and the models' weights, more than one result other than bicg and mvt, float64 (the test data supports it),
  datasets other than MINI. Kernels of your own work through the same flow (`vadd_relu`,
  [Integrating](Integrating.md#your-own-kernel-not-a-polybench-one)).
- **TFLite models with an integer interface** (`image_classification`): the model format has no 8-bit
  element type yet, so soda-benchmarks makes no model directory for them.
- **More than two kernels on the no-core path.**
- **Memory above 128 GiB.**
- **The flow at a base of 4 GiB or more:** bambu's own testbench fails there, so the kernel was not run
  through bambu's image at that base (a kernel built there runs on Rev).

### Not checked

These are known gaps in the checks ([Addressing](Addressing.md) has the detail):

- **Argument pointers before the run.** `bambu_check` sees only the kernel's own memory; a bad pointer is
  caught by the run-time check when the kernel reaches it.
- **`maxHeapSize` in a Rev system of your own.** A system that sets it must pass the same value to
  `bambu_check` (`rev_max_heap`), as `rev_system.py --max-heap` does.
- **A kernel rebuilt at another `--base-address` with constant tables, on Rev.** Its `globalsFile` holds
  absolute addresses and would have to be regenerated from that build; relocation avoids this.
- **An 8-byte read crossing the end of a mapped page** has not been seen to fail or succeed
  (`tests/pageend_test.sh`); `readSize=1`, the default on cores, never reads past what the kernel uses.
- **Why Rev's `mmap` addresses repeat after 16 calls** (`tests/rev_limits.sh`).

### Open design questions

- **Where each setup's extra latency goes.** The difference between setups is memory-system latency
  ([Results](Results.md#the-engine-against-bambus-testbench)), but it has not been measured hop by hop.
- **Several coprocessors on one Rev core:** the options are in
  [Extension](Extension.md#for-the-rev-discussion-on-several-coprocessors).
- **Several cores sharing the same kernels or data:** with `--per-core` the cores share only the path to memory, and
  with `--cores` alone the kernels are on core 0.
- **The boundaries between the repositories:** what crosses past the bambu output directory, and where each piece
  should live ([Maintaining](Maintaining.md#where-the-boundaries-leak)).
- **An AXI interface**, if a kernel needs one ([DESIGN](DESIGN.md#the-kernel-connects-through-bambus-native-memory-ports)).

What has been measured is in [Results](Results.md); why the system is built this way is in [DESIGN](DESIGN.md).
