#!/bin/bash
# Regenerate every number of docs/Results.md, with the commands the docs give, and record how.
#
#   scripts/results.sh [kernel ...]      (default: the 13 PolyBench kernels)
#
#   RUNS   kernel runs back to back in each run (default 3; the first has cold caches)
#   JOBS   kernels measured at once (default 4; each kernel's own runs are one after another)
#   FRESH  1: first rebuild each kernel from PyTorch with scripts/polybench_host.sh, one at a time (the
#          builds share build/elements), moving the old build to build/_previous/<kernel>. Use it for
#          numbers to publish, so none rests on an older build or an older soda-benchmarks.
#
# For each kernel: bambu's own testbench cycles, the check of bambu's native run against PyTorch, and
# SST on the no-core path (ideal memory, and behind a 16 KiB L1 with 50 ns memory), on a Rev core
# (scripts/polybench_rev.sh) and on a Vanadis core (scripts/polybench_vanadis.sh). For gemm also the
# methodology runs: the extra-latency sweep on ideal memory, no cache, read width 0 on both cores, the
# kernel at 200 MHz, and the core working while the kernel runs (scripts/overlap.sh).
#
# Needs each kernel built first (scripts/polybench_host.sh <kernel>); the Rev rows need Rev and its
# compiler, the Vanadis rows riscv64-elf-gcc. Writes build/results/ (replacing what is there):
#   meta.txt      the commit (and whether the tree had changes), date, tool versions and settings
#   results.tsv   one row per kernel and setup: kernel, setup, status, values
#   tables.md     the tables of docs/Results.md, made by scripts/results_tables.py
#   logs/         every run's full output
# A run that does not pass, or prints no result, is a row with status FAILED or NONE, and the script
# exits 1 after the rest have run; so is a kernel whose ideal-memory cycles are not bambu's less 2 (the
# engine's key invariant, the row "invariant").

set -e -o pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
RUNS="${RUNS:-3}"
JOBS="${JOBS:-4}"
export RUNS
if [ "$#" -gt 0 ]; then KERNELS="$*"; else
  KERNELS="atax bicg doitgen gemm gemver gesummv mvt symm syr2k syrk threemm trmm twomm"
fi
OUT="$HERE/build/results"
rm -rf "$OUT"
mkdir -p "$OUT/logs" "$OUT/runs"

if [ "${FRESH:-0}" = 1 ]; then
  mkdir -p "$HERE/build/_previous"
  for k in $KERNELS; do
    echo "results.sh: rebuilding $k from PyTorch"
    if [ -d "$HERE/build/$k" ]; then rm -rf "$HERE/build/_previous/$k"; mv "$HERE/build/$k" "$HERE/build/_previous/$k"; fi
    "$HERE/scripts/polybench_host.sh" "$k" > "$OUT/logs/$k.build.log" 2>&1 ||
      { echo "results.sh: building $k failed: $OUT/logs/$k.build.log" >&2; exit 1; }
  done
fi
for k in $KERNELS; do
  [ -f "$HERE/build/$k/model/build/libverilatorsst${k}Direct.dylib" ] ||
    { echo "results.sh: $k is not built: scripts/polybench_host.sh $k" >&2; exit 1; }
done

{
  echo "commit: $(git -C "$HERE" rev-parse --short HEAD)$( [ -n "$(git -C "$HERE" status --porcelain --untracked-files=no)" ] && echo ' (with uncommitted changes)')"
  echo "date: $(date '+%Y-%m-%d %H:%M %Z')"
  echo "sst: $(sst --version 2>&1 | head -1)"
  echo "verilator: $(verilator --version 2>&1 | head -1)"
  echo "host: $(uname -sm)"
  echo "RUNS: $RUNS"
  echo "kernels: $KERNELS"
  echo "kernels rebuilt from PyTorch for this run: $( [ "${FRESH:-0}" = 1 ] && echo yes || echo no)"
  echo "soda-benchmarks: $(git -C "$SODA_ROOT/soda-benchmarks" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  echo "soda-opt: $(git -C "$SODA_ROOT/soda-opt" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  echo "verilator-sst: $(git -C "$SODA_ROOT/verilator-sst" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  echo "bambu: $( (bambu --version 2>&1 || true) | sed -n 's/^Version: //p' | head -1)"
  tm="${TORCH_MLIR_DIR:-$SODA_ROOT/torch-mlir}"
  echo "torch-mlir: $(git -C "$tm/torch-mlir" rev-parse --short HEAD 2>/dev/null || git -C "$tm" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  echo "rev: $(git -C "$REV_SRC" rev-parse --short HEAD 2>/dev/null || echo unknown) ($(git -C "$REV_SRC" rev-parse --abbrev-ref HEAD 2>/dev/null))"
} > "$OUT/meta.txt"

# row KERNEL SETUP STATUS VALUES...: one line of results.tsv (per kernel first, joined at the end)
row() { local k="$1"; shift; printf '%s' "$k" >> "$OUT/runs/$k.tsv"; printf '\t%s' "$@" >> "$OUT/runs/$k.tsv"; echo >> "$OUT/runs/$k.tsv"; }

# status LOG: PASSED, FAILED, or NONE (no result at all)
status() {
  if grep -qE "FAILED|FATAL|MISMATCH" "$1"; then echo FAILED
  elif grep -q "PASSED" "$1"; then echo PASSED
  else echo NONE; fi
}

# cycles LOG: the kernel cycles of each run ("per run" line, else the single run's PASSED line)
cycles() {
  local per
  per="$(grep -E "kernel cycles per run:" "$1" | tail -1 | sed 's/.*kernel cycles per run: *//')"
  if [ -n "$per" ]; then echo "$per"; else
    grep -E "PASSED: [0-9]+ kernel cycles" "$1" | tail -1 | sed -E 's/.*PASSED: ([0-9]+) kernel cycles.*/\1/'
  fi
}

# host K NAME ARGS...: configs/kernel.py (the no-core path) on kernel K
host() {
  local k="$1" name="$2"; shift 2
  local log="$OUT/logs/$k.$name.log" run="$HERE/build/$k/exp/output/bambu-devpanda-tb/baseline"
  mkdir -p "$OUT/runs/$k.$name"
  (cd "$OUT/runs/$k.$name" &&
    sst "$HERE/configs/kernel.py" -- --device "$k" --run-dir "$run" --model-dir "$HERE/build/$k/model" "$@") > "$log" 2>&1 || true
  local rw
  rw="$(grep -E "PASSED: [0-9]+ kernel cycles" "$log" | head -1 | sed -E 's/.*cycles, ([0-9]+) reads, ([0-9]+) writes.*/\1 \2/')"
  row "$k" "$name" "$(status "$log")" "$(cycles "$log")" "${rw:-}"
}

measure() {
  local k="$1" run="$HERE/build/$1/exp/output/bambu-devpanda-tb/baseline"
  row "$k" bambu PASSED "$(awk '{print $2}' "$run/07_results.txt")"
  local glog="$OUT/logs/$k.golden.log" exp="$HERE/build/$k/exp"
  # PyTorch's result (testdata.h); a build from before polybench_host.sh kept it may lack it: make it as that does
  if [ ! -f "$exp/output/testdata.h" ]; then
    local tm="${TORCH_MLIR_DIR:-$SODA_ROOT/torch-mlir}"
    ( . "$tm/venv/bin/activate" &&
      export PYTHONPATH="$tm/build/tools/torch-mlir/python_packages/torch_mlir:$SODA_ROOT/soda-benchmarks" &&
      make -C "$exp" SCRIPTS_DIR="$SODA_ROOT/soda-benchmarks/scripts" output/testdata.h ) > "$OUT/logs/$k.testdata.log" 2>&1 || true
  fi
  python3 "$HERE/scripts/check_golden.py" "$run" "$HERE/build/$k/exp/output/testdata.h" > "$glog" 2>&1 || true
  local gs=NONE; grep -q ": OK:" "$glog" && gs=PASSED; grep -q "MISMATCH" "$glog" && gs=FAILED
  row "$k" golden "$gs" "$(sed -n 's/.*largest error \([^ ]*\) (tolerance \([^)]*\)).*/\1 \2/p' "$glog")"
  host "$k" ideal --ideal-latency 0 --runs "$RUNS"
  # the engine's key invariant: on ideal memory the kernel takes bambu's own testbench cycles less the 2 of the
  # reset/start handshake (docs/Results.md); any other number means the engine's timing changed
  local b i
  b="$(awk '{print $2}' "$run/07_results.txt")"
  i="$(awk -F'\t' '$2 == "ideal" {split($4, a, " "); print a[1]}' "$OUT/runs/$k.tsv")"
  if [ -n "$i" ] && [ -n "$b" ] && [ "$i" = "$((b - 2))" ]; then row "$k" invariant PASSED "ideal = bambu - 2"
  else row "$k" invariant FAILED "bambu ${b:-none}, ideal ${i:-none}: not bambu - 2"; fi
  host "$k" l1 --mem-latency 50ns --runs "$RUNS"
  local log="$OUT/logs/$k.rev.log"
  "$HERE/scripts/polybench_rev.sh" "$k" > "$log" 2>&1 || true
  row "$k" rev "$(status "$log")" "$(cycles "$log")"
  log="$OUT/logs/$k.vanadis.log"
  "$HERE/scripts/polybench_vanadis.sh" "$k" > "$log" 2>&1 || true
  row "$k" vanadis "$(status "$log")" "$(cycles "$log")"
}

# the methodology runs, on gemm (after measure gemm, whose programs they reuse)
gemm_extras() {
  local k=gemm w="$HERE/build/gemm" log
  for lat in 0 1 2 5 10 20; do host gemm "sweep$lat" --ideal-latency "$lat" --runs 1; done
  host gemm nocache --no-cache --mem-latency 50ns --runs 1
  host gemm l1_200MHz --mem-latency 50ns --runs 1 --clock 200MHz
  host gemm l1_readsize1 --mem-latency 50ns --runs "$RUNS" --read-size 1
  log="$OUT/logs/gemm.rev_readsize0.log"
  (cd "$w/rev_run" && sst "$HERE/configs/rev_system.py" -- --exe "$w/driver_rev.exe" --device gemm \
     --model-dir "$w/model" --globals "$w/kernel_globals.mem" --read-size 0) > "$log" 2>&1 || true
  row gemm rev_readsize0 "$(status "$log")" "$(cycles "$log")"
  log="$OUT/logs/gemm.vanadis_readsize0.log"
  (cd "$w/vanadis_run" && rm -f stdout-* stderr-* &&
     sst "$HERE/configs/system.py" -- --exe driver_vanadis.exe --device gemm --model-dir "$w/model" --read-size 0 &&
     cat stdout-*) > "$log" 2>&1 || true
  row gemm vanadis_readsize0 "$(status "$log")" "$(cycles "$log")"
  log="$OUT/logs/gemm.overlap.log"
  "$HERE/scripts/overlap.sh" > "$log" 2>&1 || true
  # the four "alu"/"mem" lines: work alone, kernel alone, sum, overlapped
  grep -E "^(alu|mem)" "$log" | while read -r line; do row gemm overlap "$(status "$log")" "$line"; done
}

echo "results.sh: $KERNELS (RUNS=$RUNS, JOBS=$JOBS) -> $OUT"
for k in $KERNELS; do
  ( measure "$k"; [ "$k" = gemm ] && gemm_extras; echo "  $k done" ) &
  while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do sleep 2; done
done
wait

for k in $KERNELS; do cat "$OUT/runs/$k.tsv"; done > "$OUT/results.tsv"
python3 "$HERE/scripts/results_tables.py" "$OUT/results.tsv" "$OUT/meta.txt" > "$OUT/tables.md"

bad="$(awk -F'\t' '$3 != "PASSED"' "$OUT/results.tsv")"
if [ -n "$bad" ]; then
  echo "results.sh: NOT OK, these did not pass or printed no result (logs in $OUT/logs):" >&2
  echo "$bad" >&2
  exit 1
fi
echo "results.sh: OK, $(wc -l < "$OUT/results.tsv" | tr -d ' ') rows; tables in $OUT/tables.md"
