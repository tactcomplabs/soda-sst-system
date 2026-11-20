#!/bin/bash
# The relocation of a kernel's memory, on gemm (after scripts/gemm_mini.sh has built build/gemm):
#
#   1. Rev core: the stock model relocated to 0x50000000 gives the cycles of the unrelocated run
#   1b. the same relocated above 2 GiB and above 4 GiB
#   2. Rev core, a served range that leaves out the program's arrays: the kernel's run-time check
#      stops the run, naming the address and the arguments
#   3. Rev core, backend of 1 GiB: the kernel's own address (0x40000000) is not backed, so the
#      unrelocated run is stopped by bambu_check, and the run relocated to 0x20000000 passes
#   4. two instances of the model, and two different kernels, on one L1 and memory (host path)
#   5. Rev with a larger memSize and the kernel's memory up to 64 GiB
#   6. Vanadis: the program linked with the kernel's memory at 0x50000000 (sw/link.ld) and the kernel
#      relocated there gives the unrelocated cycles; relocated but not linked there, the static check
#      stops the run
#
#   tests/relocate_test.sh [work_dir]      (default build/gemm)
#
# Every case says what it expects: "pass" (PASSED, and no FAILED or FATAL), or a pattern for the message
# of a run that is meant to be stopped; the no-core comparisons of request counts are cases too. A case whose
# output does not match, or that prints nothing at all, is reported NOT OK (with the end of the run's log where
# there is one), and the script exits 1 after running the rest.
#
# Needs the Rev toolchain and coproc-ext Rev for 1 to 3 and 5 (they are skipped without), riscv64-elf-gcc for 6; 4 needs only the
# kernel's model and bambu's output.

set -e -o pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
WORK="$(cd "${1:-$HERE/build/gemm}" && pwd)"
RUN="$WORK/exp/output/bambu-devpanda-tb/baseline"
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"
mkdir -p "$WORK/relocate" && cd "$WORK/relocate"
[ -f "$WORK/model/kernel_memory.json" ] || "$HERE/scripts/kernel_memory.py" "$RUN" "$WORK/model/kernel_memory.json"

cases=0; failed=0
# check EXPECT OUTPUT LOG: print OUTPUT (the lines picked from the run), then judge it against EXPECT
# ("pass", or a regular expression the output must contain); on NOT OK show the end of LOG (the whole run)
check() {
  local want="$1" out="$2" log="$3" why=""
  cases=$((cases + 1))
  [ -n "$out" ] && printf '%s\n' "$out"
  if [ -z "$out" ]; then
    why="the run printed none of the lines looked for"
  elif [ "$want" = pass ]; then
    grep -q "PASSED" <<< "$out" && ! grep -qE "FAILED|FATAL" <<< "$out" || why="expected PASSED and no FAILED or FATAL"
  else
    grep -qE "$want" <<< "$out" || why="expected /$want/"
  fi
  if [ -n "$why" ]; then
    failed=$((failed + 1))
    echo "NOT OK: $why; the end of $log:"
    tail -5 "$log" 2>/dev/null | cut -c1-200 | sed 's/^/    /'
  fi
}

# rev EXPECT [rev_system.py options]
rev() {
  local want="$1"; shift
  sst "$HERE/configs/rev_system.py" -- --exe "$HERE/sw/rev/gemm.exe" --device gemm --model-dir "$WORK/model" "$@" > rev.log 2>&1 || true
  check "$want" "$(grep -E "bambu_check: the kernel's|bambu_check: warning|per run|PASSED|FAILED|FATAL" rev.log | cut -c1-260 || true)" rev.log
}

if [ -f "$HERE/sw/rev/gemm.exe" ] && [ -f "$HERE/build/elements/libsodarev.dylib" ]; then
  echo "== Rev, gemm unrelocated"; rev pass
  echo "== Rev, gemm relocated to 0x50000000 (same cycles)"; rev pass --heap-target 0x50000000
  echo "== Rev, relocated above 2 GiB and above 4 GiB (memory to 0x1FFFFFFFF)"
  rev pass --mem-end 0x1FFFFFFFF --backend-size 8GiB --heap-target 0x80000000
  rev pass --mem-end 0x1FFFFFFFF --backend-size 8GiB --heap-target 0x100000000
  echo "== Rev with memSize 4 GiB (its stack at 0xFFFFFC00), the kernel's memory at 4 GiB"
  rev pass --mem-size 0x100000000 --mem-end 0x1FFFFFFFF --backend-size 8GiB --heap-target 0x100000000
  echo "== Rev, the kernel's memory at 12 GiB (above 8 GiB), memory to 16 GiB"
  rev pass --mem-end 0x3FFFFFFFF --backend-size 16GiB --heap-target 0x300000000
  echo "== Rev with memSize 64 GiB, the kernel's memory at 64 GiB, memory to 128 GiB"
  rev pass --mem-size 0x1000000000 --mem-end 0x1FFFFFFFFF --backend-size 128GiB --heap-target 0x1000000000
  echo "== Rev, a served range that excludes the program's arrays: the run-time check"
  rev "outside the memory that is served" --valid-range 0x40000000,0x7FFFFFFF
  echo "== Rev, 1 GiB backend: the kernel's own address is not backed"
  rev "bambu_check: the kernel's memory .* is beyond the end of the memory backend" --backend-size 1GiB
  echo "== Rev, 1 GiB backend, relocated to 0x20000000"; rev pass --backend-size 1GiB --heap-target 0x20000000
else
  echo "== Rev: skipped (no sw/rev/gemm.exe or no libsodarev; run scripts/gemm_mini.sh)"
fi

# 6. Vanadis: the program linked with the kernel's memory at the new address (sw/link.ld) and the kernel
# relocated there; without the link the static check stops the run
if command -v riscv64-elf-gcc > /dev/null && [ -f "$HERE/build/elements/libsodakernel.dylib" ]; then
  # vanadis EXPECT [system.py options]: the program's output is in stdout-*, the simulator's in vanadis.log
  vanadis() {
    local want="$1"; shift
    rm -f stdout-* stderr-*
    sst "$HERE/configs/system.py" -- --device gemm --model-dir "$WORK/model" "$@" > vanadis.log 2>&1 || true
    check "$want" "$( (grep -E "bambu_check: |FATAL" vanadis.log | cut -c1-230; cat stdout-* 2>/dev/null | grep -E "per run|wrong|PASSED|FAILED") || true)" vanadis.log
  }
  # multi EXPECT KERNEL...: scripts/polybench_vanadis_multi.sh
  multi() {
    local want="$1"; shift
    RUNS=3 "$HERE/scripts/polybench_vanadis_multi.sh" "$@" > multi.log 2>&1 || true
    check "$want" "$(grep -E "kernel [0-9]|wrong|PASSED|FAILED|FATAL|bambu_check" multi.log || true)" multi.log
  }
  make -C "$HERE/sw" -B gemm RUNS=3 > /dev/null
  make -C "$HERE/sw" -B gemm RUNS=3 KHEAP=0x50000000 OUT=gemm_k50 > /dev/null
  echo "== Vanadis, unrelocated"; vanadis pass --exe "$HERE/sw/gemm"
  echo "== Vanadis, linked at 0x50000000 and relocated there (the same cycles)"
  vanadis pass --exe "$HERE/sw/gemm_k50" --heap-target 0x50000000
  echo "== Vanadis, relocated but not linked there: the static check"
  vanadis "bambu_check: the program .* does not map the kernel's memory" --exe "$HERE/sw/gemm" --heap-target 0x50000000
  echo "== Vanadis, two gemm kernels on custom-0 and custom-1, the second moved to 0x50000000 (gemm2.c, KHEAP1)"
  make -C "$HERE/sw" -B gemm2 RUNS=3 > /dev/null
  vanadis pass --exe "$HERE/sw/gemm2" --kernel gemm:"$WORK/model":0x50000000
  if [ -f "$HERE/build/atax/model/build/libverilatorsstataxDirect.dylib" ] && [ -f "$HERE/build/gesummv/model/build/libverilatorsstgesummvDirect.dylib" ]; then
    echo "== Vanadis, two different kernels (atax, gesummv) at once, the second at 0x50000000 (drivern.c)"
    multi pass atax gesummv
  fi
  if [ -f "$HERE/build/atax/model/build/libverilatorsstataxDirect.dylib" ] && [ -f "$HERE/build/gesummv/model/build/libverilatorsstgesummvDirect.dylib" ] &&
     [ -f "$HERE/build/bicg/model/build/libverilatorsstbicgDirect.dylib" ]; then
    echo "== Vanadis, three different kernels (atax, gesummv, bicg) at once, units 0 to 2"
    multi pass atax gesummv bicg
  fi
  echo "== Vanadis, two kernels given the same memory: the static check"
  vanadis "bambu_check: kernels 0 and 1 overlap" --exe "$HERE/sw/gemm2" --kernel gemm:"$WORK/model"
  rm -f "$HERE/sw/gemm_k50"
else
  echo "== Vanadis: skipped (no riscv64-elf-gcc or no SST elements)"
fi

# 4. Two instances of one model only work if the model's VPI accesses go to the right instance (a
# verilator-sst model that sets Verilated::threadContextp before them: docs/Addressing.md). Without
# that both engines drive one model, and each instance's request counts differ from a single run's:
# so compare them, not just PASSED.
echo "== one instance, for the request counts"
single=$(sst "$HERE/configs/kernel.py" -- --device gemm --run-dir "$RUN" --model-dir "$WORK/model" 2>&1 |
         grep -E "BambuKernelHost: PASSED" | sed -E 's/.*cycles, ([0-9]+) reads, ([0-9]+) writes.*/\1 reads \2 writes/' || true)
echo "$single"
if [ -z "$single" ]; then
  echo "NOT OK: the single run did not pass, so there are no request counts to compare with"; failed=$((failed + 1))
fi
cases=$((cases + 1))
# two different kernels on the host path: each instance must show the request counts of its kernel's single run
if [ -d "$HERE/build/atax/model" ] && [ -d "$HERE/build/gesummv/model" ]; then
  echo "== two different kernels (atax, gesummv) on one L1 and memory (host path)"
  single() { sst "$HERE/configs/kernel.py" -- --device "$1" --run-dir "$HERE/build/$1/exp/output/bambu-devpanda-tb/baseline" \
               --model-dir "$HERE/build/$1/model" 2>&1 | grep "BambuKernelHost: PASSED" |
               sed -E 's/.*cycles, ([0-9]+) reads, ([0-9]+) writes.*/\1 reads \2 writes/' || true; }
  sa=$(single atax); sg=$(single gesummv)
  sst "$HERE/configs/kernel_pair.py" -- --device atax --run-dir "$HERE/build/atax/exp/output/bambu-devpanda-tb/baseline" \
      --model-dir "$HERE/build/atax/model" --device1 gesummv \
      --run-dir1 "$HERE/build/gesummv/exp/output/bambu-devpanda-tb/baseline" --model-dir1 "$HERE/build/gesummv/model" 2>&1 |
    grep -E "BambuKernelHost: (PASSED|FAILED)|bambu_check|FATAL" | tee pair2.log | cut -c1-150 || true
  sed -E 's/.*cycles, ([0-9]+) reads, ([0-9]+) writes.*/\1 reads \2 writes/' pair2.log > pair2.counts
  cases=$((cases + 1))
  if [ -n "$sa" ] && [ -n "$sg" ] && grep -qx "$sa" pair2.counts && grep -qx "$sg" pair2.counts && [ "$(grep -c PASSED pair2.log)" = 2 ]; then
    echo "OK: both kernels passed with the request counts of their single runs ($sa; $sg)"
  else
    echo "NOT OK: the two kernels differ from their single runs (or a run printed nothing)"; failed=$((failed + 1))
  fi
fi

echo "== two instances at 0x40000000 and 0x50000000 on one L1 and memory"
sst "$HERE/configs/kernel_pair.py" -- --device gemm --run-dir "$RUN" --model-dir "$WORK/model" 2>&1 > pair.log || true
grep -E "bambu_check|PASSED|FAILED|FATAL|Simulation is complete" pair.log | cut -c1-150 || true
cases=$((cases + 1))
bad=$(grep -E "BambuKernelHost: (PASSED|FAILED)" pair.log | sed -E 's/.*cycles, ([0-9]+) reads, ([0-9]+) writes.*/\1 reads \2 writes/' | grep -vc "^$single$" || true)
if [ "$(grep -cE 'BambuKernelHost: PASSED' pair.log)" = 2 ] && [ "$bad" = 0 ]; then
  echo "OK: both instances passed with the request counts of a single run"
else
  echo "NOT OK: the instances differ from a single run (or failed): the model's VPI accesses may not be per instance"
  failed=$((failed + 1))
fi

if [ "$failed" -gt 0 ]; then
  echo "NOT OK: $failed of $cases cases (see NOT OK above)" >&2
  exit 1
fi
echo "OK: all $cases cases as expected"
