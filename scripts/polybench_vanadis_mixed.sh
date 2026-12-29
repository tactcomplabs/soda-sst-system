#!/bin/bash
# Two to four different PolyBench kernels as streams, one per Vanadis core: every core has all the kernels on its
# RoCC units (the first on unit 0, custom-0, the others on units 1 to 3), and stream i is a process of its own
# whose program (sw/driver.c built with UNIT=i) drives only kernel i, with the data of bambu's testbench for it.
#
#   scripts/polybench_vanadis_mixed.sh <kernel> <kernel> [<kernel> [<kernel>]]
#                                                   needs each kernel prepared first
#
# Use it to see different kernels share the memory system, each with a core of its own. Every core has every
# kernel because Vanadis's OS, not the program, picks which core runs which process: whichever core a stream
# lands on, its kernel is there. As in scripts/polybench_vanadis_multi.sh, the first kernel's memory stays at
# 0x40000000 and the others are moved to T1, T2, T3 (defaults 0x50000000, 0x51000000, 0x52000000); every
# program maps them all (sw/link.ld KHEAP to KHEAP3), so each passes configs/system.py's checks.
#
# RUNS (default 3): how many times each kernel is run back to back. L2_WAYS: each L2's associativity
# (system.py --l2-ways). THREADS: SST's threads (sst -n), the same results sooner. Prints each kernel run's
# finished line (its core and unit, and from when to when in simulated time) and each process's output, and
# passes only when every stream passes and each kernel ran on a core of its own. Writes
# build/mixed_<kernels>/, with the statistics in stats.csv. Needs riscv64-elf-gcc.

set -e -o pipefail

[ "$#" -ge 2 ] && [ "$#" -le 4 ] || { echo "Usage: $0 <kernel> <kernel> [<kernel> [<kernel>]]" >&2; exit 1; }
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
RUNS="${RUNS:-3}"
CC="${CC:-riscv64-elf-gcc}"
NK=$#
KERNELS=("$@")
TARGETS=("" "${T1:-0x50000000}" "${T2:-0x51000000}" "${T3:-0x52000000}")
OUT="$HERE/build/mixed_$(IFS=_; echo "${KERNELS[*]}")"
mkdir -p "$OUT"

# the link flags map every kernel's memory, so each program does; the system gets every kernel on every core
DEFS=""
KARGS=()
for i in $(seq 0 $((NK - 1))); do
  k="${KERNELS[$i]}"
  W="$HERE/build/$k"
  [ -f "$W/element/build/libverilatorsst${k}Direct.dylib" ] || { echo "$k is not prepared: scripts/polybench_host.sh $k, or scripts/prepare_kernel.sh <model_dir>" >&2; exit 1; }
  mkdir -p "$OUT/$k"
  python3 "$HERE/scripts/gen_driver.py" "$W/model_dir" "$OUT/$k/kernel_data.h" "$OUT/$k/kernel_globals.mem" > /dev/null
  SZ="$("$HERE/scripts/kheap_size.py" "$W/element")"
  if [ "$i" -eq 0 ]; then
    DEFS="$DEFS -Wl,--defsym=KHEAP_SIZE=$SZ"
  else
    DEFS="$DEFS -Wl,--defsym=KHEAP${i}=${TARGETS[$i]} -Wl,--defsym=KHEAP${i}_SIZE=$SZ"
    KARGS+=(--kernel "$k:$W/element:${TARGETS[$i]}")
  fi
done
EXES=()
for i in $(seq 0 $((NK - 1))); do
  k="${KERNELS[$i]}"
  "$CC" -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding -DRUNS="$RUNS" -DUNIT="$i" \
    -I"$OUT/$k" -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments $DEFS -o "$OUT/$k.exe" "$HERE/sw/crt0.S" "$HERE/sw/driver.c"
  EXES+=(--exe "$k.exe")
done
TARGET_ARGS="--cores $NK --per-core"
[ -n "${L2_WAYS:-}" ] && TARGET_ARGS="$TARGET_ARGS --l2-ways $L2_WAYS"

export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
ON="$NK Vanadis cores (a stream each)"
echo "== ${KERNELS[*]} on $ON"
. "$HERE/scripts/judge.sh"
(cd "$OUT" && rm -f stdout-* stderr-* stats.csv &&
  sst ${THREADS:+-n "$THREADS"} "$HERE/configs/system.py" -- "${EXES[@]}" --device "${KERNELS[0]}" \
      --element-dir "$HERE/build/${KERNELS[0]}/element" "${KARGS[@]}" $TARGET_ARGS --stats-file stats.csv 2>&1 |
    grep -E "bambu_check|FATAL|Simulation is complete|kernel finished" | tee finished.log &&
  # process 100 + i is stream i, which runs kernel i (its unit is i, whichever core it is on)
  for i in $(seq 0 $((NK - 1))); do echo "-- process $((100 + i)): ${KERNELS[$i]}"; cat "stdout-$((100 + i))"; done
  n="$(grep -l PASSED stdout-* 2>/dev/null | wc -l | tr -d ' ')"
  [ "$n" = "$NK" ] || echo "FAILED: $n of $NK streams passed"
  # each unit's kernel ran on one core only, and each core ran one unit: cpu<c>:rocc[<i>] (unit 0 is cpu<c>:rocc)
  pairs="$(sed -nE 's/.*BambuKernelRoCC (cpu[0-9]+):rocc(\[([0-9])\])?: kernel finished.*/\1 \3/p' finished.log | sed 's/ $/ 0/' | sort -u)"
  [ "$(cut -d' ' -f1 <<< "$pairs" | sort -u | wc -l | tr -d ' ')" = "$NK" ] &&
    [ "$(cut -d' ' -f2 <<< "$pairs" | sort -u | wc -l | tr -d ' ')" = "$NK" ] &&
    [ "$(wc -l <<< "$pairs" | tr -d ' ')" = "$NK" ] ||
    echo "FAILED: the kernels did not run one to a core ($(tr '\n' ',' <<< "$pairs"))"
  ) | judged "${KERNELS[*]} on $ON" || true
judged_exit
