# configs/: the SST systems

Each `*.py` here is an SST configuration: `sst configs/<name>.py -- <arguments>`. Most of the time
you do not run them by hand: the scripts in [`scripts/`](../scripts/README.md) build the kernel and
call the right one. This page says what each builds, what it is for and how to call it. The
pictures are what SST builds (`scripts/gen_topology.sh` makes them from the configurations; they
show components and links, and the parameters are in the Python and the options below).

Every configuration that takes a kernel needs it prepared first (`scripts/prepare_kernel.sh <model_dir>`, which
`scripts/polybench_host.sh <kernel>` and `scripts/gemm_mini.sh` run). That makes `--element-dir` (`build/<kernel>/element`:
the verilator-sst model and `kernel_memory.json`) and links `--model` (`build/<kernel>/model_dir`: the model directory,
bambu's testbench output and `model.json`). By hand, `source scripts/env.sh` for `sst`
and put this repository's elements on the path: `SST_LIB_PATH=build/elements sst configs/...` (the scripts do
this). The configurations add each kernel's model library themselves.

## Which one

Why you would choose one core over another is in [Overview](../docs/Overview.md#choose-a-path).

| I want to… | Use | Core | Kernel is |
|---|---|---|---|
| check the SST install and have a reference for memory latency | [`baseline.py`](#baselinepy) | none (a traffic generator) | none |
| check a kernel's RTL on a memory system, no core | [`kernel.py`](#kernelpy) | none | `BambuKernelHost`, a component of its own |
| run a kernel from Calyx or CIRCT instead of bambu, no core | `array_kernel.py` (HLSGenerators: [Calyx](../docs/HLSGenerators.md#running-a-calyx-kernel), [CIRCT](../docs/HLSGenerators.md#running-a-kernel-from-circt)) | none | `CalyxKernelHost` or `CirctKernelHost`, a component of its own |
| run two kernels at once on one memory | [`kernel_pair.py`](#kernel_pairpy) | none | two stand-alone components |
| run a program on a RISC-V core that calls the kernel | [`system.py`](#systempy) | Vanadis (one or several cores) | a RoCC accelerator (1 to 4 per core) |
| the same on Rev | [`rev_system.py`](#rev_systempy) | Rev | the core's coprocessor (1) |
| see what a Rev program does by itself (heap and stack limits) | [`rev_plain.py`](#rev_plainpy) | Rev | none |

For your own system, do not edit these: see [OwnSystem](../docs/OwnSystem.md) (Rev: import the helpers below; Vanadis: copy `system.py`).

## What each configuration simulates

The three kernel configurations answer different questions, so their memory systems differ, not only their
cores. Read the cycle counts of [Results](../docs/Results.md) with this table:
a difference between two columns is the whole system's difference, not the core's alone.

| | `kernel.py` (no core) | `system.py` (Vanadis) | `rev_system.py` (Rev) |
|---|---|---|---|
| Core | none | Vanadis, out of order: 4-wide decode, issue and retire, 64-entry reorder buffer, 2.3 GHz (`--cpu-clock`) | Rev, 2.0 GHz (`--cpu-clock`); instructions are timed by Rev's per-instruction costs, not a pipeline model |
| Where the kernel's port joins | its own L1 (or the memory, `--no-cache`) | the processor bus, in front of the data TLB | a bus in front of the core's L1 |
| L1 | 16 KiB, 4-way, 2 cycles, at the kernel's clock | L1D and L1I 32 KB, 8-way, 2 cycles; 64-entry TLBs | 16 KiB, 4-way, 4 cycles, at the core's clock |
| L2 and beyond | none | 1 MB L2, 16-way, 14 cycles; a router (1 GB/s links) and a directory | none |
| Links | 1 ns to the L1, 10 ns from the L1 to memory | 1 ns between components, 5 ns from the core to the OS | 1 ns to and from the bus, 10 ns from the L1 to memory |
| Memory | `simpleMem`, 50 ns (`--mem-latency`), its controller at 1 GHz; or the ideal memory (`--ideal-latency`) | `simpleMem`, 1 ns, 4 GiB, its controller at the core's clock | `simpleMem`, 50 ns (`--mem-latency`), its controller at the core's clock |
| Kernel clock | 1 GHz (`--clock`; the L1 runs at this clock too) | 1 GHz (`--kernel-clock`) | 1 GHz (`--kernel-clock`) |
| Read width (`readSize`) | 0: the channel's 8 bytes, as bambu's testbench (`--read-size`) | 1: the size the kernel asks for | 1 |
| The core's traffic while the kernel runs | none | `bk_wait` polls a status record with loads, through the same bus, TLB and L1 as the kernel | `bk_wait` polls with an instruction, no memory traffic |

On Vanadis the cost is in the path, not the memory: every kernel miss crosses the TLB, two cache levels,
the router (1 GB/s links: a 64-byte line needs about 64 ns of link time) and the directory, and the first
run also pays for the OS mapping each page. The kernel cycles of the paths therefore compare whole systems,
not cores. The
parameters not in the table are in each file. To compare cores on equal terms, give them the same memory
system in a configuration of your own ([OwnSystem](../docs/OwnSystem.md)).

**The kernel's clock.** The flow synthesises each kernel with a 5 ns clock period (200 MHz) for the
nangate45 library (to change it: [Overview, "The bambu side"](../docs/Overview.md#the-bambu-side)), and bambu's
schedule, so its cycle count, is for that period. The configurations simulate the kernel at 1 GHz by
default. The kernel's cycle count does not depend on its clock, but how many of its cycles a memory latency
in nanoseconds costs does: at 200 MHz a 50 ns access is 10 kernel cycles, at 1 GHz it is 50. To model the
synthesised design's timing, run with `--kernel-clock 200MHz` (on the core paths, where the caches keep the
core's clock). The 1 GHz default, kept so the published numbers stay comparable, makes memory look relatively more expensive than the synthesised design would see. Without a core `--clock` also
sets the L1's clock, so a change there changes the cache's speed as well as the kernel's
([Results](../docs/Results.md) has gemm both ways).

## baseline.py

![baseline](../docs/img/topology/baseline.svg)

A Miranda stream generator in place of a core, one L1 and a memory controller. No kernel, no
arguments: `sst configs/baseline.py`.

## kernel.py

![kernel.py](../docs/img/topology/host.svg)

`BambuKernelHost`: the kernel with a testbench's roles (loads bambu's memory image, starts the
kernel, waits, compares the result with bambu's expected image). `scripts/polybench_host.sh` runs
it on an ideal memory and behind an L1.

```bash
sst configs/kernel.py -- --device gemm --model build/gemm/model_dir --element-dir build/gemm/element \
    [--no-cache] [--mem-latency 50ns] [--ideal-latency 0] [--runs 3] [--heap-target 0x50000000]
```

`--ideal-latency 0` is the timing of bambu's own testbench; `--runs` runs the kernel back to back
(the first with cold caches); `--heap-target` moves the kernel's memory at run time
([Addressing](../docs/Addressing.md)).

## kernel_pair.py

![kernel_pair.py](../docs/img/topology/host_pair.svg)

Two kernels, the same one twice or two different ones, on one bus, one L1 and one memory. Each is
moved to its own address (`--target0`, `--target1`) and checks its own result. Two instances of one
kernel need verilator-sst with the per-instance VPI fix (see the top-level README).

```bash
sst configs/kernel_pair.py -- --device atax --model <atax>/model_dir --element-dir <atax>/element \
    --device1 gesummv --model1 <gesummv>/model_dir --element-dir1 <gesummv>/element
```

## system.py

Step by step: [HOWTO-Vanadis](../docs/HOWTO-Vanadis.md).

![system.py, one kernel](../docs/img/topology/vanadis.svg)

One Vanadis RISC-V core with MMU, TLBs, L1I/L1D, L2 and memory, running a program, and the kernel
as a RoCC accelerator. The kernel's requests are virtual addresses through the core's data TLB and
caches, so the program's pointers are the kernel's. Up to four kernels, one per RoCC unit
(custom-0 to custom-3):

![system.py, four kernels](../docs/img/topology/vanadis_4kernels.svg)

```bash
sst configs/system.py -- --exe sw/gemm --device gemm --element-dir build/gemm/element
sst configs/system.py -- --exe <prog> --device gemm --element-dir <gemm>/element \
    --kernel symm:<symm>/element:0x50000000 --kernel mvt:<mvt>/element:0x51000000     # more units
```

The program must be linked with each kernel's memory: `-Wl,--defsym=KHEAP=<address>` (and `KHEAP1` to `KHEAP3`
for further kernels) with `sw/link.ld`, as in [HOWTO-Vanadis](../docs/HOWTO-Vanadis.md#3-call-the-kernel-from-your-own-program);
`bambu_check` stops the run if it is not, and prints the flags. A kernel from Calyx or CIRCT has no memory to link, and is
recognised by its element directory ([HLSGenerators](../docs/HLSGenerators.md#on-a-vanadis-core)). Other options:
`--kernel DEVICE:MODEL_DIR[:TARGET]` (a further kernel, on the next RoCC unit), `--heap-target`, `--read-size`,
`--queue-size`, `--cpu-clock`, `--kernel-clock`, `--max-cycles`, `--stats-file`, `--stop-at`, `--verbose`, `--cores`, `--per-core`
and `--l2-ways` (both below).

**Several cores (`--cores N`).** Use it to run a multithreaded program, where the threads share the memory system
with the kernels. Each further core is a copy of core 0: its own TLBs, L1I, L1D and private L2, on the same router
to the directory and memory, so the L2s are kept coherent by the directory (MESI). The kernels stay on core 0's RoCC
units, unless `--per-core` (below) gives every core its own. Vanadis's OS runs one thread per core and sets `OMP_NUM_THREADS` to N; a program that starts more threads
than there are cores stops with `clone, out of hardware threads`. With one core (the default) the system is the
one described above, and an idle core adds nothing to a single-threaded program's run.

Threads need a libc that has them: build such programs with a static `riscv64-linux-musl` toolchain, as
sst-elements' Vanadis tests do; the freestanding programs of `sw/` are single-threaded. `tests/multicore_openmp.sh`
runs sst-elements' prebuilt multicore OpenMP test on 2, 3 and 4 cores and checks it against upstream's output.

```bash
sst configs/system.py -- --exe <static musl program> --cores 4
```

**Kernels on every core (`--per-core`).** Use it to run several streams of the same work at once, each core
driving its own kernels, so they compete for the L2s' path to memory, the router and the directory. Every core runs
its own copy of `--exe` as its own process, with its own copy of the kernels (`--device`, `--kernel`) on its RoCC
units. The program needs nothing new: any program that runs on one core runs as it is, including the freestanding
ones of `sw/`. Each process has its own page table, so each copy of a kernel keeps its own memory at the same
virtual address (0x40000000, or its `--heap-target`) in pages of its own, and no relocation is needed between
cores. The processes have pids 100 to 100 + N - 1, and each one's output is in `stdout-<pid>`. Which core a
process gets is up to Vanadis's OS and does not follow the pids (with two cores, pid 100 ran on core 1), so for
numbers per core use the statistics (`--stats-file`), where core c's kernels are under `cpu<c>`. The processes share only what Vanadis's OS shares between copies of one
program, the pages of its code segment, so the program's writable data must be in a segment of its own, as
`sw/link.ld` puts it ([sw/README](../sw/README.md)).

```bash
sst configs/system.py -- --exe sw/gemm --device gemm --element-dir build/gemm/element --cores 4 --per-core
```

![system.py with two cores and a kernel on each](../docs/img/topology/vanadis_2cores.svg)

With two cores: each core has its own TLBs, L1s, L2 and kernel (on its `rocc` unit), and the router, the directory,
memory and the OS are shared. Core 0's bus to the OS is `processorBus`, the others' `cpu<c>.processorBus`.

`CORES=4 scripts/polybench_vanadis.sh <kernel>` does this for any prepared kernel with the generic program, and passes
only when every copy does; `scripts/core_cycles.py stats.csv` gives each core's kernel cycles.

**Read the cores' numbers side by side, not one core's.** The copies run the same program on the same data, but
not in the same physical pages: the OS gives out pages in the order the processes touch them. Each L2 is indexed by
physical address, and at 1 MB and 16 ways a page can land in only one sixteenth of its sets, so a process whose pages
crowd into a few of them misses in its own L2 where the others hit, and its kernel waits on memory for longer. With
`anomaly_detection` on four cores this made one core's kernel far slower than the other three, which matched the
one-core run; with a 256-way L2 (`--l2-ways 256`: 64 sets, one page's worth, so no page can crowd any set) all four matched it. Which
core is hit depends on the order of page faults, so report every core, and suspect page placement before contention
when one core stands apart.

**A different kernel on each core (`--exe` once per core).** Use it to run streams of different work at once,
such as one model's kernel on one core and another's on the next. Give every core all the kernels (`--device` and
`--kernel`, one per RoCC unit) and each process its own program, `--exe` once per core: process p runs the p-th.
Every core needs every kernel because Vanadis's OS, not the program, picks which core runs which process, so a
stream's kernel must be wherever it lands; each program then drives only its own unit, and the other kernels on
that core stay idle. Each program must map every kernel's memory, as one program for all of them would
(`bambu_check` checks each), and the stack goes above the highest any of them needs. A core has four RoCC units,
so this is two to four different kernels.

```bash
sst configs/system.py -- --exe gemm.exe --exe atax.exe --device gemm --element-dir build/gemm/element \
    --kernel atax:build/atax/element:0x50000000 --cores 2 --per-core
```

`scripts/polybench_vanadis_mixed.sh <k1> <k2> [<k3> [<k4>]]` builds those programs (`sw/driver.c` with `UNIT`, a
program per stream) and runs them, and passes only when every stream passes and each kernel ran on a core of its
own. The statistics name a core's units alike, so which kernel ran on which core is in the kernels' finished
lines (`cpu1:rocc[0]` is unit 0 on core 1), which the script shows.

Several copies of one kernel need a verilator-sst with the per-instance VPI fix ([Needs](../README.md#needs)). A
multithreaded program whose threads each drive the kernels of their own core is not covered: the threads share one
address space, so the copies of a kernel would share one memory unless each is moved with its own target.

## rev_system.py

Step by step: [HOWTO-Rev](../docs/HOWTO-Rev.md).

![rev_system.py](../docs/img/topology/rev.svg)

A Rev core with the kernel as its coprocessor (Rev's `RevMemCoProc`, `Xcoproc` instructions). The
kernel's memory port and the core's meet at one bus and one L1.

```bash
sst configs/rev_system.py -- --exe sw/rev/gemm.exe --device gemm --element-dir build/gemm/element
```

Options: `--cpu-clock`, `--kernel-clock`, `--mem-latency`, `--read-size`, `--queue-size`, `--max-cycles`, `--stats-file`,
`--machine`; the kernel's memory: `--heap-target`, `--valid-range`, `--globals` (a kernel's constants); the
memory system's extent: `--mem-size` (Rev's `memSize`), `--max-heap` (Rev's `maxHeapSize`, an address),
`--mem-end` (the controller's last address) and `--backend-size`. A kernel memory above 2 GiB needs the last two
raised as well as `--heap-target` ([Addressing](../docs/Addressing.md#kernel-memory-above-2-gib)). A kernel from Calyx or
CIRCT is recognised by its element directory; the options for the kernel's own memory do not apply to it.

## rev_plain.py

![rev_plain.py](../docs/img/topology/rev_plain.svg)

A Rev core on Rev's own memory, nothing else: `sst configs/rev_plain.py -- --exe <exe> [--memsize N]
[--max-heap N]`. Used by `tests/rev_limits.sh`.

## Another memory system without a core

To see how memory-system choices affect a kernel without a core, copy `kernel.py` into a configuration of
your own and change its L1 and memory, rather than editing it: `kernel.py`'s cache size, associativity, latencies
and links are fixed in the file (the table above), and the scripts and [Results](../docs/Results.md) rely on them.
Only `--mem-latency`, `--ideal-latency`, `--no-cache`, `--clock`, `--read-size` and `--queue-size` are options. Keep what
concerns the kernel: the `BambuKernelHost` component and its model, `bambu_check.check`, and the `validStart`/
`validEnd` range; the rest is yours. With a core, the same goes for `rev_system.py` and `system.py`
([OwnSystem](../docs/OwnSystem.md)). `scripts/results.sh` shows how to run a set of settings and collect the
cycles.

## Helpers for your own configuration

| File | Use |
|---|---|
| `bambu_model.py` | `add_model(owner, device, element_dir, clock)` makes the kernel's model in an owner's `model` slot with the owner and model at one clock (they must match), and puts its library on `SST_LIB_PATH`; every configuration uses it; `array_kernel(element_dir)` says what tool a kernel is from and its arguments, if it is Calyx's or CIRCT's |
| `bambu_rev.py` | `add_kernel(cpu, device, element_dir=...)` makes the kernel a coprocessor of a Rev core you built and returns its memory interface to connect to your memory ([Integrating](../docs/Integrating.md)); `add_array_kernel` does the same for a kernel from Calyx or CIRCT |
| `bambu_check.py` | `check(element_dir, ...)`: before the run, checks the kernel's memory lies where the system serves memory, and that the program maps it |
| `bambu_stats.py` | `output("stats.csv")` / `enable(component)`: the kernel's per-run statistics to CSV ([Integrating](../docs/Integrating.md#statistics) lists them), and `enable_component` for any other component's |

Regenerate the pictures after changing a configuration: `scripts/gen_topology.sh`.
