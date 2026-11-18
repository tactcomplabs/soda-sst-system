# HOWTO: a kernel on a Rev core

The kernel is a coprocessor of a Rev RISC-V core, on Rev's `RevMemCoProc` and the `Xcoproc`
instructions. The core and the kernel each have a memory port, and the two meet at one bus and one
L1, so what the core has just written is what the kernel reads.

![a Rev core with a kernel](img/topology/rev.svg)

Choose this path for the simplest setup with a program driving one kernel, or to put the kernel's
memory above 2 GiB. For virtual memory or several kernels on one core, see
[a Vanadis core](HOWTO-Vanadis.md). [Overview](Overview.md#choose-a-path) compares the paths.

## Needs

* SST 16.0 and the soda-benchmarks tools (including `sb_cli`): `source scripts/env.sh` puts them on `PATH`.
* Rev from the [`coproc-ext`](https://github.com/tactcomplabs/rev/tree/coproc-ext) branch, built and
  installed (the `Xcoproc` extension, and Rev forwarding init, setup, finish and complete to a
  coprocessor), and its newlib RISC-V toolchain. The scripts look for them at
  `REV_SRC=~/git/rev` and `RVCC=~/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc`;
  `export` both if yours are elsewhere (the compile line in step 3 uses them).
* The `sodarev` element library (`build/elements`): step 1 builds it.

## 1. Build the kernel

```bash
scripts/polybench_host.sh gemm        # any name `sb_cli list` shows; about 2 minutes; also builds build/elements
```

PyTorch, soda-opt and bambu make the Verilog; Verilator makes the model (`build/gemm/model`); the
kernel runs in SST with no core as a check.

## 2. Run it with the generic program

```bash
scripts/polybench_rev.sh gemm
```

This builds `sw/rev/driver.c` with bambu's testbench data for the kernel, runs `configs/rev_system.py`
and checks the result against bambu's. You should see the kernel's cycles per run and `PASSED`:

```text
gemm on the kernel, kernel cycles per run: 351404 347470 346083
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
SST_LIB_PATH=build/elements sst configs/rev_system.py -- --exe prog.exe --device gemm --model-dir build/gemm/model
```

The core's default machine is `RV64GC_Xcoproc`; a program that reads the cycle counter (`rdcycle`)
needs `--machine RV64GC_Zicntr_Xcoproc`. `examples/rev_user/` has more programs
(`scripts/example_user.sh` builds and runs them all).

## 4. Your own SST system

`configs/rev_system.py` is the system the scripts use. For a system of your own, add the kernel to the core you
built with one call and connect its memory interface to the cache the core uses:

```python
import bambu_rev
kernel_if = bambu_rev.add_kernel(cpu, "gemm", model_dir="build/gemm/model")
sst.Link("kernel_bus").connect((kernel_if, "lowlink", "1ns"), (bus, "highlink1", "1ns"))   # the core's bus and L1
```

[`examples/rev_user/system.py`](../examples/rev_user/system.py) is a complete system built this way: copy it. What
the system must provide, and the checks that catch what it does not, are in [OwnSystem](OwnSystem.md).

## 5. Move the kernel's memory

The kernel's own memory is at 0x40000000 and up (about 390 KiB). To move it without rebuilding:

```bash
sst configs/rev_system.py -- ... --heap-target 0x50000000       # bambu_rev.add_kernel(..., heap_target=...)
```

Rev serves virtual addresses straight from memory, so a target above 2 GiB also works. Where it can
go and what is checked: [Addressing](Addressing.md).

## Not on Rev

Two different kernels at once: Rev takes one coprocessor per core (the host and a Vanadis core
run several).

## When it does not work

| You see | Cause |
|---|---|
| `failed to decode instruction` at the first `bk_` call | the core's `machine` lacks `_Xcoproc`, or the Rev is not the `coproc-ext` one |
| `cannot find a destination for address ...` at start | a Rev without `coproc-ext`, or the kernel's interface is not connected |
| `bambu_check: ...` and the run stops before it starts | the kernel's memory does not fit the memory you configured: the message has the addresses and what to change |
| `response to a request that was not sent` | an address the memory does not serve: the controller's range or the backend size does not cover the kernel's memory, or a pointer is outside it |
| `Out of memory / Unable to expand system break` | `printf` or `malloc` in the program: use `rev_write` and static arrays |

The rest: [Integrating](Integrating.md) ("When it does not work") and [Addressing](Addressing.md).
