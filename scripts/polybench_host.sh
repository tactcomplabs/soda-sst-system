#!/bin/bash
# A PolyBench kernel (MINI, float32) from PyTorch to Verilog, and the Verilog run in SST without a
# core, against bambu's own testbench's expected output. The one script that knows soda-benchmarks'
# experiment layout: it makes the model directory there and hands it to scripts/prepare_kernel.sh.
#
#   1. soda-benchmarks makes the kernel's model directory (docs/ModelFormat.md) in an experiment,
#      build/sb/<kernel>: sb_cli's bambu-tb backend, stage model. soda-opt and bambu make the Verilog;
#      bambu's testbench runs the lowered kernel natively on its real inputs (PolyBench's init_array),
#      soda-benchmarks compares that with PyTorch's result, and the Verilog, run in Verilator, is
#      checked against it (07_results.txt). model.json records it all
#   2. scripts/prepare_kernel.sh makes the work directory from it: the link model_dir, the kernel's
#      SST element (element/) and this repository's SST elements
#   3. SST runs the kernel on an ideal memory (the timing of bambu's testbench) and behind an L1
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

# 1. the model directory, made by soda-benchmarks
SBX="$HERE/build/sb/$KERNEL"
MODEL="$SBX/output/bambu-devpanda-tb/baseline"
# a work directory from before prepare_kernel.sh held soda-benchmarks' experiment itself; it is cleared
[ -d "$WORK/exp" ] && rm -rf "$WORK/exp" "$WORK/model"
if [ ! -f "$MODEL/model.json" ]; then
  # sb_cli creates the experiment under soda-benchmarks and registers it there; move it out and
  # leave soda-benchmarks as it was
  registry_dirty="$(git -C "$SB" status --porcelain benches/experiments/registry.py)"
  rm -rf "$SBX"; mkdir -p "$(dirname "$SBX")"
  created="$(cd "$SB" && python -m sb_cli init --benchmark_name "$KERNEL" \
      --dataset MINI --dtype float32 --device nangate45 --clock_period 5 --flow baseline \
      --backend bambu-tb --stage model --output_dir "$SBX" | sed -n 's/.*Created experiment: //p')"
  rm -f "$SBX"
  mv "$created" "$SBX"
  [ -z "$registry_dirty" ] && git -C "$SB" checkout benches/experiments/registry.py
  make -C "$SBX" model
fi
echo "bambu testbench (Verilator): $(cat "$MODEL/07_results.txt")   (pass, cycles)"

# 2. the work directory
"$HERE/scripts/prepare_kernel.sh" "$MODEL" "$WORK"
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

# 3. SST
run() {
  echo "== $*"
  sst "$HERE/configs/kernel.py" -- --device "$KERNEL" --model "$WORK/model_dir" --element-dir "$WORK/element" "$@" 2>&1 |
    grep -E "PASSED|FAILED|wrong|per run|Simulation is complete|FATAL" | judged "$KERNEL $*" || true
}
. "$HERE/scripts/judge.sh"
run --ideal-latency 0
run --mem-latency 50ns --runs "$RUNS"
judged_exit
