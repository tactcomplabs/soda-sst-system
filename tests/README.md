# tests/

Checks of specific behaviour. You do not need them to use a kernel. Run them after changing the
engine, the relocation, the checks or the configurations, to confirm the cases that were
investigated still behave as [Addressing](../docs/Addressing.md) describes.

Each script except `multicore_openmp.sh` builds on the kernel's work directory, `build/<kernel>/`, so run
`scripts/gemm_mini.sh` (or `scripts/polybench_host.sh <kernel>`, or `scripts/prepare_kernel.sh <model_dir>`) first.
`multicore_openmp.sh` needs no kernel: it runs a program prebuilt in the sst-elements source (`SST_ELEMENTS_SRC`).

| Script | Checks | Run it after changing |
|---|---|---|
| `relocate_test.sh [work_dir]` | moving the kernel's memory at run time: on Rev (also above 2 GiB and 4 GiB), on Vanadis, two instances and two different kernels, and that the static and run-time checks stop bad systems | relocation, `bambu_check`, the valid-range check, the memory parts of a configuration |
| `pageend_test.sh <kernel>...` | `readSize` 0 and 1 on Vanadis with the program's data ending exactly at a page boundary | the engine's read sizes, `sw/driver.c` |
| `multicore_openmp.sh` | several Vanadis cores (`configs/system.py --cores`): sst-elements' multicore OpenMP test passes on 3 and 4 cores with upstream's output, and stops on 2 | the cores, caches or router of `system.py` |
| `mixed_streams.sh` | a different kernel on each Vanadis core (`system.py --per-core` with an `--exe` per process): gemm and atax as two streams pass, each on a core of its own, and `system.py` stops several `--exe` without `--per-core`, or a program that does not map every kernel's memory | `system.py`'s processes or checks, `sw/driver.c` |
| `rev_limits.sh` | what a Rev core does when a program's heap or stack grows too large (`configs/rev_plain.py`, `sw/rev/limits.c`) | Rev, or the Rev limits `bambu_check` applies |

`relocate_test.sh` gives each case an expected result: `PASSED` with no `FAILED` or `FATAL`, or the
message of a check that is meant to stop the run. A case that prints something else, or nothing at all,
is reported `NOT OK` with the end of its log, and the script exits 1 once the remaining cases have run.
It skips its Rev and Vanadis parts when those tools are missing. `pageend_test.sh` prints the result of
each run (`PASSED`/`FAILED`) for you to read. `multicore_openmp.sh` prints a line for each core count and exits 1
if any is `NOT OK`, and `mixed_streams.sh` (gemm and atax prepared first) does the same for each of its cases. `rev_limits.sh` is an observation, not a pass/fail test: it prints
how far the heap and stack got before Rev stopped the program.
