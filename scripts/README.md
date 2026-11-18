# scripts/

`source scripts/env.sh` once for `sst` (16.0) and the soda-benchmarks tools on `PATH`; every
script that needs it sources it itself.

## Start here

| I want to… | Run |
|---|---|
| see the whole flow once, on gemm (about 3 minutes) | `scripts/gemm_mini.sh` |
| take any PolyBench kernel from PyTorch to Verilog and run it without a core | `scripts/polybench_host.sh <kernel>` |
| then run it on a Rev core | `scripts/polybench_rev.sh <kernel>` |
| or on a Vanadis core | `scripts/polybench_vanadis.sh <kernel>` |
| several different kernels on one Vanadis core | `scripts/polybench_vanadis_multi.sh <k1> <k2> [<k3> [<k4>]]` |
| call a kernel from my own C program | `scripts/package_kernel.sh <kernel>` ([Integrating](../docs/Integrating.md)), then `scripts/example_user.sh` for worked examples |
| regenerate the topology pictures | `scripts/gen_topology.sh` |

`polybench_host.sh` comes first for any kernel: it makes the Verilog, the model and the testbench
data (`build/<kernel>/`) that the other scripts read. Kernel names are those of `sb_cli list`.

## Running a kernel in SST

| Script | Runs |
|---|---|
| `gemm_mini.sh` | gemm end to end: PyTorch, Verilog, verilator-sst model, then SST on the stand-alone host, a Vanadis core and a Rev core |
| `polybench_host.sh` | one kernel: PyTorch to Verilog, checked against bambu's own testbench and PyTorch, then in SST with no core ([`configs/kernel.py`](../configs/README.md#kernelpy)) on an ideal memory and behind an L1 |
| `polybench_rev.sh` | on a Rev core, with a generic driver program generated from bambu's testbench ([`configs/rev_system.py`](../configs/README.md#rev_systempy)) |
| `polybench_vanadis.sh` | on a Vanadis core as a RoCC accelerator ([`configs/system.py`](../configs/README.md#systempy)) |
| `polybench_vanadis_multi.sh`, `polybench_vanadis_pair.sh` | two to four different kernels on one Vanadis core (the pair script is the two-kernel form) |
| `overlap.sh` | the core works while the kernel runs: the work alone, the kernel alone, both |

## Using a kernel from your own program

| Script | Does |
|---|---|
| `package_kernel.sh` | gathers what you need in `build/<kernel>/package/`: the generated header `<kernel>_kernel.h`, `bambu_kernel.h` (Rev) and `USE.txt`, and `package/vanadis/` with the same for a Vanadis core |
| `example_user.sh` | runs `examples/rev_user/` (`gemm_chain.c`, `bicg_pair.c`, `trmm_symm.c`) on Rev, and on Vanadis if `riscv64-elf-gcc` is present |
| `example_memcoproc.sh` | `examples/rev_memcoproc/`: a coprocessor of your own on Rev's `RevMemCoProc`, no bambu |

## Checks and tests

| Script | Shows |
|---|---|
| `relocate_test.sh` | moving the kernel's memory at run time: on Rev (also above 2 GiB and 4 GiB), on Vanadis, two instances, and the run-time and static checks ([Addressing](../docs/Addressing.md)) |
| `pageend_test.sh <kernel>...` | `readSize` with the program's data ending at a page boundary on Vanadis |
| `rev_limits.sh` | what a Rev core does when a program's heap or stack grows too large |

## Building blocks (called by the scripts above)

| File | Does |
|---|---|
| `build_kernel.sh` | builds the verilator-sst Direct model of a bambu kernel and installs it where `SST_LIB_PATH` can find it |
| `kernel_memory.py`, `kheap_size.py` | where the kernel's own memory is (`kernel_memory.json`), and how much a Vanadis program must reserve for it |
| `gen_bambu_tb.py`, `testdata.py`, `check_golden.py` | the testbench bambu runs on PolyBench's real inputs, and the check of PyTorch's result against bambu's native run |
| `gen_driver.py` | turns bambu's testbench image into the data of the generic driver program (`sw/driver.c`, `sw/rev/driver.c`) |
| `gen_kernel_api.py` | writes the C header a program uses to call a kernel (Rev; Vanadis with a fourth argument) |
| `dot_fold.py`, `gen_topology.sh` | the topology pictures in `docs/img/topology/` |
| `env.sh` | the environment: `sst` (16.0) and the soda-benchmarks tools (`sb_cli`, soda-opt, bambu) on `PATH`; `SST_HOME` and `SODA_ROOT` say where they are |
