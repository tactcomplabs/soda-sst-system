#!/bin/bash
# The TensorFlow model EELS called from a program of your own (examples/rev_user/eels.c), on a Rev core and,
# if its compiler is there, on a Vanadis core. Separate from example_user.sh because it is slow: EELS is
# about 4.1 million kernel cycles on ideal memory and 8 to 13 million behind a cache, which take about half an
# hour on Rev and an hour on Vanadis.
#
#   scripts/example_eels.sh [model_dir]
#
# Needs EELS prepared (build/eels). Without it, give its model directory: `make model` in soda-benchmarks'
# models/tensorflow/EELS (with TensorFlow's Python first on PATH) makes it in
# output/bambu-devpanda-tb/baseline, and this script prepares it with scripts/prepare_kernel.sh.

set -e -o pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
REV_SRC="${REV_SRC:-$HOME/git/rev}"
RVCC="${RVCC:-$HOME/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc}"
W="$HERE/build/eels"

if [ "$#" -ge 1 ]; then
  "$HERE/scripts/prepare_kernel.sh" "$1" "$W"
elif [ ! -f "$W/model_dir/model.json" ]; then
  echo "EELS is not prepared: give its model directory (make model in soda-benchmarks' models/tensorflow/EELS)" >&2
  exit 1
fi

# say so if Rev was not found (its coprocessors are then not built), instead of failing later
cmake_out="$(cmake -S "$HERE" -B "$HERE/build/elements" -DVERILATOR_SST_SRC="$SODA_ROOT/verilator-sst")"
grep "Rev not found" <<< "$cmake_out" || true
cmake --build "$HERE/build/elements" > /dev/null
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
"$HERE/scripts/package_kernel.sh" eels > /dev/null
. "$HERE/scripts/judge.sh"

# Rev: the kernel's constants (the network's weights) come from the package's eels_globals.mem
"$RVCC" -march=rv64gc -static -O1 -I"$W/package" -I"$HERE/sw/rev" -I"$REV_SRC/common/syscalls" \
  -o "$W/eels.exe" "$HERE/examples/rev_user/eels.c"
mkdir -p "$W/example_run"
echo "== eels on a Rev core (examples/rev_user/system.py)"
(cd "$W/example_run" &&
  sst "$HERE/examples/rev_user/system.py" -- --exe "$W/eels.exe" --device eels --element-dir "$W/element" \
    --globals "$W/package/eels_globals.mem" 2>&1 |
    grep -E "^eels|PASSED|FAILED|FATAL|Simulation is complete") | judged "eels on Rev" || true

# Vanadis: the generated header writes the constants into the kernel's memory at the first eels_start
cc="${CC:-riscv64-elf-gcc}"
if command -v "$cc" > /dev/null; then
  "$cc" -march=rv64imafd -mabi=lp64d -O1 -mno-relax -nostdlib -static -ffreestanding -I"$W/package/vanadis" \
    -I"$HERE/sw" -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments \
    -Wl,--defsym=KHEAP_SIZE="$("$HERE/scripts/kheap_size.py" "$W/element")" \
    -o "$W/eels.vanadis.exe" "$HERE/sw/crt0.S" "$HERE/examples/rev_user/eels.c"
  mkdir -p "$W/example_run_vanadis"
  echo "== eels on a Vanadis core (configs/system.py)"
  (cd "$W/example_run_vanadis" && rm -f stdout-* stderr-* &&
    sst "$HERE/configs/system.py" -- --exe "$W/eels.vanadis.exe" --device eels --element-dir "$W/element" 2>&1 |
      grep -E "FATAL|Simulation is complete" ; cat stdout-*) | judged "eels on Vanadis" || true
fi
judged_exit
