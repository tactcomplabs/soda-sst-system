#!/bin/bash
# A PolyBench kernel on a Vanadis core: the generic driver program (sw/driver.c) with the data of
# bambu's testbench for the kernel, run with the kernel as the core's RoCC accelerator.
#
#   scripts/polybench_vanadis.sh <kernel> [work_dir]      needs the kernel prepared (scripts/prepare_kernel.sh)
#
# RUNS (default 3): how many times the kernel is run back to back. HEAP_TARGET: move the kernel's own memory
# there (the program is linked with it there, and the core's RoCC unit relocates the kernel: docs/Addressing.md).
# MAX_CYCLES: the kernel's cycle limit (default the configuration's, 200 million). Needs riscv64-elf-gcc
# (sw/Makefile).

set -e -o pipefail

[ "$#" -ge 1 ] || { echo "Usage: $0 <kernel> [work_dir]" >&2; exit 1; }
KERNEL="$1"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
WORK="${2:-$HERE/build/$KERNEL}"
MODEL="$WORK/model_dir"
[ -f "$WORK/element/build/libverilatorsst${KERNEL}Direct.dylib" ] || { echo "$KERNEL is not prepared: scripts/polybench_host.sh $KERNEL, or scripts/prepare_kernel.sh <model_dir>" >&2; exit 1; }
RUNS="${RUNS:-3}"
CC="${CC:-riscv64-elf-gcc}"

python3 "$HERE/scripts/gen_driver.py" "$MODEL" "$WORK/kernel_data.h" "$WORK/kernel_globals.mem" > /dev/null
KHEAP_SIZE="$("$HERE/scripts/kheap_size.py" "$WORK/element")"
DEFS="-Wl,--defsym=KHEAP_SIZE=$KHEAP_SIZE"
TARGET_ARGS=""
if [ -n "${HEAP_TARGET:-}" ]; then
  DEFS="$DEFS -Wl,--defsym=KHEAP=$HEAP_TARGET"
  TARGET_ARGS="--heap-target $HEAP_TARGET"
fi
mkdir -p "$WORK/vanadis_run"
"$CC" -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding -DRUNS="$RUNS" -I"$WORK" \
  -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments $DEFS -o "$WORK/vanadis_run/driver_vanadis.exe" \
  "$HERE/sw/crt0.S" "$HERE/sw/driver.c"

# the kernel's constants are in the program (kernel_data.h), not --globals: that writes physical memory at the
# kernel's addresses, which are virtual here
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
echo "== $KERNEL on a Vanadis core (kernel memory $KHEAP_SIZE${HEAP_TARGET:+ at $HEAP_TARGET})"
. "$HERE/scripts/judge.sh"
(cd "$WORK/vanadis_run" && rm -f stdout-* stderr-* &&
  sst "$HERE/configs/system.py" -- --exe driver_vanadis.exe --device "$KERNEL" --element-dir "$WORK/element" $TARGET_ARGS \
    ${MAX_CYCLES:+--max-cycles "$MAX_CYCLES"} 2>&1 |
    grep -E "bambu_check|FATAL|Simulation is complete" && cat stdout-*) | judged "$KERNEL on a Vanadis core" || true
judged_exit
