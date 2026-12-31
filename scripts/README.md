# scripts/

`source scripts/env.sh` once for `sst` (16.0) and the soda-benchmarks tools on `PATH`; every
script that needs it sources it itself.

## Start here

| I want to… | Run |
|---|---|
| see the whole flow once, on gemm (about 3 minutes) | `scripts/gemm_mini.sh` |
| take any PolyBench kernel from PyTorch to Verilog and run it without a core | `scripts/polybench_host.sh <kernel>` |
| use a model directory I already have, from any source ([ModelFormat](../docs/ModelFormat.md)) | `scripts/prepare_kernel.sh <model_dir>` |
| then run it on a Rev core | `scripts/polybench_rev.sh <kernel>` |
| or on a Vanadis core | `scripts/polybench_vanadis.sh <kernel>` |
| the same kernel on each of N Vanadis cores, a stream each | `CORES=N scripts/polybench_vanadis.sh <kernel>` |
| several different kernels on one Vanadis core | `scripts/polybench_vanadis_multi.sh <k1> <k2> [<k3> [<k4>]]` |
| a different kernel on each of two to four Vanadis cores, a stream each | `scripts/polybench_vanadis_mixed.sh <k1> <k2> [<k3> [<k4>]]` |
| call a kernel from my own C program | `scripts/package_kernel.sh <kernel>` ([Integrating](../docs/Integrating.md)), then `scripts/example_user.sh` for worked examples (`scripts/example_eels.sh` for the TensorFlow model EELS) |
| regenerate the topology pictures | `scripts/gen_topology.sh` |
| regenerate every number in docs/Results.md | `scripts/results.sh` (after `polybench_host.sh` for each kernel) |

A kernel is prepared first: `prepare_kernel.sh` makes its work directory, `build/<kernel>/`, from its model directory
(the link `model_dir` and the SST element `element/`), and the other scripts read that. `polybench_host.sh` has
soda-benchmarks make the model directory (in `build/sb/<kernel>/`) and then prepares it. Kernel names are those soda-benchmarks lists ([README, Needs](../README.md#needs)).

## Running a kernel in SST

| Script | Runs |
|---|---|
| `gemm_mini.sh` | gemm end to end: PyTorch, Verilog, verilator-sst model, then SST with no core, on a Vanadis core and a Rev core |
| `polybench_host.sh` | one kernel: PyTorch to Verilog by soda-benchmarks, checked against bambu's own testbench and PyTorch, prepared, then in SST with no core ([`configs/kernel.py`](../configs/README.md#kernelpy)) on an ideal memory and behind an L1 |
| `polybench_rev.sh` | on a Rev core, with a generic driver program generated from bambu's testbench ([`configs/rev_system.py`](../configs/README.md#rev_systempy)) |
| `polybench_vanadis.sh` | on a Vanadis core as a RoCC accelerator ([`configs/system.py`](../configs/README.md#systempy)) |
| `polybench_vanadis_multi.sh` | two to four different kernels on one Vanadis core |
| `polybench_vanadis_mixed.sh` | two to four different kernels as streams, one per Vanadis core: every core has them all, and each stream's program drives its own (`system.py --per-core` with an `--exe` per process) |
| `overlap.sh` | the core works while the kernel runs: the work alone, the kernel alone, both |
| `results.sh [kernel ...]`, `results.sh tflite`, `results.sh streams [model]` | every number of [Results](../docs/Results.md), with the commands above, into `build/results/` (`build/results-tflite/` for the TFLite models, whose runs take days; `build/results-streams/<model>/` for an MLPerf Tiny model on several cores, by default `anomaly_detection`, about 3 hours): the tables (`tables.md`, by `results_tables.py`), every run's log, and the commit and settings they came from. About 20 minutes for the 13 kernels, about 50 with `FRESH=1` (rebuild them from PyTorch first); it fails if any run does not pass or prints no result. `RESUME=1` reruns only the jobs that did not pass and keeps the rest, for a long run that stopped or hit one problem (not for `streams`); `MAX_CYCLES` is the kernel's cycle limit (1 billion for the TFLite models and the streams, otherwise the configurations' 200 million) |

## Using a kernel from your own program

| Script | Does |
|---|---|
| `package_kernel.sh` | gathers what you need in `build/<kernel>/package/`: the generated header `<kernel>_kernel.h`, `bambu_kernel.h` (Rev) and `USE.txt`, and `package/vanadis/` with the same for a Vanadis core |
| `example_user.sh` | builds and runs every program in [`examples/rev_user/`](../examples/rev_user/README.md): three on Rev, and on Vanadis (if `riscv64-elf-gcc` is present) those three plus trmm/symm and two kernels at once |
| `example_eels.sh [model_dir]` | `examples/rev_user/eels.c`: the TensorFlow model EELS from a program of your own, on Rev and on Vanadis; separate from `example_user.sh` because it takes about an hour and a half |
| `example_memcoproc.sh` | `examples/rev_memcoproc/`: a coprocessor of your own on Rev's `RevMemCoProc`, no bambu |

## Checks and tests

These are in [`tests/`](../tests/README.md). You do not need them to use a kernel.

## Building blocks (called by the scripts above)

| File | Does |
|---|---|
| `prepare_kernel.sh` | makes a kernel's work directory from its model directory: checks `model.json`, links `model_dir`, builds `element/` with `build_kernel.sh`, and builds this repository's SST elements |
| `build_kernel.sh` | builds the verilator-sst Direct model of a bambu kernel (the element) and installs it where `SST_LIB_PATH` can find it |
| `build_calyx_kernel.sh` | the same for a kernel from Calyx: compiles it to SystemVerilog, builds its model and, with `gen_calyx_api.py`, writes the C header a program on a core calls it through ([HLSGenerators](../docs/HLSGenerators.md#running-a-calyx-kernel)); you run this one yourself |
| `build_circt_kernel.sh` | the same for a kernel in MLIR, through CIRCT's `hlstool` and `gen_circt_api.py` ([HLSGenerators](../docs/HLSGenerators.md#running-a-kernel-from-circt)) |
| `array_api.py` | what those two share: `kernel_arguments.json` and the C header |
| `kernel_memory.py`, `kheap_size.py` | where the kernel's own memory is (`kernel_memory.json`), and how much a Vanadis program must reserve for it |
| `model.py` | reads a model directory's `model.json` ([docs/ModelFormat.md](../docs/ModelFormat.md)), the one reader of the format; refuses a model this repository cannot run, such as one whose check against the framework did not pass |
| `bambu_image.py` | reads bambu's testbench images (`tb_*.mem`) for the Python tools here |
| `gen_driver.py` | turns bambu's testbench image into the data of the generic driver program (`sw/driver.c`, `sw/rev/driver.c`) |
| `gen_kernel_api.py` | writes the C header a program uses to call a kernel, from its `model.json` (Rev; Vanadis with `--vanadis`) |
| `dot_fold.py`, `gen_topology.sh` | the topology pictures in `docs/img/topology/` |
| `core_cycles.py` | each core's kernel cycles from a `--stats-file` CSV of `configs/system.py`: with one process per core (`--per-core`) the OS picks the core, so the program's own output cannot say which core it ran on |
| `judge.sh` | sourced by the scripts that show a run's output through a filter: makes them exit 1, naming the runs, if a run printed FAILED, FATAL, MISMATCH or no PASSED |
| `check_doc_links.py` | checks that every relative link in the Markdown resolves, sections included |
| `env.sh` | the environment: `sst` (16.0) and the soda-benchmarks tools (soda-opt, bambu) on `PATH`, and the defaults of `SODA_ROOT`, `SST_HOME`, `REV_SRC` and `RVCC` ([README, Needs](../README.md#needs)) |
