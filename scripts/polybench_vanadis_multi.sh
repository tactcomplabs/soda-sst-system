#!/bin/bash
# Two to four different PolyBench kernels on one Vanadis core, run at the same time: the first on RoCC unit 0
# (custom-0), the others on units 1 to 3, with the generic driver (sw/drivern.c) and the data of bambu's testbench
# for each.
#
#   scripts/polybench_vanadis_multi.sh <kernel> <kernel> [<kernel> [<kernel>]]
#                                                   needs scripts/polybench_host.sh for each first
#
# Every kernel was built for the memory at 0x40000000: the first stays there, the others are moved to T1, T2,
# T3 (defaults 0x50000000, 0x51000000, 0x52000000): the program is linked with each one's memory
# there (sw/link.ld KHEAP1 to KHEAP3) and the unit relocates the kernel. RUNS (default 3). Needs riscv64-elf-gcc.

set -e -o pipefail

[ "$#" -ge 2 ] && [ "$#" -le 4 ] || { echo "Usage: $0 <kernel> <kernel> [<kernel> [<kernel>]]" >&2; exit 1; }
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
RUNS="${RUNS:-3}"
CC="${CC:-riscv64-elf-gcc}"
NK=$#
KERNELS=("$@")
TARGETS=("" "${T1:-0x50000000}" "${T2:-0x51000000}" "${T3:-0x52000000}")
OUT="$HERE/build/multi_$(IFS=_; echo "${KERNELS[*]}")"
mkdir -p "$OUT"

DEFS=""
KARGS=()
LETTERS=(a b c d)
for i in $(seq 0 $((NK - 1))); do
  k="${KERNELS[$i]}"
  W="$HERE/build/$k"
  [ -f "$W/model/build/libverilatorsst${k}Direct.dylib" ] || { echo "run scripts/polybench_host.sh $k first" >&2; exit 1; }
  [ -f "$W/model/kernel_memory.json" ] ||
    "$HERE/scripts/kernel_memory.py" "$W/exp/output/bambu-devpanda-tb/baseline" "$W/model/kernel_memory.json"
  L="${LETTERS[$i]}"
  python3 "$HERE/scripts/gen_driver.py" "$W/exp/output/bambu-devpanda-tb/baseline" "$OUT/kernel_data_$L.h" - "$(echo "$L" | tr a-d A-D)_" > /dev/null
  SZ="$("$HERE/scripts/kheap_size.py" "$W/model")"
  if [ "$i" -eq 0 ]; then
    DEFS="$DEFS -Wl,--defsym=KHEAP_SIZE=$SZ"
  else
    n=$i; [ "$i" -eq 1 ] && n=1
    DEFS="$DEFS -Wl,--defsym=KHEAP${n}=${TARGETS[$i]} -Wl,--defsym=KHEAP${n}_SIZE=$SZ"
    KARGS+=(--kernel "$k:$W/model:${TARGETS[$i]}")
  fi
done
"$CC" -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding -DRUNS="$RUNS" -DNK=$NK -I"$OUT" \
  -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments $DEFS -o "$OUT/drivern.exe" "$HERE/sw/crt0.S" "$HERE/sw/drivern.c"

export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
echo "== ${KERNELS[*]} on one Vanadis core (units 0 to $((NK - 1)))"
. "$HERE/scripts/judge.sh"
(cd "$OUT" && rm -f stdout-* stderr-* &&
  sst "$HERE/configs/system.py" -- --exe drivern.exe --device "${KERNELS[0]}" --model-dir "$HERE/build/${KERNELS[0]}/model" \
      "${KARGS[@]}" 2>&1 |
    grep -E "bambu_check|FATAL|Simulation is complete" && cat stdout-*) | judged "${KERNELS[*]} on one Vanadis core" || true
judged_exit
