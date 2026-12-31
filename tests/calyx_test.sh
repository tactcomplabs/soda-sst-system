#!/bin/bash
# Calyx kernels without a core and on a Rev core (docs/HLSGenerators.md, "Running a Calyx kernel"), from source each time:
#
#   dot    Calyx's own test seq-mem-dot-product, one write: behind an L1 and with no cache
#   gemm   examples/calyx_gemm, 30500 reads and 500 writes, checked against Python: the same two
#   systolic  examples/calyx_systolic, Calyx's 8 x 8 systolic array behind 16 loading lanes: the same two, and an L1
#          that takes one request a cycle; wide, the same array with 512-bit loads and 256-bit stores; widec, wide that also adds 2 * C; brows, widec
#          that loads B by rows and multiplies the product by 3; small, a 2 x 2 array that adds 2 * C. Skipped without a Python that has numpy (Calyx's generator needs it)
#   and gemm with one expected value changed, which has to be reported as FAILED
#   rev    gemm as a Rev core's coprocessor (examples/calyx_gemm/gemm_rev.c), three runs on data the program writes,
#          checked on the core; a wrong result has to be FAILED, and a bad pointer has to stop the run with its
#          address. The systolic array too (examples/calyx_systolic/systolic_rev.c), and the
#          whole gemm done on it in tiles (gemm_tiled_rev.c): both widths, widec, widec reading A in place, brows, small, and a wrong result. Skipped without Rev (REV_SRC's sodarev library, RVCC)
#
#   tests/calyx_test.sh        run it after changing CalyxKernelEngine or its owners, KernelRevCoProc,
#                              build_calyx_kernel.sh, gen_calyx_api.py, calyx_kernel.py, or the version of Calyx or verilator-sst
#
#   CALYX_LIB  the Calyx checkout (default: calyx beside this repository)
#   CALYX      its compiler (default: $CALYX_LIB/target/release/calyx)
#   NUMPY_PYTHON  a Python with numpy (default: python3 if it has it, else torch-mlir's)
#
# The cycle counts are compared too when the checkout is at the commit they were recorded with: another version of
# Calyx may schedule a kernel differently. Prints a line per case, exits 1 if any is NOT OK. Works in build/calyx-test/.

set -e -o pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
RECORDED=e1bca4b
export CALYX_LIB="${CALYX_LIB:-$SODA_ROOT/calyx}"
export CALYX="${CALYX:-$CALYX_LIB/target/release/calyx}"
if [ ! -x "$CALYX" ]; then
  echo "calyx_test.sh: no Calyx compiler at $CALYX. With a Rust toolchain (rustup):" >&2
  echo "  git clone https://github.com/calyxir/calyx.git $CALYX_LIB && cd $CALYX_LIB && git checkout $RECORDED && cargo build --release -p calyx" >&2
  exit 1
fi
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

W="$HERE/build/calyx-test"
rm -rf "$W"; mkdir -p "$W/kernels"
{ cmake -S "$HERE" -B "$HERE/build/elements" -DVERILATOR_SST_SRC="$SODA_ROOT/verilator-sst" &&
  cmake --build "$HERE/build/elements"; } > "$W/elements.build.log" 2>&1 ||
  { echo "calyx_test.sh: building the SST elements failed: $W/elements.build.log" >&2; exit 1; }
cp "$CALYX_LIB/tests/correctness/seq-mem-dot-product.futil" "$W/kernels/dot.futil"
cp "$CALYX_LIB/tests/correctness/seq-mem-dot-product.futil.data" "$W/kernels/dot.futil.data"
cp "$CALYX_LIB/tests/correctness/seq-mem-dot-product.expect" "$W/kernels/dot.expect"
python3 "$HERE/examples/calyx_gemm/gen_gemm.py" "$W/kernels" > /dev/null
python3 - "$W/kernels" <<'PY'
import json, sys
d = json.load(open(sys.argv[1] + "/gemm.expect"))
d["out"][-1] += 1
json.dump(d, open(sys.argv[1] + "/wrong.expect", "w"))
PY
kernels="dot gemm"
if [ -z "${NUMPY_PYTHON:-}" ]; then
  for NUMPY_PYTHON in python3 "${TORCH_MLIR_DIR:-$SODA_ROOT/torch-mlir}/venv/bin/python" ""; do
    [ -z "$NUMPY_PYTHON" ] || ! "$NUMPY_PYTHON" -c 'import numpy' 2> /dev/null || break
  done
fi
if [ -n "$NUMPY_PYTHON" ]; then
  "$NUMPY_PYTHON" "$HERE/examples/calyx_systolic/gen_systolic.py" "$W/kernels" > /dev/null
  "$NUMPY_PYTHON" "$HERE/examples/calyx_systolic/gen_systolic.py" "$W/kernels/w" --load 512 --store 256 > /dev/null
  "$NUMPY_PYTHON" "$HERE/examples/calyx_systolic/gen_systolic.py" "$W/kernels/c" --load 512 --store 256 --beta 2 > /dev/null
  "$NUMPY_PYTHON" "$HERE/examples/calyx_systolic/gen_systolic.py" "$W/kernels/b" --load 512 --store 256 --alpha 3 --beta 2 \
    --b-rows > /dev/null
  "$NUMPY_PYTHON" "$HERE/examples/calyx_systolic/gen_systolic.py" "$W/kernels/s" --rows 2 --cols 2 --beta 2 > /dev/null
  for f in futil futil.data expect; do
    mv "$W/kernels/w/systolic.$f" "$W/kernels/wide.$f"; mv "$W/kernels/c/systolic.$f" "$W/kernels/widec.$f"
    mv "$W/kernels/b/systolic.$f" "$W/kernels/brows.$f"; mv "$W/kernels/s/systolic.$f" "$W/kernels/small.$f"
  done
  kernels="$kernels systolic wide widec brows small"
fi
pids=()
for k in $kernels; do
  "$HERE/scripts/build_calyx_kernel.sh" "$W/kernels/$k.futil" "calyx$k" "$W/$k" > "$W/$k.build.log" 2>&1 &
  pids+=($!)
done
for k in $kernels; do
  wait "${pids[0]}" || { echo "calyx_test.sh: building $k failed: $W/$k.build.log, $W/$k/build.log" >&2; exit 1; }
  pids=("${pids[@]:1}")
done

at="$(git -C "$CALYX_LIB" rev-parse HEAD 2>/dev/null || true)"
case "$at" in "$RECORDED"*) timed=1 ;; *) timed=0; echo "calyx_test.sh: Calyx is at ${at:-an unknown commit}, not $RECORDED: cycle counts are shown, not checked" ;; esac

# run CASE KERNEL EXPECT ARGS...: a directory of its own, since calyx_kernel.py writes its memory images there
run() {
  local case="$1" k="$2" expect="$3"; shift 3
  mkdir -p "$W/$case"; ln -sfn "../$k/build" "$W/$case/build"
  sst "$HERE/configs/calyx_kernel.py" -- --device "calyx$k" --element-dir "$W/$case" --data "$W/kernels/$k.futil.data" \
    --expect "$W/kernels/$expect.expect" "$@" > "$W/$case.log" 2>&1 || true
}
run dot_l1 dot dot &
run dot_nocache dot dot --no-cache &
run gemm_l1 gemm gemm &
run gemm_nocache gemm gemm --no-cache &
run gemm_wrong gemm wrong &
if [ -n "$NUMPY_PYTHON" ]; then
  run systolic_l1 systolic systolic &
  run systolic_l1_one systolic systolic --l1-requests=1 &
  run systolic_nocache systolic systolic --no-cache &
  run wide_l1 wide wide &
  run wide_nocache wide wide --no-cache &
  run widec_l1 widec widec &
  run brows_l1 brows brows &
  run small_l1 small small &
fi

# The programs for Rev run from a path of a fixed length. Rev puts the path on the program's stack, so its length moves
# the stack to other cache lines, which can change a count by a cycle or by a whole miss.
EXE="$(mktemp -d /tmp/calyx.XXXXXX)"
trap 'rm -rf "$EXE"' EXIT

# rev CASE DEFINES...: gemm_rev.c built with DEFINES, on a Rev core
rev() {
  local case="$1"; shift
  mkdir -p "$W/$case"
  "$RVCC" -march=rv64gc -static -O1 -I"$W/gemm" -I"$HERE/sw/rev" -I"$REV_SRC/common/syscalls" \
    '-DKERNEL_H="calyxgemm_kernel.h"' -DKERNEL_RUN=calyxgemm_run "$@" \
    -o "$EXE/$case" "$HERE/examples/calyx_gemm/gemm_rev.c" > "$W/$case.log" 2>&1 || return 0
  (cd "$W/$case" && sst "$HERE/configs/rev_system.py" -- --calyx --exe "$EXE/$case" --device calyxgemm \
    --element-dir "$W/gemm") >> "$W/$case.log" 2>&1 || true
}
# rev_array CASE PROGRAM KERNEL DEFINES...: the same for the programs of the array, which read the core's cycle counter
rev_array() {
  local case="$1" program="$2" k="$3"; shift 3
  mkdir -p "$W/$case"
  "$RVCC" -march=rv64gc -static -O1 -I"$HERE/sw/rev" -I"$REV_SRC/common/syscalls" "$@" \
    -o "$EXE/$case" "$HERE/examples/calyx_systolic/$program.c" > "$W/$case.log" 2>&1 || return 0
  (cd "$W/$case" && sst "$HERE/configs/rev_system.py" -- --calyx --machine RV64GC_Zicntr_Xcoproc --exe "$EXE/$case" \
    --device "calyx$k" --element-dir "$W/$k") >> "$W/$case.log" 2>&1 || true
}
have_rev=0
if [ -f "$HERE/build/elements/libsodarev.dylib" ] && [ -x "$RVCC" ]; then
  have_rev=1
  rev rev_gemm &
  rev rev_wrong -DCORRUPT &
  rev rev_badptr -DBAD_POINTER &
  if [ -n "$NUMPY_PYTHON" ]; then
    rev_array rev_systolic systolic_rev systolic &
    rev_array rev_wide systolic_rev wide &
    rev_array rev_systolic_wrong systolic_rev systolic -DCORRUPT &
    rev_array rev_tiled gemm_tiled_rev systolic &
    rev_array rev_tiled_wide gemm_tiled_rev wide &
    rev_array rev_tiled_widec gemm_tiled_rev widec -DKERNEL_ADDS_C &
    rev_array rev_tiled_inplace gemm_tiled_rev widec -DKERNEL_ADDS_C -DA_IN_PLACE &
    rev_array rev_tiled_b_rows gemm_tiled_rev brows -DKERNEL_ADDS_C -DA_IN_PLACE -DB_BY_ROWS &
    rev_array rev_tiled_small gemm_tiled_rev small -DROWS=2 -DCOLS=2 -DDEPTH=32 -DKERNEL_ADDS_C -DA_IN_PLACE &
    rev_array rev_tiled_wrong gemm_tiled_rev systolic -DCORRUPT &
  fi
fi
wait

failed=0
# check CASE STATUS CYCLES
check() {
  local line cycles
  line="$(grep -E "CalyxKernelHost: (PASSED|FAILED)|FATAL" "$W/$1.log" | head -1 || true)"
  cycles="$(sed -nE 's/.*: ([0-9]+) kernel cycles.*/\1/p' <<< "$line")"
  if ! grep -q "CalyxKernelHost: $2" <<< "$line"; then
    echo "NOT OK $1: expected $2, got: ${line:-nothing} ($W/$1.log)"; failed=$((failed + 1))
  elif [ "$timed" = 1 ] && [ "$cycles" != "$3" ]; then
    echo "NOT OK $1: $cycles kernel cycles, recorded $3"; failed=$((failed + 1))
  else
    echo "ok $1: ${line#*Host: }"
  fi
}
check dot_l1 PASSED 299
check dot_nocache PASSED 688
check gemm_l1 PASSED 234044
check gemm_nocache PASSED 1006164
check gemm_wrong FAILED 234044
if [ -n "$NUMPY_PYTHON" ]; then
  check systolic_l1 PASSED 712
  check systolic_l1_one PASSED 898
  check systolic_nocache PASSED 2410
  check wide_l1 PASSED 338
  check wide_nocache PASSED 260
  check widec_l1 PASSED 344
  check brows_l1 PASSED 367
  check small_l1 PASSED 622
else
  echo "calyx_test.sh: no Python with numpy: the systolic cases are skipped"
fi

# check_rev CASE EXPECT [CYCLES]: EXPECT is a regular expression the log must contain
check_rev() {
  local line cycles
  line="$(grep -aE "$2" "$W/$1.log" | head -1 || true)"
  cycles="$(sed -nE 's/.*kernel cycles per run: ([0-9 ]+).*/\1/p' "$W/$1.log")"
  if [ -z "$line" ]; then
    echo "NOT OK $1: no /$2/ ($W/$1.log): $(tail -1 "$W/$1.log")"; failed=$((failed + 1))
  elif [ -n "${3:-}" ] && [ "$timed" = 1 ] && [ "$cycles" != "$3" ]; then
    echo "NOT OK $1: kernel cycles $cycles, recorded $3"; failed=$((failed + 1))
  else
    echo "ok $1: $line${cycles:+ (kernel cycles per run: $cycles)}"
  fi
}
if [ "$have_rev" = 1 ]; then
  check_rev rev_gemm '^PASSED' "270164 270164 270164"
  check_rev rev_wrong '^FAILED'
  check_rev rev_badptr 'the kernel read 4 bytes at 0x90000000, outside the memory'
  if [ -n "$NUMPY_PYTHON" ]; then
    check_rev rev_systolic '^PASSED' "587 587 587"
    check_rev rev_wide '^PASSED' "108 108 108"
    check_rev rev_systolic_wrong '^FAILED'
    check_rev rev_tiled '^PASSED' "7882 7881 7742"
    check_rev rev_tiled_wide '^PASSED' "2197 2184 2042"
    check_rev rev_tiled_widec '^PASSED' "1922 1976 1830"
    check_rev rev_tiled_inplace '^PASSED' "1792 1641 1640"
    check_rev rev_tiled_b_rows '^PASSED' "1646 1651 1650"
    check_rev rev_tiled_small '^PASSED' "61395 61167 61167"
    check_rev rev_tiled_wrong '^FAILED'
  fi
else
  echo "calyx_test.sh: no Rev coprocessor library or compiler: the Rev cases are skipped"
fi

[ "$failed" = 0 ] && echo "calyx_test.sh: all cases OK" || { echo "calyx_test.sh: $failed NOT OK"; exit 1; }
