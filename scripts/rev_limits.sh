#!/bin/bash
# What a Rev core does when a program uses more heap or stack than Rev gives it (sw/rev/limits.c;
# docs/Addressing.md): brk memory is not mapped, mmap stops at maxHeapSize, the stack at 1 MiB.
#
#   scripts/rev_limits.sh            needs Rev's newlib toolchain (RVCC) and a coproc-ext Rev

set -e -o pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
REV_SRC="${REV_SRC:-$HOME/git/rev}"
RVCC="${RVCC:-$HOME/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc}"
mkdir -p "$HERE/build/limits" && cd "$HERE/build/limits"
for m in BRK MMAP STACK; do
  "$RVCC" -march=rv64gc -static -O1 -I"$REV_SRC/common/syscalls" -DLIMIT_$m -o limits_$m.exe "$HERE/sw/rev/limits.c"
  echo "== $m"
  sst "$HERE/configs/rev_plain.py" -- --exe limits_$m.exe 2>&1 |
    grep -E "end of static|stack top|Out Of Memory|Segmentation|refused|usable|FATAL" | cut -c1-230 | head -4 || true
  case $m in
    MMAP) echo "   ($(sst "$HERE/configs/rev_plain.py" -- --exe limits_$m.exe 2>&1 | grep -c 'mmap ok') 'mmap ok' lines before it stopped; the addresses repeat after 16)";;
    STACK) echo "   (last 'stack used': $(sst "$HERE/configs/rev_plain.py" -- --exe limits_$m.exe 2>&1 | grep 'stack used' | tail -1))";;
  esac
done
