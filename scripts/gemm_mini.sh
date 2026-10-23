#!/bin/bash
# gemm (PolyBench, MINI, float32) from PyTorch to a kernel running in the SST system, end to end:
#
#   1. sb_cli scaffolds the experiment and soda-opt + bambu make the Verilog, with bambu's
#      pure-Verilog testbench run under Verilator as the reference (07_results.txt)
#   2. build_kernel.sh makes the verilator-sst Direct model of the kernel
#   3. CMake builds this repository's SST elements
#   4. SST runs the kernel on flat memory and behind an L1, and checks the result against
#      bambu's expected memory image
#   5. SST runs a Vanadis RISC-V core with the same kernel as its RoCC accelerator: a program
#      (sw/gemm.c) sets up the data, starts the kernel and checks the result itself
#   6. the same with a Rev core (if Rev is installed with the coproc-init branch, see docs/RevSpike.md):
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
mkdir -p "$WORK"; WORK="$(cd "$WORK" && pwd)"
SB="$SODA_ROOT/soda-benchmarks"
TORCH_MLIR_DIR="${TORCH_MLIR_DIR:-$SODA_ROOT/torch-mlir}"
RUNS="${RUNS:-3}"

. "$TORCH_MLIR_DIR/venv/bin/activate"
export PYTHONPATH="$TORCH_MLIR_DIR/build/tools/torch-mlir/python_packages/torch_mlir:$SB"

# 1. Verilog
EXP="$WORK/exp"
RUN="$EXP/output/bambu-devpanda-tb/baseline"
if [ ! -f "$RUN/07_results.txt" ]; then
  # sb_cli creates the experiment under soda-benchmarks and registers it there; move it out and
  # leave soda-benchmarks as it was
  registry_dirty="$(git -C "$SB" status --porcelain benches/experiments/registry.py)"
  rm -rf "$EXP"
  created="$(cd "$SB" && python -m sb_cli init --benchmark_name PolyBenchPyTorch.linear_algebra.blas.gemm \
      --dataset MINI --dtype float32 --device nangate45 --clock_period 5 --flow baseline --stage llvm \
      --output_dir "$EXP" | sed -n 's/.*Created experiment: //p')"
  rm -f "$EXP"
  mv "$created" "$EXP"
  [ -z "$registry_dirty" ] && git -C "$SB" checkout benches/experiments/registry.py
  cat >> "$EXP/Makefile" <<'MK'

SIMULATION_FILE_PATH=$(ODIR)/forward_kernel_testbench.c
$(SIMULATION_FILE_PATH): $(ODIR)/04_llvm_baseline.mlir
include $(SCRIPTS_DIR)/mkinc/llvm_to_verilog_devpanda_tb.mk
MK
  make -C "$EXP" SCRIPTS_DIR="$SB/scripts" output/bambu-devpanda-tb/baseline/07_results.txt
fi
echo "bambu testbench (Verilator): $(cat "$RUN/07_results.txt")   (pass, cycles)"

# 2. the kernel's verilator-sst model, 3. the SST elements
[ -f "$WORK/model/build/libverilatorsstgemmDirect.dylib" ] || "$HERE/scripts/build_kernel.sh" "$RUN" gemm "$WORK/model"
cmake -S "$HERE" -B "$HERE/build/elements" -DVERILATOR_SST_SRC="$SODA_ROOT/verilator-sst" > /dev/null
cmake --build "$HERE/build/elements" > /dev/null
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

# 4. SST
run() {
  echo "== $*"
  sst "$HERE/configs/kernel.py" -- --device gemm --run-dir "$RUN" --model-dir "$WORK/model" "$@" | grep -E "PASSED|FAILED|wrong|per run|Simulation is complete"
}
run --ideal-latency 0        # ideal memory: the timing of bambu's own testbench (cycles within 2 of it)
run --no-cache --mem-latency 50ns
run --mem-latency 50ns --runs "$RUNS"

# 5. the core
make -B -C "$HERE/sw" RUNS="$RUNS" > /dev/null
mkdir -p "$WORK/run"
echo "== core + kernel (Vanadis)"
(cd "$WORK/run" && rm -f stdout-* stderr-* &&
  sst "$HERE/configs/system.py" -- --exe "$HERE/sw/gemm" --device gemm --model-dir "$WORK/model" |
    grep -E "Simulation is complete" && cat stdout-*)

# 6. a Rev core (needs Rev's newlib toolchain, RVCC, and a Rev with the coproc-init branch installed)
if [ -f "$HERE/build/elements/libsodarev.dylib" ] && [ -f "${RVCC:-$HOME/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc}" ]; then
  make -B -C "$HERE/sw/rev" gemm RUNS="$RUNS" > /dev/null
  mkdir -p "$WORK/rev_run"
  echo "== Rev core + kernel"
  (cd "$WORK/rev_run" &&
    sst "$HERE/configs/rev_system.py" -- --exe "$HERE/sw/rev/gemm.exe" --device gemm --model-dir "$WORK/model" |
      grep -E "per run|Simulation is complete|results wrong|PASSED|FAILED")
else
  echo "== Rev core + kernel: skipped (no Rev coprocessor library or no Rev toolchain)"
fi
