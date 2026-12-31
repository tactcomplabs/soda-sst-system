# HOWTO: a kernel on a Vanadis core

The kernel is a RoCC accelerator of a Vanadis RISC-V core. Its requests are virtual addresses that
go through the core's data TLB and caches, so a pointer in your program is a pointer to the kernel.
Up to four kernels, one per RoCC unit (custom-0 to custom-3).

![a Vanadis core with a kernel](img/topology/vanadis.svg)

Choose this path to run a program with an MMU and OS, or to put several kernels on one core. For a
simpler core with one kernel, see [a Rev core](HOWTO-Rev.md). [Overview](Overview.md#choose-a-path)
compares the paths.

## Needs

* The common setup in the README's [Needs](../README.md#needs): SST 16.0, the repositories next to this one, and `source scripts/env.sh` (which the scripts do themselves).
* `riscv64-elf-gcc` (`brew install riscv64-elf-gcc`): a freestanding compiler, no libc. It is not the newlib
  `riscv64-unknown-elf-gcc` the Rev side uses.
* The kernel built (step 1). Everything else here is in this repository.

## 1. Build the kernel

```bash
scripts/polybench_host.sh gemm        # any kernel name (README, "Needs"); about 2 minutes; also builds build/elements
```

PyTorch, soda-opt and bambu make the Verilog; Verilator makes the model (`build/gemm/element`); the
kernel runs in SST with no core as a check. (`scripts/gemm_mini.sh` does this for gemm and then runs it
on every kind of core.)

## 2. Run it with the generic program

```bash
scripts/polybench_vanadis.sh gemm
```

This builds `sw/driver.c` with bambu's testbench data for the kernel, links it with the kernel's
memory reserved, runs `configs/system.py` and checks the result against bambu's. You should see the
kernel's cycles per run (in the kernel's clock: 1 GHz here, not the 200 MHz bambu scheduled it for;
[configs](../configs/README.md#what-each-configuration-simulates) says why and how to change it), how many of the bytes bambu's run left are wrong, and
`PASSED`:

```text
kernel cycles per run: 455286 426046 426041
0 of 28224 bytes wrong
PASSED
```

The first run is the slowest: the OS maps a page on its first touch. `RUNS=1` changes the count.

## 3. Call the kernel from your own program

```bash
scripts/package_kernel.sh gemm        # build/gemm/package/vanadis/: the header, bambu_kernel.h, USE.txt
```

```c
#include "gemm_kernel.h"                    /* generated; brings in bambu_kernel.h */
static float A[600], B[750], C[500], out[500], alpha = 1.5f, beta = 0.5f;
...
gemm_run(&alpha, &beta, C, A, B, out);      /* start and wait */
/* or: gemm_start(...); work on the core; bk_wait(); */
```

Arguments are in the order of the PyTorch `forward()`, results last; every one is a pointer to
contiguous, aligned memory your program owns. Do not write the inputs or touch the results between
`*_start` and `bk_wait`. The rules and the details are in [Integrating](Integrating.md).

Compile and run (the paths are filled in in `build/gemm/package/vanadis/USE.txt`):

```bash
riscv64-elf-gcc -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding \
  -Ibuild/gemm/package/vanadis -Isw -T sw/link.ld -Wl,--no-warn-rwx-segments \
  -Wl,--defsym=KHEAP_SIZE=$(scripts/kheap_size.py build/gemm/element) -o prog.exe sw/crt0.S prog.c
SST_LIB_PATH=build/elements sst configs/system.py -- --exe prog.exe --device gemm --element-dir build/gemm/element
cat stdout-*                                  # the program's output, PASSED included
```

**The program's output is not on the terminal.** Vanadis's OS writes what the program prints to files in the
directory you run `sst` from: `stdout-<pid>` and `stderr-<pid>` (`stdout-100` for the first process). The
terminal shows only the simulator's own messages. Delete old ones before a run, or you will read the last
run's output; the scripts do `rm -f stdout-* stderr-*` first.

`examples/rev_user/gemm_chain.c` is a complete program to copy: it builds with the line above for
Vanadis and, from the same source, for Rev (`scripts/example_user.sh` does both). `make -C sw`
builds only `gemm` and `gemm2`; use the line above for your own program.

## 4. Move the kernel's memory

The kernel allocates its own memory at 0x40000000 (about 386 KiB). To put it elsewhere without
rebuilding the kernel, link the program with it there and tell the core:

```bash
HEAP_TARGET=0x50000000 scripts/polybench_vanadis.sh gemm
# by hand: -Wl,--defsym=KHEAP=0x50000000 at link, and --heap-target 0x50000000 for sst
```

## 5. More than one kernel

```bash
scripts/polybench_vanadis_multi.sh gemm symm mvt syrk       # two to four, build each first (step 1)
```

Each goes on the next unit, with its memory at 0x40000000, 0x50000000, 0x51000000, 0x52000000.
`scripts/polybench_vanadis_multi.sh` runs the generic driver (`sw/drivern.c`) on up to four kernels. It
shows what the system needs: link the program with each kernel after the first at its own address,
`-Wl,--defsym=KHEAPn=<target> -Wl,--defsym=KHEAPn_SIZE=<size>` for n = 1 to 3 (`scripts/kheap_size.py`
gives the size), and pass `--kernel DEVICE:MODEL_DIR:TARGET` to `configs/system.py` for each.

From your own program: `bambu_kernel.h` is a header for one RoCC unit (`BK_UNIT`, 0 to 3), so put each kernel's
calls in a source file of its own and compile it with its unit (`-DBK_UNIT=1`). `examples/rev_user/two_kernels.c`
does that for gemm on unit 0 and bicg on unit 1, both running at once (`kernel_unit_gemm.c` and
`kernel_unit_bicg.c` hold the calls; `scripts/example_user.sh` builds and runs it). Link with
`KHEAP1_SIZE` and `KHEAP1=0x50000000` for the second kernel, and run with
`--kernel bicg:<model>:0x50000000`. (`sw/drivern.c` does not use the header; it picks the unit's
instruction itself.)

A kernel can also come from Calyx or CIRCT, alone or beside bambu's: [HLSGenerators](HLSGenerators.md#on-a-vanadis-core).

![four kernels on one core](img/topology/vanadis_4kernels.svg)

## 6. A kernel on every core

```bash
CORES=4 scripts/polybench_vanadis.sh gemm      # four cores, each running the program on its own copy of the kernel
```

Use it to see what several streams of the same work cost each other: the cores share the L2s' path to memory,
the router and the directory. Each core runs its own copy of the program as its own process, with its own copy
of the kernel at the same virtual address; nothing changes in the program. The output is each kernel run's finished line (its core,
and from when to when in simulated time), each process's output, then each core's kernel cycles and L2 misses
(`cpu0`, `cpu1`, ...), and `PASSED` only when every copy passed. `THREADS=4`
runs SST on four threads: the same numbers, sooner. Which core runs which
process is up to Vanadis's OS, so compare cores by the `cpu` lines, not by process. How it is built:
[configs, "Kernels on every core"](../configs/README.md#systempy).

![two cores, a kernel on each](img/topology/vanadis_2cores.svg)

With two cores: each core has its own TLBs, L1s, L2 and kernel (on its `rocc` unit), and the router, the directory,
memory and the OS are shared. Core 0's bus to the OS is `processorBus`, the others' `cpu<c>.processorBus`.

For a different kernel on each core, one stream each:

```bash
scripts/polybench_vanadis_mixed.sh gemm atax     # two to four kernels, build each first (step 1)
```

Every core gets all the kernels, one per RoCC unit, and each stream's program drives only its own: the OS picks
the core, so the kernel has to be on whichever it picks. The kernels' finished lines say which core ran which
(`cpu1:rocc[0]` is the first kernel, on core 1), and it passes only when every stream passes, each on a core of
its own. How it is built: [configs, "A different kernel on each core"](../configs/README.md#systempy).

## 7. Your own SST system

`configs/system.py` is the system the scripts use. For one of your own, copy it, keep the kernels' parts (the checks,
the RoCC units and their links to the processor bus) and change the rest; [OwnSystem](OwnSystem.md) lists what to keep
and what the system must provide.

## When it does not work

Look the message up in the one table for both cores:
[Integrating, "When it does not work"](Integrating.md#when-it-does-not-work). The rows marked Vanadis are
the ones specific to this path.
