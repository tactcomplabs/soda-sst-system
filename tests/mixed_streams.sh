#!/bin/bash
# A different kernel on each Vanadis core, as streams (configs/system.py --per-core with an --exe per process):
#
#   1. gemm and atax on two cores (scripts/polybench_vanadis_mixed.sh): each stream passes, and each kernel
#      ran on a core of its own
#   2. several --exe without --per-core: system.py stops, naming what it needs
#   3. a program per process where one does not map the second kernel's memory: bambu_check stops the run, as
#      it would with a single program
#
#   tests/mixed_streams.sh        needs gemm and atax prepared (scripts/polybench_host.sh gemm atax), and
#                                 riscv64-elf-gcc
#
# Prints each case's lines and NOT OK where they are not what the case expects; exits 1 if any case is NOT OK.

set -e -o pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
B="$HERE/build"
W="$B/mixed_gemm_atax"
failed=0
# check LABEL EXPECT OUTPUT: EXPECT is a regular expression OUTPUT must contain
check() {
  printf '== %s\n%s\n' "$1" "$3"
  grep -qE "$2" <<< "$3" || { echo "NOT OK: expected /$2/"; failed=$((failed + 1)); }
}

out="$(RUNS=1 THREADS=2 "$HERE/scripts/polybench_vanadis_mixed.sh" gemm atax 2>&1 || true)"
check "gemm and atax, a stream each on two cores" "^== gemm atax" "$out"
grep -q "NOT OK" <<< "$out" && { echo "NOT OK: a stream did not pass"; failed=$((failed + 1)); }

# the programs case 1 built, both mapping gemm's and atax's memory
K=(--device gemm --element-dir "$B/gemm/element" --kernel "atax:$B/atax/element:0x50000000")
out="$(cd "$W" && sst --run-mode init "$HERE/configs/system.py" -- --exe gemm.exe --exe atax.exe "${K[@]}" --cores 2 2>&1 || true)"
check "two --exe without --per-core" "several --exe need --per-core" "$(grep -E "several --exe|FATAL|PASSED" <<< "$out")"

# sw/gemm maps only gemm's memory, so it cannot be a process on cores that also have atax
out="$(cd "$W" && sst --run-mode init "$HERE/configs/system.py" -- --exe gemm.exe --exe "$HERE/sw/gemm" "${K[@]}" --cores 2 --per-core 2>&1 || true)"
check "a program that does not map the second kernel's memory" "bambu_check: the program gemm does not map the kernel's memory 0x50000000" \
  "$(grep -E "bambu_check|FATAL" <<< "$out")"

[ "$failed" = 0 ] && echo "mixed_streams.sh: all cases OK" || { echo "mixed_streams.sh: $failed NOT OK"; exit 1; }
