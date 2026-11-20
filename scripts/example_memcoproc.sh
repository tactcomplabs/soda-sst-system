#!/bin/bash
# The RevMemCoProc example (examples/rev_memcoproc/): SumCoProc, a small coprocessor that sums an
# array in the program's memory through a memory port of its own, on a Rev core. Needs Rev's
# coproc-ext branch, as the rest of the Rev side does; does not need the kernel flow.
#
#   scripts/example_memcoproc.sh

set -e -o pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
REV_SRC="${REV_SRC:-$HOME/git/rev}"
RVCC="${RVCC:-$HOME/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc}"

# say so if Rev was not found (its coprocessors are then not built), instead of failing later
cmake_out="$(cmake -S "$HERE" -B "$HERE/build/elements" -DVERILATOR_SST_SRC="$SODA_ROOT/verilator-sst")"
grep "Rev not found" <<< "$cmake_out" || true
cmake --build "$HERE/build/elements" > /dev/null
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

OUT="$HERE/build/memcoproc"
mkdir -p "$OUT"
"$RVCC" -march=rv64gc -static -O1 -I"$REV_SRC/common/syscalls" -o "$OUT/sum.exe" "$HERE/examples/rev_memcoproc/sum.c" 2> /dev/null
echo "== SumCoProc on a Rev core (examples/rev_memcoproc)"
. "$HERE/scripts/judge.sh"
(cd "$OUT" && sst "$HERE/examples/rev_memcoproc/system.py" -- --exe sum.exe 2>&1 |
  grep -E "^sum|PASSED|FAILED|FATAL|Simulation is complete") | judged "SumCoProc on a Rev core" || true
judged_exit
