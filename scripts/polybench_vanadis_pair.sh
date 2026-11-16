#!/bin/bash
# Two different PolyBench kernels on one Vanadis core, run at the same time: A on RoCC unit 0 (custom-0) and B on
# unit 1 (custom-1), with the generic driver (sw/driver2.c) and the data of bambu's testbench for each.
#
#   scripts/polybench_vanadis_pair.sh <kernelA> <kernelB>      needs scripts/polybench_host.sh for each first
#
# Both kernels were built for the memory at 0x40000000, so B is moved to B_TARGET (default 0x50000000):
# the program is linked with its memory there (sw/link.ld KHEAP1) and the second unit relocates the kernel.
# RUNS (default 3). Needs riscv64-elf-gcc.

set -e -o pipefail

[ "$#" -eq 2 ] || { echo "Usage: $0 <kernelA> <kernelB>" >&2; exit 1; }
A="$1"; B="$2"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
RUNS="${RUNS:-3}"
CC="${CC:-riscv64-elf-gcc}"
B_TARGET="${B_TARGET:-0x50000000}"
WA="$HERE/build/$A"; WB="$HERE/build/$B"
for k in "$A" "$B"; do
  [ -f "$HERE/build/$k/model/build/libverilatorsst${k}Direct.dylib" ] || { echo "run scripts/polybench_host.sh $k first" >&2; exit 1; }
  [ -f "$HERE/build/$k/model/kernel_memory.json" ] ||
    "$HERE/scripts/kernel_memory.py" "$HERE/build/$k/exp/output/bambu-devpanda-tb/baseline" "$HERE/build/$k/model/kernel_memory.json"
done
OUT="$HERE/build/pair_${A}_${B}"
mkdir -p "$OUT"
python3 "$HERE/scripts/gen_driver.py" "$WA/exp/output/bambu-devpanda-tb/baseline" "$OUT/kernel_data_a.h" - A_ > /dev/null
python3 "$HERE/scripts/gen_driver.py" "$WB/exp/output/bambu-devpanda-tb/baseline" "$OUT/kernel_data_b.h" - B_ > /dev/null
"$CC" -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding -DRUNS="$RUNS" -I"$OUT" \
  -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments \
  -Wl,--defsym=KHEAP_SIZE="$("$HERE/scripts/kheap_size.py" "$WA/model")" \
  -Wl,--defsym=KHEAP1="$B_TARGET" -Wl,--defsym=KHEAP1_SIZE="$("$HERE/scripts/kheap_size.py" "$WB/model")" \
  -o "$OUT/driver2.exe" "$HERE/sw/crt0.S" "$HERE/sw/driver2.c"

export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
echo "== $A (unit 0) and $B (unit 1, memory at $B_TARGET) on one Vanadis core"
(cd "$OUT" && rm -f stdout-* stderr-* &&
  sst "$HERE/configs/system.py" -- --exe driver2.exe --device "$A" --model-dir "$WA/model" \
      --kernel "$B:$WB/model:$B_TARGET" |
    grep -E "bambu_check|FATAL|Simulation is complete" && cat stdout-*)
