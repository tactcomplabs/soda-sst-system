#!/bin/bash
# A PolyBench kernel on a Rev core: the generic driver program (sw/rev/driver.c) with the data of
# bambu's testbench for the kernel, run with the kernel as the core's coprocessor.
#
#   scripts/polybench_rev.sh <kernel> [work_dir]      needs the kernel prepared (scripts/prepare_kernel.sh)
#
# RUNS (default 3) is how many times the kernel is run back to back. RVCC: Rev's newlib compiler.
# MAX_CYCLES: the kernel's cycle limit (default the configuration's, 200 million).

set -e -o pipefail

[ "$#" -ge 1 ] || { echo "Usage: $0 <kernel> [work_dir]" >&2; exit 1; }
KERNEL="$1"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
WORK="${2:-$HERE/build/$KERNEL}"; WORK="$(cd "$WORK" 2>/dev/null && pwd || echo "$WORK")"   # absolute: the run is in a folder of its own
MODEL="$WORK/model_dir"
[ -f "$WORK/element/build/libverilatorsst${KERNEL}Direct.dylib" ] || { echo "$KERNEL is not prepared: scripts/polybench_host.sh $KERNEL, or scripts/prepare_kernel.sh <model_dir>" >&2; exit 1; }
RUNS="${RUNS:-3}"
REV_SRC="${REV_SRC:-$HOME/git/rev}"
RVCC="${RVCC:-$HOME/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc}"

python3 "$HERE/scripts/gen_driver.py" "$MODEL" "$WORK/kernel_data.h" "$WORK/kernel_globals.mem"
"$RVCC" -march=rv64gc -static -O1 -I"$REV_SRC/common/syscalls" -I"$WORK" -DRUNS="$RUNS" \
  -o "$WORK/driver_rev.exe" "$HERE/sw/rev/driver.c"

export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
mkdir -p "$WORK/rev_run"
echo "== $KERNEL on a Rev core (bambu testbench: $(cat "$MODEL/07_results.txt" | tr '\t' ' '))"
. "$HERE/scripts/judge.sh"
(cd "$WORK/rev_run" &&
  sst "$HERE/configs/rev_system.py" -- --exe "$WORK/driver_rev.exe" --device "$KERNEL" --element-dir "$WORK/element" --globals "$WORK/kernel_globals.mem" \
    ${MAX_CYCLES:+--max-cycles "$MAX_CYCLES"} 2>&1 |
    grep -E "per run|wrong|PASSED|FAILED|FATAL|Simulation is complete") | judged "$KERNEL on a Rev core" || true
judged_exit
