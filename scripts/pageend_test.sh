#!/bin/bash
# readSize at the end of a mapped page on a Vanadis core: the driver's data (sw/driver.c, -DARENA_AT_END) ends
# exactly at a page boundary with an unmapped page after it, and the kernel runs with --read-size 1 (the size it
# asks for) and --read-size 0 (the channel width, 8 bytes; a read of the last 4-byte value crosses the boundary).
#
#   scripts/pageend_test.sh <kernel>...      (needs scripts/polybench_host.sh <kernel> run first)
set -e -o pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
for K in "$@"; do
  W="$HERE/build/$K"; RUN="$W/exp/output/bambu-devpanda-tb/baseline"; D="$W/pageend"
  mkdir -p "$D"
  python3 "$HERE/scripts/gen_driver.py" "$RUN" "$D/kernel_data.h" - > /dev/null
  riscv64-elf-gcc -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding -DRUNS=1 -DARENA_AT_END \
    -I"$D" -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments -Wl,--defsym=KHEAP_SIZE="$("$HERE/scripts/kheap_size.py" "$W/model")" \
    -o "$D/driver.exe" "$HERE/sw/crt0.S" "$HERE/sw/driver.c"
  for RS in 1 0; do
    echo "== $K, data ends at a page boundary, --read-size $RS"
    (cd "$D" && rm -f stdout-* stderr-* &&
      { sst "$HERE/configs/system.py" -- --exe driver.exe --device "$K" --model-dir "$W/model" --read-size $RS 2>&1 |
          grep -E "FATAL|rror|nmapped|ault" | cut -c1-200 | head -3 || true; }
      cat stdout-* 2>/dev/null | head -3)
  done
done
