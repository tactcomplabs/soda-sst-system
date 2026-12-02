# HOWTO: a kernel on a Rev core

The kernel is a coprocessor of a Rev RISC-V core, on Rev's `RevMemCoProc` and the `Xcoproc`
instructions. The core and the kernel each have a memory port, and the two meet at one bus and one
L1, so what the core has just written is what the kernel reads.

![a Rev core with a kernel](img/topology/rev.svg)

Choose this path for the simplest setup with a program driving one kernel, or to put the kernel's
memory above 2 GiB. For virtual memory or several kernels on one core, see
[a Vanadis core](HOWTO-Vanadis.md). [Overview](Overview.md#choose-a-path) compares the paths.

## Needs

* The common setup in the README's [Needs](../README.md#needs): SST 16.0, the repositories next to this one, and `source scripts/env.sh` (which the scripts do themselves).
* Rev from the [`coproc-ext`](https://github.com/tactcomplabs/rev/tree/coproc-ext) branch, built and
  installed (the `Xcoproc` extension, and Rev forwarding init, setup, finish and complete to a
  coprocessor), and its newlib RISC-V toolchain. `scripts/env.sh` looks for them at
  `REV_SRC=~/git/rev` and `RVCC=~/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc`;
  `export` both before sourcing it if yours are elsewhere. The compile line in step 3 uses them, so run it
  in a shell where you have run `source scripts/env.sh`.
* The `sodarev` element library (`build/elements`): step 1 builds it.

## 1. Build the kernel

```bash
scripts/polybench_host.sh gemm        # any kernel name (README, "Needs"); about 2 minutes; also builds build/elements
```

PyTorch, soda-opt and bambu make the Verilog; Verilator makes the model (`build/gemm/element`); the
kernel runs in SST with no core as a check.

## 2. Run it with the generic program

```bash
scripts/polybench_rev.sh gemm
```

This builds `sw/rev/driver.c` with bambu's testbench data for the kernel, runs `configs/rev_system.py`
and checks the result against bambu's. You should see the kernel's cycles per run (in the kernel's clock: 1 GHz here, not the 200 MHz bambu scheduled it for;
[configs](../configs/README.md#what-each-configuration-simulates) says why and how to change it), how many of the bytes bambu's run left are wrong, and
`PASSED`:

```text
kernel cycles per run: 352404 353805 352720
0 of 28224 bytes wrong
PASSED
```

## 3. Call the kernel from your own program

```bash
scripts/package_kernel.sh gemm        # build/gemm/package/: <kernel>_kernel.h, bambu_kernel.h, USE.txt
```

```c
#include "gemm_kernel.h"                    /* generated; brings in bambu_kernel.h */
static float A[600], B[750], C[500], out[500], alpha = 1.5f, beta = 0.5f;
...
gemm_run(&alpha, &beta, C, A, B, out);      /* start and wait */
/* or: gemm_start(...); work on the core; bk_wait(); */
```

Arguments are in the order of the PyTorch `forward()`, results last. Do not write the inputs or touch
the results between `*_start` and `bk_wait`. Use Rev's own syscall wrappers for output
(`rev_write`): newlib's `printf` and `malloc` need `brk(0)`, which Rev treats as out of memory. The
rules and the details are in [Integrating](Integrating.md).

`examples/rev_user/gemm_chain.c` is a complete program to copy (two calls, output through
`rev_write`, a check against the core's own result). Compile and run (the paths are filled in in
`build/gemm/package/USE.txt`):

```bash
$RVCC -march=rv64gc -static -O1 -Ibuild/gemm/package -Isw/rev -I$REV_SRC/common/syscalls -o prog.exe prog.c
SST_LIB_PATH=build/elements sst configs/rev_system.py -- --exe prog.exe --device gemm --element-dir build/gemm/element
```

The core's default machine is `RV64GC_Xcoproc`; a program that reads the cycle counter (`rdcycle`)
needs `--machine RV64GC_Zicntr_Xcoproc`. `examples/rev_user/` has more programs
(`scripts/example_user.sh` builds and runs them all).

## 4. Your own SST system

`configs/rev_system.py` is the system the scripts use. For a system of your own, add the kernel to the core you
built with one call and connect its memory interface to the cache the core uses:

```python
import sys; sys.path.insert(0, "<soda-sst-system>/configs")   # where bambu_rev.py is
import bambu_rev
kernel_if = bambu_rev.add_kernel(cpu, "gemm", element_dir="build/gemm/element")
sst.Link("kernel_bus").connect((kernel_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))   # the core's bus and L1
```

[`examples/rev_user/system.py`](../examples/rev_user/system.py) is a complete system built this way: copy it. What
the system must provide, and the checks that catch what it does not, are in [OwnSystem](OwnSystem.md).

## 5. Move the kernel's memory

The kernel's own memory is at 0x40000000 and up (about 386 KiB). To move it without rebuilding:

```bash
sst configs/rev_system.py -- ... --heap-target 0x50000000       # bambu_rev.add_kernel(..., heap_target=...)
```

Rev serves virtual addresses straight from memory, so a target above 2 GiB also works, once the memory reaches it:
`--mem-end 0x1FFFFFFFF --backend-size 8GiB` for anything up to 8 GiB (the defaults stop at 2 GiB). Where it can
go and what is checked: [Addressing](Addressing.md).

## Not on Rev

Two different kernels at once: Rev takes one coprocessor per core, so use a Vanadis core or the no-core
path for that. The other limits are in [Overview, "Limits and open work"](Overview.md#limits-and-open-work).

## When it does not work

Look the message up in the one table for both cores:
[Integrating, "When it does not work"](Integrating.md#when-it-does-not-work). The rows marked Rev are the
ones specific to this path.
