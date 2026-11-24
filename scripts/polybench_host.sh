#!/bin/bash
# A PolyBench kernel (MINI, float32) from PyTorch to Verilog, and the Verilog run in SST without a
# core, against bambu's own testbench's expected output:
#
#   1. soda-benchmarks makes the kernel's model directory (docs/ModelFormat.md): sb_cli's bambu-tb
#      backend, stage model. soda-opt and bambu make the Verilog; bambu's testbench runs the lowered
#      kernel natively on its real inputs (PolyBench's init_array), soda-benchmarks compares that with
#      PyTorch's result, and the Verilog, run in Verilator, is checked against it (07_results.txt).
#      model.json records it all; scripts/model.py refuses a model whose check did not pass
#   2. build_kernel.sh makes the verilator-sst Direct model of the kernel
#   3. CMake builds this repository's SST elements
#   4. SST runs the kernel on an ideal memory (the timing of bambu's testbench) and behind an L1
#
#   scripts/polybench_host.sh <kernel> [work_dir]      kernel: atax, gemver, threemm, ... (sb_cli list)
#                                                      work_dir defaults to build/<kernel>
#
# Needs what soda-benchmarks needs (docs/ModelConversionTools.md there), including torch-mlir's
# Python; TORCH_MLIR_DIR says where it is (default $SODA_ROOT/torch-mlir). RUNS (default 1) runs
# the kernel that many times back to back in the L1 run.

set -e -o pipefail

[ "$#" -ge 1 ] || { echo "Usage: $0 <kernel> [work_dir]" >&2; exit 1; }
KERNEL="$1"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
WORK="${2:-$HERE/build/$KERNEL}"
mkdir -p "$WORK"; WORK="$(cd "$WORK" && pwd)"
SB="$SODA_ROOT/soda-benchmarks"
TORCH_MLIR_DIR="${TORCH_MLIR_DIR:-$SODA_ROOT/torch-mlir}"
RUNS="${RUNS:-1}"

. "$TORCH_MLIR_DIR/venv/bin/activate"
export PYTHONPATH="$TORCH_MLIR_DIR/build/tools/torch-mlir/python_packages/torch_mlir:$SB"

# 1. the model directory
EXP="$WORK/exp"
RUN="$EXP/output/bambu-devpanda-tb/baseline"
# a build from before soda-benchmarks wrote model.json is thrown away
[ -f "$RUN/model.json" ] || rm -rf "$EXP" "$WORK/model"
if [ ! -f "$RUN/model.json" ]; then
  # sb_cli creates the experiment under soda-benchmarks and registers it there; move it out and
  # leave soda-benchmarks as it was
  registry_dirty="$(git -C "$SB" status --porcelain benches/experiments/registry.py)"
  rm -rf "$EXP"
  created="$(cd "$SB" && python -m sb_cli init --benchmark_name "$KERNEL" \
      --dataset MINI --dtype float32 --device nangate45 --clock_period 5 --flow baseline \
      --backend bambu-tb --stage model --output_dir "$EXP" | sed -n 's/.*Created experiment: //p')"
  rm -f "$EXP"
  mv "$created" "$EXP"
  [ -z "$registry_dirty" ] && git -C "$SB" checkout benches/experiments/registry.py
  make -C "$EXP" model
fi
echo "bambu testbench (Verilator): $(cat "$RUN/07_results.txt")   (pass, cycles)"
python3 "$HERE/scripts/model.py" "$RUN"

# 2. the kernel's verilator-sst model, 3. the SST elements
[ -f "$WORK/model/build/libverilatorsst${KERNEL}Direct.dylib" ] || "$HERE/scripts/build_kernel.sh" "$RUN" "$KERNEL" "$WORK/model"
# say so if Rev was not found (its coprocessors are then not built), instead of failing later
cmake_out="$(cmake -S "$HERE" -B "$HERE/build/elements" -DVERILATOR_SST_SRC="$SODA_ROOT/verilator-sst")"
grep "Rev not found" <<< "$cmake_out" || true
cmake --build "$HERE/build/elements" > /dev/null
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

# 4. SST
run() {
  echo "== $*"
  sst "$HERE/configs/kernel.py" -- --device "$KERNEL" --run-dir "$RUN" --model-dir "$WORK/model" "$@" 2>&1 |
    grep -E "PASSED|FAILED|wrong|per run|Simulation is complete|FATAL" | judged "$KERNEL $*" || true
}
. "$HERE/scripts/judge.sh"
run --ideal-latency 0
run --mem-latency 50ns --runs "$RUNS"
judged_exit
