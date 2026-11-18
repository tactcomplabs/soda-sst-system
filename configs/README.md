# configs/: the SST systems

Each `*.py` here is an SST configuration: `sst configs/<name>.py -- <arguments>`. Most of the time
you do not run them by hand: the scripts in [`scripts/`](../scripts/README.md) build the kernel and
call the right one. This page says what each builds, what it is for and how to call it. The
pictures are what SST builds (`scripts/gen_topology.sh` makes them from the configurations; they
show components and links, and the parameters are in the Python and the options below).

Every configuration that takes a kernel needs it built first (`scripts/polybench_host.sh <kernel>`
or `scripts/gemm_mini.sh`), which makes `--model-dir` (the verilator-sst model and
`kernel_memory.json`) and `--run-dir` (bambu's testbench output). Put the model's library on
`SST_LIB_PATH` (the scripts do), and `source scripts/env.sh` for `sst`.

## Which one

| I want to… | Use | Core | Kernel is |
|---|---|---|---|
| check the SST install and have a reference for memory latency | [`baseline.py`](#baselinepy) | none (a traffic generator) | none |
| check a kernel's RTL on a memory system, no core | [`kernel.py`](#kernelpy) | none | a stand-alone component |
| run two kernels at once on one memory | [`kernel_pair.py`](#kernel_pairpy) | none | two stand-alone components |
| run a program on a RISC-V core that calls the kernel | [`system.py`](#systempy) | Vanadis | a RoCC accelerator (1 to 4) |
| the same on Rev | [`rev_system.py`](#rev_systempy) | Rev | the core's coprocessor (1) |
| see what a Rev program does by itself (heap and stack limits) | [`rev_plain.py`](#rev_plainpy) | Rev | none |
| study the first coprocessor spike | [`rev_spike.py`](#rev_spikepy) | Rev | a spike coprocessor |

For your own system, do not edit these: see [OwnSystem](../docs/OwnSystem.md) (Rev: import the helpers below; Vanadis: copy `system.py`).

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
sst configs/kernel.py -- --device gemm --run-dir <bambu tb dir> --model-dir build/gemm/model \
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
sst configs/kernel_pair.py -- --device atax --run-dir <atax run> --model-dir <atax model> \
    --device1 gesummv --run-dir1 <gesummv run> --model-dir1 <gesummv model>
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
sst configs/system.py -- --exe sw/gemm --device gemm --model-dir build/gemm/model
sst configs/system.py -- --exe <prog> --device gemm --model-dir <m> \
    --kernel symm:<symm model>:0x50000000 --kernel mvt:<mvt model>:0x51000000     # more units
```

The program must be linked with each kernel's memory (`make -C sw KHEAP=...`; see
[sw/README](../sw/README.md)); `bambu_check` stops the run if it is not. Other options:
`--heap-target`, `--read-size`, `--cpu-clock`, `--kernel-clock`, `--stats-file`.

## rev_system.py

Step by step: [HOWTO-Rev](../docs/HOWTO-Rev.md).

![rev_system.py](../docs/img/topology/rev.svg)

A Rev core with the kernel as its coprocessor (Rev's `RevMemCoProc`, `Xcoproc` instructions). The
kernel's memory port and the core's meet at one bus and one L1.

```bash
sst configs/rev_system.py -- --exe sw/rev/gemm.exe --device gemm --model-dir build/gemm/model
```

Options include `--max-heap` (Rev's `maxHeapSize`, an address), `--heap-target`, `--read-size`,
`--valid-range`, `--mem-size`, `--globals` (a kernel's constants) and `--machine`.

## rev_plain.py

![rev_plain.py](../docs/img/topology/rev_plain.svg)

A Rev core on Rev's own memory, nothing else: `sst configs/rev_plain.py -- --exe <exe> [--memsize N]
[--max-heap N]`. Used by `scripts/rev_limits.sh`.

## rev_spike.py

![rev_spike.py](../docs/img/topology/rev_spike.svg)

A Rev core and `RevSpikeCoProc`, each with a port into one L1 and memory. Superseded by
`rev_system.py`; see [RevSpike](../docs/RevSpike.md). `REV_EXE=sw/rev/spike.exe sst configs/rev_spike.py`.

## Helpers for your own configuration

| File | Use |
|---|---|
| `bambu_rev.py` | `add_kernel(cpu, device, model_dir=...)` makes the kernel a coprocessor of a Rev core you built and returns its memory interface to connect to your memory ([Integrating](../docs/Integrating.md)) |
| `bambu_check.py` | `check(model_dir, ...)`: before the run, checks the kernel's memory lies where the system serves memory, and that the program maps it |
| `bambu_stats.py` | `output("stats.csv")` / `enable(component)`: the kernel's per-run statistics (cycles, reads, writes, stalls) to CSV |

Regenerate the pictures after changing a configuration: `scripts/gen_topology.sh`.
