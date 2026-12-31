# tests/

Checks of specific behaviour. You do not need them to use a kernel. Run them after changing the
engine, the relocation, the checks or the configurations, to confirm the cases that were
investigated still behave as [Addressing](../docs/Addressing.md) describes.

Each script except `multicore_openmp.sh`, `calyx_test.sh` and `circt_test.sh` builds on the kernel's work directory, `build/<kernel>/`, so run
`scripts/gemm_mini.sh` (or `scripts/polybench_host.sh <kernel>`, or `scripts/prepare_kernel.sh <model_dir>`) first.
`multicore_openmp.sh` needs no kernel: it runs a program prebuilt in the sst-elements source (`SST_ELEMENTS_SRC`).
`calyx_test.sh` needs no bambu kernel: it needs a [Calyx](https://github.com/calyxir/calyx) checkout with its compiler
built, and prints the commands to make one if it is missing. `circt_test.sh` needs a
[CIRCT](https://github.com/llvm/circt) release, and says which if there is none.

| Script | Checks | Run it after changing |
|---|---|---|
| `relocate_test.sh [work_dir]` | moving the kernel's memory at run time: on Rev (also above 2 GiB and 4 GiB), on Vanadis, two instances and two different kernels, and that the static and run-time checks stop bad systems | relocation, `bambu_check`, the valid-range check, the memory parts of a configuration |
| `pageend_test.sh <kernel>...` | `readSize` 0 and 1 on Vanadis with the program's data ending exactly at a page boundary | the engine's read sizes, `sw/driver.c` |
| `multicore_openmp.sh` | several Vanadis cores (`configs/system.py --cores`): sst-elements' multicore OpenMP test passes on 3 and 4 cores with upstream's output, and stops on 2 | the cores, caches or router of `system.py` |
| `mixed_streams.sh` | a different kernel on each Vanadis core (`system.py --per-core` with an `--exe` per process): gemm and atax as two streams pass, each on a core of its own, and `system.py` stops several `--exe` without `--per-core`, or a program that does not map every kernel's memory | `system.py`'s processes or checks, `sw/driver.c` |
| `calyx_test.sh` | kernels from Calyx, another HLS generator, in place of bambu's without a core (`configs/array_kernel.py`), on a Rev core (`rev_system.py`) and on a Vanadis core (`system.py`): a dot product and an integer GEMM pass behind an L1 and with no cache, a systolic array the same (and with an L1 that takes one request a cycle, and with requests of up to a cache line, without and with a matrix to add, and loading B by rows, and a 2 x 2 one; it needs a Python with numpy), and the GEMM, the array, and the GEMM done on the array in tiles, from programs on Rev and Vanadis, with the recorded cycle counts; on Vanadis also bambu's GEMM and Calyx's at once, if `build/gemm` is there; a wrong result is reported and a bad pointer stops the run. What Calyx is and how to run a kernel of it: [HLSGenerators](../docs/HLSGenerators.md#running-a-calyx-kernel) | `ArrayKernelEngine` or its owners, `CalyxKernelEngine`, `KernelRevCoProc`, `KernelRoCC`, `build_calyx_kernel.sh`, `gen_calyx_api.py`, `array_api.py`, `array_kernel.py`, or the version of Calyx or verilator-sst |
| `circt_test.sh` | kernels from CIRCT's `hlstool`: an integer GEMM, and a running sum in place with an integer argument, without a core (behind an L1 and with no cache) and from programs on Rev and Vanadis, with the recorded cycle counts; bambu's GEMM and CIRCT's at once on Vanadis, if `build/gemm` is there; a wrong result is reported, a bad pointer stops the run, and the build script refuses what it cannot handle ([HLSGenerators](../docs/HLSGenerators.md#running-a-kernel-from-circt)) | the same shared parts, `CirctKernelEngine`, `build_circt_kernel.sh`, `gen_circt_api.py`, or the version of CIRCT or verilator-sst |
| `rev_limits.sh` | what a Rev core does when a program's heap or stack grows too large (`configs/rev_plain.py`, `sw/rev/limits.c`) | Rev, or the Rev limits `bambu_check` applies |

`relocate_test.sh` gives each case an expected result: `PASSED` with no `FAILED` or `FATAL`, or the
message of a check that is meant to stop the run. A case that prints something else, or nothing at all,
is reported `NOT OK` with the end of its log, and the script exits 1 once the remaining cases have run.
It skips its Rev and Vanadis parts when those tools are missing. `pageend_test.sh` prints the result of
each run (`PASSED`/`FAILED`) for you to read. `multicore_openmp.sh` prints a line for each core count and exits 1
if any is `NOT OK`, and `mixed_streams.sh` (gemm and atax prepared first) and
`calyx_test.sh` and `circt_test.sh` do the same for each of their cases. `rev_limits.sh` is an observation, not a pass/fail test: it prints
how far the heap and stack got before Rev stopped the program.
