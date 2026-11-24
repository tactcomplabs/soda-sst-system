# tests/

Checks of specific behaviour. You do not need them to use a kernel. Run them after changing the
engine, the relocation, the checks or the configurations, to confirm the cases that were
investigated still behave as [Addressing](../docs/Addressing.md) describes.

Each script builds on the kernel's work directory, `build/<kernel>/`, so run `scripts/gemm_mini.sh` (or
`scripts/polybench_host.sh <kernel>`, or `scripts/prepare_kernel.sh <model_dir>`) first.

| Script | Checks | Run it after changing |
|---|---|---|
| `relocate_test.sh [work_dir]` | moving the kernel's memory at run time: on Rev (also above 2 GiB and 4 GiB), on Vanadis, two instances and two different kernels, and that the static and run-time checks stop bad systems | relocation, `bambu_check`, the valid-range check, the memory parts of a configuration |
| `pageend_test.sh <kernel>...` | `readSize` 0 and 1 on Vanadis with the program's data ending exactly at a page boundary | the engine's read sizes, `sw/driver.c` |
| `rev_limits.sh` | what a Rev core does when a program's heap or stack grows too large (`configs/rev_plain.py`, `sw/rev/limits.c`) | Rev, or the Rev limits `bambu_check` applies |

`relocate_test.sh` gives each case an expected result: `PASSED` with no `FAILED` or `FATAL`, or the
message of a check that is meant to stop the run. A case that prints something else, or nothing at all,
is reported `NOT OK` with the end of its log, and the script exits 1 once the remaining cases have run.
It skips its Rev and Vanadis parts when those tools are missing. `pageend_test.sh` prints the result of
each run (`PASSED`/`FAILED`) for you to read. `rev_limits.sh` is an observation, not a pass/fail test: it prints
how far the heap and stack got before Rev stopped the program.
