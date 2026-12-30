# sw/: programs for the cores

What runs on the simulated core, in two directories because the two cores differ: a freestanding
program on Vanadis, a newlib program on Rev. Both call the kernel through the same kind of C API
(`bambu_kernel.h`), so a program's source can be the same on either (see
[Integrating](../docs/Integrating.md)).

## Vanadis (this directory)

Freestanding RISC-V (no libc), on Vanadis's emulated Linux syscalls. Needs `riscv64-elf-gcc`.

```bash
make -C sw                    # gemm, gemm2
make -C sw KHEAP=0x50000000   # the kernel's memory elsewhere: link it there (and run with --heap-target)
```

| File | Is |
|---|---|
| `gemm.c`, `gemm2.c` | hand-written gemm programs: one kernel, and two instances (`gemm_mini.sh`, `tests/relocate_test.sh`) |
| `driver.c` | the generic driver of any kernel: runs it on the data of bambu's testbench and checks the result; `scripts/polybench_vanadis.sh` builds it. `-DUNIT=1` to `3` drives the kernel on that RoCC unit, with its memory at `KHEAP1` to `KHEAP3` (`scripts/polybench_vanadis_mixed.sh`, a program per stream) |
| `drivern.c` | the same for two to four different kernels (`scripts/polybench_vanadis_multi.sh`) |
| `link.ld`, `crt0.S`, `rt.h` | the linker script (it reserves the kernel's memory at `KHEAP`, and `KHEAP1` to `KHEAP3` for further kernels, and puts the data in a segment apart from the code: see below), startup code, and a tiny runtime (output, cycles) |
| `vanadis/bambu_kernel.h` | the C API for a kernel on a RoCC unit: `bk_start`, `bk_wait`, `bk_cycles`, with `BK_UNIT` selecting custom-0 to custom-3 |

**Why the data has a segment of its own.** Vanadis's OS shares the pages of a program's code segment (the one
with the entry point) between all the processes running that program, and does not copy them when one writes.
With the data in that segment, copies of one program on several cores (`configs/system.py --per-core`) would
share their arrays and their kernels' status records. A program linked without `link.ld` must keep its writable
data out of the code segment too.

The kernel's memory is not the program's: `link.ld` reserves it so the OS maps it, and
`scripts/kheap_size.py` says how much a kernel needs. `configs/bambu_check.py` stops the run if the
program does not map where the kernel's memory is.

## Rev (`sw/rev/`)

Newlib RISC-V programs, built with Rev's toolchain (`RVCC`): `make -C sw/rev`.

| File | Is |
|---|---|
| `gemm.c` | a hand-written gemm program (`gemm_mini.sh`, `tests/relocate_test.sh`) |
| `driver.c` | the generic driver (`scripts/polybench_rev.sh`) |
| `bambu_kernel.h` | the C API for a kernel on Rev's `Xcoproc` instructions |
| `overlap.c` | the core works while the kernel runs (`scripts/overlap.sh`) |
| `limits.c` | heap and stack limits of a Rev core (`tests/rev_limits.sh`) |
| `rt.h` | a small runtime (output, cycles) |

## Your own program

Do not add it here: `scripts/package_kernel.sh <kernel>` makes the header for your kernel, and
[`examples/rev_user/`](../examples/rev_user/README.md) has worked programs that build on it, for either core.
