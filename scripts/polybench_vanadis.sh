#!/bin/bash
# A PolyBench kernel on a Vanadis core: the generic driver program (sw/driver.c) with the data of
# bambu's testbench for the kernel, run with the kernel as the core's RoCC accelerator.
#
#   scripts/polybench_vanadis.sh <kernel> [work_dir]      needs the kernel prepared (scripts/prepare_kernel.sh)
#
# RUNS (default 3): how many times the kernel is run back to back. HEAP_TARGET: move the kernel's own memory
# there (the program is linked with it there, and the core's RoCC unit relocates the kernel: docs/Addressing.md).
# CORES (default 1): that many cores, each running its own copy of the program on its own copy of the kernel
# (configs/system.py --per-core), sharing the router, directory and memory; passes when every copy passes.
# L2_WAYS: each L2's associativity (system.py --l2-ways). THREADS: SST's threads (sst -n), the same results sooner
# on several cores. Each run leaves the kernel and L2 statistics in <work_dir>/vanadis_run/stats.csv
# (scripts/core_cycles.py reads them).
# MAX_CYCLES: the kernel's cycle limit (default the configuration's, 200 million).
# Needs riscv64-elf-gcc (sw/Makefile).

set -e -o pipefail

[ "$#" -ge 1 ] || { echo "Usage: $0 <kernel> [work_dir]" >&2; exit 1; }
KERNEL="$1"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
WORK="${2:-$HERE/build/$KERNEL}"; WORK="$(cd "$WORK" 2>/dev/null && pwd || echo "$WORK")"   # absolute: the run is in a folder of its own
MODEL="$WORK/model_dir"
[ -f "$WORK/element/build/libverilatorsst${KERNEL}Direct.dylib" ] || { echo "$KERNEL is not prepared: scripts/polybench_host.sh $KERNEL, or scripts/prepare_kernel.sh <model_dir>" >&2; exit 1; }
RUNS="${RUNS:-3}"
CORES="${CORES:-1}"
CC="${CC:-riscv64-elf-gcc}"

python3 "$HERE/scripts/gen_driver.py" "$MODEL" "$WORK/kernel_data.h" "$WORK/kernel_globals.mem" > /dev/null
KHEAP_SIZE="$("$HERE/scripts/kheap_size.py" "$WORK/element")"
DEFS="-Wl,--defsym=KHEAP_SIZE=$KHEAP_SIZE"
TARGET_ARGS=""
[ "$CORES" -gt 1 ] && TARGET_ARGS="--cores $CORES --per-core"
[ -n "${L2_WAYS:-}" ] && TARGET_ARGS="$TARGET_ARGS --l2-ways $L2_WAYS"
if [ -n "${HEAP_TARGET:-}" ]; then
  DEFS="$DEFS -Wl,--defsym=KHEAP=$HEAP_TARGET"
  TARGET_ARGS="$TARGET_ARGS --heap-target $HEAP_TARGET"
fi
mkdir -p "$WORK/vanadis_run"
"$CC" -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding -DRUNS="$RUNS" -I"$WORK" \
  -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments $DEFS -o "$WORK/vanadis_run/driver_vanadis.exe" \
  "$HERE/sw/crt0.S" "$HERE/sw/driver.c"

# the kernel's constants are in the program (kernel_data.h), not --globals: that writes physical memory at the
# kernel's addresses, which are virtual here
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
ON="a Vanadis core"; [ "$CORES" -gt 1 ] && ON="$CORES Vanadis cores (a copy on each)"
echo "== $KERNEL on $ON (kernel memory $KHEAP_SIZE${HEAP_TARGET:+ at $HEAP_TARGET})"
. "$HERE/scripts/judge.sh"
# also each kernel run's finished line: which core, and from when to when in simulated time
KEEP="bambu_check|FATAL|Simulation is complete|kernel finished"
(cd "$WORK/vanadis_run" && rm -f stdout-* stderr-* stats.csv &&
  sst ${THREADS:+-n "$THREADS"} "$HERE/configs/system.py" -- --exe driver_vanadis.exe --device "$KERNEL" \
    --element-dir "$WORK/element" $TARGET_ARGS --stats-file stats.csv \
    ${MAX_CYCLES:+--max-cycles "$MAX_CYCLES"} 2>&1 |
    grep -E "$KEEP" &&
  if [ "$CORES" -gt 1 ]; then
    # one process per core, in stdout-<pid>; the OS picks the core, so the cycles by core are in stats.csv
    for f in stdout-*; do echo "-- process ${f#stdout-}"; cat "$f"; done
    n="$(grep -l PASSED stdout-* 2>/dev/null | wc -l | tr -d ' ')"
    [ "$n" = "$CORES" ] || echo "FAILED: $n of $CORES copies passed"
    python3 "$HERE/scripts/core_cycles.py" stats.csv
  else cat stdout-*; fi) | judged "$KERNEL on $ON" || true
judged_exit
