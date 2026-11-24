#!/bin/bash
# gemm (PolyBench, MINI, float32) from PyTorch to a kernel running in the SST system, end to end:
#
#   1-4. scripts/polybench_host.sh gemm: sb_cli, soda-opt and bambu make the Verilog on PolyBench's real
#        inputs, bambu's native run of the kernel is compared with PyTorch's result, the Verilog is
#        checked against it in Verilator and, in SST without a core, on an ideal memory and behind
#        an L1
#   5. SST runs a Vanadis RISC-V core with the same kernel as its RoCC accelerator: a program
#      (sw/gemm.c) sets up its own data, starts the kernel and checks the result itself
#   6. the same with a Rev core (if Rev is installed with the coproc-ext branch, see docs/HOWTO-Rev.md):
#      the kernel is a RevCoProc with a memory port of its own on the core's cache
#
#   scripts/gemm_mini.sh [work_dir]      (default build/gemm)
#
# RUNS (default 3) is how many times the kernel is run back to back in the core runs and the L1 run:
# the first run has cold caches, the others show the warm numbers and exercise a restart.
#
# Needs what soda-benchmarks needs (docs/ModelConversionTools.md there), including torch-mlir's
# Python; TORCH_MLIR_DIR says where it is (default $SODA_ROOT/torch-mlir).

set -e -o pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
WORK="${1:-$HERE/build/gemm}"
RUNS="${RUNS:-3}"

# 1-4
RUNS="$RUNS" "$HERE/scripts/polybench_host.sh" gemm "$WORK"
WORK="$(cd "$WORK" && pwd)"
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

# 5. the core
make -B -C "$HERE/sw" RUNS="$RUNS" > /dev/null
mkdir -p "$WORK/run"
. "$HERE/scripts/judge.sh"
echo "== core + kernel (Vanadis)"
(cd "$WORK/run" && rm -f stdout-* stderr-* &&
  sst "$HERE/configs/system.py" -- --exe "$HERE/sw/gemm" --device gemm --element-dir "$WORK/element" 2>&1 |
    grep -E "Simulation is complete|FATAL" && cat stdout-*) | judged "gemm on a Vanadis core" || true

# 6. a Rev core (needs Rev's newlib toolchain, RVCC, and a Rev with the coproc-ext branch installed)
if [ -f "$HERE/build/elements/libsodarev.dylib" ] && [ -f "${RVCC:-$HOME/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc}" ]; then
  make -B -C "$HERE/sw/rev" gemm RUNS="$RUNS" > /dev/null
  mkdir -p "$WORK/rev_run"
  echo "== Rev core + kernel"
  (cd "$WORK/rev_run" &&
    sst "$HERE/configs/rev_system.py" -- --exe "$HERE/sw/rev/gemm.exe" --device gemm --element-dir "$WORK/element" 2>&1 |
      grep -E "per run|Simulation is complete|results wrong|PASSED|FAILED|FATAL") | judged "gemm on a Rev core" || true
else
  echo "== Rev core + kernel: skipped (no Rev coprocessor library or no Rev toolchain)"
fi
judged_exit
