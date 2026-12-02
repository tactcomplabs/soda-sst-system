#!/bin/bash
# Does the core work while the kernel runs? sw/rev/overlap.c on a Rev core with the gemm kernel,
# with work shorter than the kernel and (OVERLAP_LONG) longer than it. Times are core cycles.
#
#   scripts/overlap.sh        needs gemm prepared (scripts/polybench_host.sh gemm)

set -e -o pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
WORK="$HERE/build/gemm"
[ -f "$WORK/element/build/libverilatorsstgemmDirect.dylib" ] || { echo "gemm is not prepared: scripts/polybench_host.sh gemm, or scripts/prepare_kernel.sh <model_dir>" >&2; exit 1; }
REV_SRC="${REV_SRC:-$HOME/git/rev}"
RVCC="${RVCC:-$HOME/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc}"
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

mkdir -p "$WORK/overlap_run"
run() {   # run <label> <extra cflags>
  "$RVCC" -march=rv64gc -static -O1 -I"$REV_SRC/common/syscalls" $2 -o "$WORK/overlap_run/overlap.exe" "$HERE/sw/rev/overlap.c" 2> /dev/null
  echo "== $1"
  (cd "$WORK/overlap_run" &&
    sst "$HERE/configs/rev_system.py" -- --exe overlap.exe --device gemm --element-dir "$WORK/element" \
      --machine RV64GC_Zicntr_Xcoproc 2>&1 | grep -E "^alu|^mem|the work|wrong|PASSED|FAILED|FATAL") | judged "$1" || true
}
. "$HERE/scripts/judge.sh"
run "work shorter than the kernel" ""
run "work longer than the kernel" "-DALU_ITERS=120000 -DMEM_PASSES=40"
judged_exit
