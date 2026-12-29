#!/bin/bash
# Regenerate every number of docs/Results.md, with the commands the docs give, and record how.
#
#   scripts/results.sh [kernel ...]      (default: the 13 PolyBench kernels)
#   scripts/results.sh tflite            the TFLite models: anomaly_detection, keyword_spotting, visual_wake_words
#   scripts/results.sh streams [model]   MLPerf Tiny streams (default anomaly_detection) on 1, 2 and 4 Vanadis
#                                        cores, a copy of the program and the kernel on each; and on 1 and 4 with
#                                        256-way L2s
#
# streams runs its simulations at once, each with a thread per core, one inference each: RUNS and JOBS do not
# apply. All five take 12 threads; for anomaly_detection about 3 hours, for keyword_spotting, whose kernel runs
# 12 times as long, 1:16 4:16 4:256 alone take about 3 days. STREAM_SETUPS picks them, as cores:ways (default
# "1:16 2:16 4:16 1:256 4:256"); "1:16 4:16 4:256" leaves out the two that matched 1:16 for anomaly_detection.
# It shows what the cores cost each other, and with the 256-way L2s what is left once page placement cannot
# crowd an L2's sets (configs/README.md, "Kernels on every core"). It writes build/results-streams/<model>/.
#   RUNS   kernel runs back to back in each run (default 3, or 1 for tflite; the first has cold caches)
#   MAX_CYCLES  the kernel's cycle limit in every run (default the configurations' 200 million, or 1 billion
#          for tflite and streams: visual_wake_words takes more than 200 million on a core)
#   JOBS   simulations at once (default 4, or 3 for tflite). A kernel's no-core runs and its core runs are
#          two jobs, each one run after another; the core runs share the kernel's work directory.
#   FRESH  1: first rebuild each kernel from its framework, one at a time (the builds share
#          build/elements), moving the old work directory to build/_previous/. A PolyBench kernel is rebuilt
#          from PyTorch with scripts/polybench_host.sh (its soda-benchmarks experiment, build/sb/<kernel>,
#          moves too); a TFLite model with `make -B model` in soda-benchmarks' models/tflite/<kernel> (needs
#          TensorFlow's Python first on PATH), then scripts/prepare_kernel.sh. Use it for numbers to publish,
#          so none rests on an older build or an older soda-benchmarks.
#   RESUME 1: keep the output directory and rerun only the jobs with a row that did not pass (or no rows),
#          then remake results.tsv and tables.md from every job's rows. For a long run that stopped, or failed
#          on one setup, after the cause is fixed. meta.txt keeps the first run's provenance and gains a line
#          naming the jobs rerun, with the commit and settings they ran with. Not with FRESH or streams.
#
# Without FRESH, a TFLite model is prepared first (scripts/prepare_kernel.sh, which rebuilds its element
# only when model.json is newer), from soda-benchmarks' models/tflite/<kernel>/output/bambu-devpanda-tb/baseline.
#
# For each kernel: bambu's own testbench cycles, the check of bambu's native run against its framework, and
# SST on the no-core path (ideal memory, and behind a 16 KiB L1 with 50 ns memory), on a Rev core
# (scripts/polybench_rev.sh) and on a Vanadis core (scripts/polybench_vanadis.sh). For gemm also the
# methodology runs: the extra-latency sweep on ideal memory, no cache, read width 0 on both cores, the
# kernel at 200 MHz, and the core working while the kernel runs (scripts/overlap.sh).
#
# Needs each kernel built first (scripts/polybench_host.sh <kernel>); the Rev rows need Rev and its
# compiler, the Vanadis rows riscv64-elf-gcc. Writes build/results/, or build/results-tflite/ for tflite
# (replacing what is there, unless RESUME):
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
TFLITE="anomaly_detection keyword_spotting visual_wake_words"
SB="$SODA_ROOT/soda-benchmarks"
OUT="$HERE/build/results"
STREAMS=0
if [ "$*" = tflite ]; then
  KERNELS="$TFLITE"; OUT="$HERE/build/results-tflite"; RUNS="${RUNS:-1}"; JOBS="${JOBS:-3}"
  MAX_CYCLES="${MAX_CYCLES:-1000000000}"
elif [ "${1:-}" = streams ]; then
  [ "$#" -le 2 ] || { echo "Usage: results.sh streams [model]" >&2; exit 1; }
  KERNELS="${2:-anomaly_detection}"; OUT="$HERE/build/results-streams/$KERNELS"; RUNS=1; STREAMS=1
  STREAM_SETUPS="${STREAM_SETUPS:-1:16 2:16 4:16 1:256 4:256}"
  MAX_CYCLES="${MAX_CYCLES:-1000000000}"
elif [ "$#" -gt 0 ]; then KERNELS="$*"; else
  KERNELS="atax bicg doitgen gemm gemver gesummv mvt symm syr2k syrk threemm trmm twomm"
fi
RUNS="${RUNS:-3}"
JOBS="${JOBS:-4}"
export RUNS
[ -n "${MAX_CYCLES:-}" ] && export MAX_CYCLES
is_tflite() { case " $TFLITE " in *" $1 "*) return 0 ;; esac; return 1; }
RESUME="${RESUME:-0}"
if [ "$RESUME" = 1 ]; then
  [ "$STREAMS" = 1 ] && { echo "results.sh: RESUME does not cover streams; STREAM_SETUPS picks the setups to run" >&2; exit 1; }
  [ "${FRESH:-0}" = 1 ] && { echo "results.sh: RESUME and FRESH do not go together" >&2; exit 1; }
  [ -f "$OUT/meta.txt" ] || { echo "results.sh: nothing to resume in $OUT" >&2; exit 1; }
else
  rm -rf "$OUT"
fi
mkdir -p "$OUT/logs" "$OUT/runs"
# done JOBFILE: the job has rows and every one passed (RESUME keeps it)
done_job() { [ "$RESUME" = 1 ] && [ -s "$1" ] && ! awk -F'\t' '$3 != "PASSED" {bad = 1} END {exit !bad}' "$1"; }

if [ "${FRESH:-0}" = 1 ]; then
  mkdir -p "$HERE/build/_previous"
  for k in $KERNELS; do
    echo "results.sh: rebuilding $k from its framework"
    for d in "$k" "sb/$k"; do   # the work directory and soda-benchmarks' experiment
      if [ -d "$HERE/build/$d" ]; then
        rm -rf "$HERE/build/_previous/$d"; mkdir -p "$(dirname "$HERE/build/_previous/$d")"
        mv "$HERE/build/$d" "$HERE/build/_previous/$d"
      fi
    done
    if is_tflite "$k"; then
      { make -B -C "$SB/models/tflite/$k" model &&
        "$HERE/scripts/prepare_kernel.sh" "$SB/models/tflite/$k/output/bambu-devpanda-tb/baseline"; }
    else
      "$HERE/scripts/polybench_host.sh" "$k"
    fi > "$OUT/logs/$k.build.log" 2>&1 ||
      { echo "results.sh: building $k failed: $OUT/logs/$k.build.log" >&2; exit 1; }
  done
else
  for k in $KERNELS; do
    is_tflite "$k" || continue
    "$HERE/scripts/prepare_kernel.sh" "$SB/models/tflite/$k/output/bambu-devpanda-tb/baseline" > "$OUT/logs/$k.build.log" 2>&1 ||
      { echo "results.sh: preparing $k failed: $OUT/logs/$k.build.log" >&2; exit 1; }
  done
fi
for k in $KERNELS; do
  [ -f "$HERE/build/$k/element/build/libverilatorsst${k}Direct.dylib" ] ||
    { echo "results.sh: $k is not built: scripts/polybench_host.sh $k (or prepare_kernel.sh)" >&2; exit 1; }
done

commit_line() { echo "$(git -C "$HERE" rev-parse --short HEAD)$( [ -n "$(git -C "$HERE" status --porcelain --untracked-files=no)" ] && echo ' (with uncommitted changes)')"; }
if [ "$RESUME" = 1 ]; then
  rerun=""
  for k in $KERNELS; do
    done_job "$OUT/runs/$k.host.tsv" || rerun="$rerun $k:no-core"
    done_job "$OUT/runs/$k.cores.tsv" || rerun="$rerun $k:cores"
  done
  [ -n "$rerun" ] || { echo "results.sh: every job in $OUT passed; nothing to resume" >&2; exit 0; }
  echo "resumed: $(date '+%Y-%m-%d %H:%M %Z'), rerun:$rerun; commit $(commit_line), verilator-sst $(git -C "$SODA_ROOT/verilator-sst" rev-parse --short HEAD 2>/dev/null || echo unknown), RUNS $RUNS, MAX_CYCLES ${MAX_CYCLES:-default}" >> "$OUT/meta.txt"
else
{
  echo "commit: $(git -C "$HERE" rev-parse --short HEAD)$( [ -n "$(git -C "$HERE" status --porcelain --untracked-files=no)" ] && echo ' (with uncommitted changes)')"
  echo "date: $(date '+%Y-%m-%d %H:%M %Z')"
  echo "sst: $(sst --version 2>&1 | head -1)"
  echo "verilator: $(verilator --version 2>&1 | head -1)"
  echo "host: $(uname -sm)"
  echo "RUNS: $RUNS"
  if [ "$STREAMS" = 1 ]; then echo "stream setups (cores:L2 ways): $STREAM_SETUPS"; fi
  echo "MAX_CYCLES: ${MAX_CYCLES:-default (200 million)}"
  echo "kernels: $KERNELS"
  echo "kernels rebuilt from their framework for this run: $( [ "${FRESH:-0}" = 1 ] && echo yes || echo no)"
  sbr="$SB"
  echo "soda-benchmarks: $(git -C "$sbr" rev-parse --short HEAD 2>/dev/null || echo unknown)$( [ -n "$(git -C "$sbr" status --porcelain --untracked-files=no 2>/dev/null)" ] && echo ' (with uncommitted changes)')"
  echo "soda-opt: $(git -C "$SODA_ROOT/soda-opt" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  echo "verilator-sst: $(git -C "$SODA_ROOT/verilator-sst" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  echo "bambu: $( (bambu --version 2>&1 || true) | sed -n 's/^Version: //p' | head -1)"
  tm="${TORCH_MLIR_DIR:-$SODA_ROOT/torch-mlir}"
  echo "torch-mlir: $(git -C "$tm/torch-mlir" rev-parse --short HEAD 2>/dev/null || git -C "$tm" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  echo "rev: $(git -C "$REV_SRC" rev-parse --short HEAD 2>/dev/null || echo unknown) ($(git -C "$REV_SRC" rev-parse --abbrev-ref HEAD 2>/dev/null))"
} > "$OUT/meta.txt"
fi

# row KERNEL SETUP STATUS VALUES...: one line of results.tsv, into $ROWS (a file per job, joined at the end)
row() { local k="$1"; shift; printf '%s' "$k" >> "$ROWS"; printf '\t%s' "$@" >> "$ROWS"; echo >> "$ROWS"; }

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
  local log="$OUT/logs/$k.$name.log" model="$HERE/build/$k/model_dir"
  mkdir -p "$OUT/runs/$k.$name"
  (cd "$OUT/runs/$k.$name" &&
    sst "$HERE/configs/kernel.py" -- --device "$k" --model "$model" --element-dir "$HERE/build/$k/element" ${MAX_CYCLES:+--max-cycles "$MAX_CYCLES"} "$@") > "$log" 2>&1 || true
  local rw
  rw="$(grep -E "PASSED: [0-9]+ kernel cycles" "$log" | head -1 | sed -E 's/.*cycles, ([0-9]+) reads, ([0-9]+) writes.*/\1 \2/')"
  row "$k" "$name" "$(status "$log")" "$(cycles "$log")" "${rw:-}"
}

# the kernel's no-core runs (one job)
measure_host() {
  local k="$1" model="$HERE/build/$1/model_dir"
  row "$k" bambu PASSED "$(awk '{print $2}' "$model/07_results.txt")"
  # the model source's check against its framework, as model.json records it (scripts/model.py refuses a
  # failed one): "largest_error tolerance", then "framework tolerance_abs largest_abs_error" (0 0 if none)
  local glog="$OUT/logs/$k.golden.log"
  python3 "$HERE/scripts/model.py" "$model" > "$glog" 2>&1 || true
  local gs=FAILED; grep -q "reference passed" "$glog" && gs=PASSED
  local ref
  ref="$(python3 -c 'import json, sys; r = json.load(open(sys.argv[1]))["reference"]
print("%.3g %g\t%s %g %.3g" % (r["largest_error"], r["tolerance"], r["kind"], r.get("tolerance_abs", 0),
                               r.get("largest_abs_error", 0)))' "$model/model.json" 2>> "$glog" || true)"
  local tab=$'\t'
  row "$k" golden "$gs" "${ref%%"$tab"*}" "${ref#*"$tab"}"
  host "$k" ideal --ideal-latency 0 --runs "$RUNS"
  # the engine's key invariant: on ideal memory the kernel takes bambu's own testbench cycles less the 2 of the
  # reset/start handshake (docs/Results.md); any other number means the engine's timing changed
  local b i
  b="$(awk '{print $2}' "$model/07_results.txt")"
  i="$(awk -F'\t' '$2 == "ideal" {split($4, a, " "); print a[1]}' "$ROWS")"
  if [ -n "$i" ] && [ -n "$b" ] && [ "$i" = "$((b - 2))" ]; then row "$k" invariant PASSED "ideal = bambu - 2"
  else row "$k" invariant FAILED "bambu ${b:-none}, ideal ${i:-none}: not bambu - 2"; fi
  host "$k" l1 --mem-latency 50ns --runs "$RUNS"
}

# the kernel's core runs (one job: both build their programs in the kernel's work directory)
measure_cores() {
  local k="$1"
  local log="$OUT/logs/$k.rev.log"
  "$HERE/scripts/polybench_rev.sh" "$k" > "$log" 2>&1 || true
  row "$k" rev "$(status "$log")" "$(cycles "$log")"
  log="$OUT/logs/$k.vanadis.log"
  "$HERE/scripts/polybench_vanadis.sh" "$k" > "$log" 2>&1 || true
  row "$k" vanadis "$(status "$log")" "$(cycles "$log")"
}

# the methodology runs, on gemm (after gemm's core runs, whose programs they reuse)
gemm_extras() {
  local k=gemm w="$HERE/build/gemm" log
  for lat in 0 1 2 5 10 20; do host gemm "sweep$lat" --ideal-latency "$lat" --runs 1; done
  host gemm nocache --no-cache --mem-latency 50ns --runs 1
  host gemm l1_200MHz --mem-latency 50ns --runs 1 --clock 200MHz
  host gemm l1_readsize1 --mem-latency 50ns --runs "$RUNS" --read-size 1
  log="$OUT/logs/gemm.rev_readsize0.log"
  (cd "$w/rev_run" && sst "$HERE/configs/rev_system.py" -- --exe "$w/driver_rev.exe" --device gemm \
     --element-dir "$w/element" --globals "$w/kernel_globals.mem" --read-size 0) > "$log" 2>&1 || true
  row gemm rev_readsize0 "$(status "$log")" "$(cycles "$log")"
  log="$OUT/logs/gemm.vanadis_readsize0.log"
  (cd "$w/vanadis_run" && rm -f stdout-* stderr-* &&
     sst "$HERE/configs/system.py" -- --exe driver_vanadis.exe --device gemm --element-dir "$w/element" --read-size 0 &&
     cat stdout-*) > "$log" 2>&1 || true
  row gemm vanadis_readsize0 "$(status "$log")" "$(cycles "$log")"
  log="$OUT/logs/gemm.overlap.log"
  "$HERE/scripts/overlap.sh" > "$log" 2>&1 || true
  # the four "alu"/"mem" lines: work alone, kernel alone, sum, overlapped
  grep -E "^(alu|mem)" "$log" | while read -r line; do row gemm overlap "$(status "$log")" "$line"; done
}

# one stream run: CORES cores with WAYS-way L2s, in a work directory of its own (the runs go at once). The row's
# values: each core's kernel cycles (cpu0 first), the simulated time, each core's L2 misses, and the kernels'
# span in ns, from the first kernel's start to the last one's end (the program's setup left out).
measure_streams() {
  local k="$1" c="$2" ways="$3" setup="streams$2"
  [ "$ways" = 16 ] || setup="${setup}_l2ways$ways"
  local w="$HERE/build/$k/$setup" log="$OUT/logs/$k.$setup.log"
  mkdir -p "$w"; ln -sfn ../element "$w/element"; ln -sfn ../model_dir "$w/model_dir"
  CORES="$c" THREADS="$c" L2_WAYS="$ways" "$HERE/scripts/polybench_vanadis.sh" "$k" "$w" > "$log" 2>&1 || true
  local cores="" cyc="" miss="" t
  [ -f "$w/vanadis_run/stats.csv" ] && cores="$(python3 "$HERE/scripts/core_cycles.py" "$w/vanadis_run/stats.csv")"
  cyc="$(sed -E 's/.* runs, ([0-9]+) kernel cycles.*/\1/' <<< "$cores" | paste -sd ' ' -)"
  miss="$(sed -E 's/.*, ([0-9]+) L2 misses$/\1/' <<< "$cores" | paste -sd ' ' -)"
  t="$(grep -E "Simulation is complete" "$log" | tail -1 | sed 's/.*simulated time: *//')"
  span="$(sed -nE 's/.*kernel finished .* from ([0-9]+) ns to ([0-9]+) ns$/\1 \2/p' "$log" |
    awk 'NR == 1 || $1 < a { a = $1 } NR == 1 || $2 > b { b = $2 } END { if (NR) print b - a }')"
  ROWS="$OUT/runs/$k.$setup.tsv" row "$k" "$setup" "$(status "$log")" "$cyc" "$t" "$miss" "$span"
}

if [ "$STREAMS" = 1 ]; then
  echo "results.sh: streams of $KERNELS, cores:L2 ways $STREAM_SETUPS -> $OUT"
  for cw in $STREAM_SETUPS; do
    ( measure_streams "$KERNELS" "${cw%:*}" "${cw#*:}"; echo "  ${cw%:*} cores, ${cw#*:}-way L2s: done" ) &
  done
  wait
  for cw in $STREAM_SETUPS; do
    s="streams${cw%:*}"; [ "${cw#*:}" = 16 ] || s="${s}_l2ways${cw#*:}"
    cat "$OUT/runs/$KERNELS.$s.tsv"
  done > "$OUT/results.tsv"
  python3 "$HERE/scripts/results_tables.py" "$OUT/results.tsv" "$OUT/meta.txt" > "$OUT/tables.md"
  bad="$(awk -F'\t' '$3 != "PASSED"' "$OUT/results.tsv")"
  if [ -n "$bad" ]; then
    echo "results.sh: NOT OK, these did not pass or printed no result (logs in $OUT/logs):" >&2
    echo "$bad" >&2
    exit 1
  fi
  echo "results.sh: OK, $(wc -l < "$OUT/results.tsv" | tr -d ' ') rows; tables in $OUT/tables.md"
  exit 0
fi

echo "results.sh: $KERNELS (RUNS=$RUNS, JOBS=$JOBS) -> $OUT"
for k in $KERNELS; do
  if ! done_job "$OUT/runs/$k.host.tsv"; then
    rm -f "$OUT/runs/$k.host.tsv"
    ( ROWS="$OUT/runs/$k.host.tsv"; measure_host "$k"; echo "  $k: no core done" ) &
    while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do sleep 2; done
  fi
  if ! done_job "$OUT/runs/$k.cores.tsv"; then
    rm -f "$OUT/runs/$k.cores.tsv"
    ( ROWS="$OUT/runs/$k.cores.tsv"; measure_cores "$k"; [ "$k" = gemm ] && gemm_extras; echo "  $k: cores done" ) &
    while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do sleep 2; done
  fi
done
wait

for k in $KERNELS; do cat "$OUT/runs/$k.host.tsv" "$OUT/runs/$k.cores.tsv"; done > "$OUT/results.tsv"
python3 "$HERE/scripts/results_tables.py" "$OUT/results.tsv" "$OUT/meta.txt" > "$OUT/tables.md"

bad="$(awk -F'\t' '$3 != "PASSED"' "$OUT/results.tsv")"
if [ -n "$bad" ]; then
  echo "results.sh: NOT OK, these did not pass or printed no result (logs in $OUT/logs):" >&2
  echo "$bad" >&2
  exit 1
fi
echo "results.sh: OK, $(wc -l < "$OUT/results.tsv" | tr -d ' ') rows; tables in $OUT/tables.md"
