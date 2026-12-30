#!/bin/bash
# Calyx kernels through CalyxKernelHost (docs/HLSGenerators.md, "Running a Calyx kernel"), from source each time:
#
#   dot    Calyx's own test seq-mem-dot-product, one write: behind an L1 and with no cache
#   gemm   examples/calyx_gemm, 30500 reads and 500 writes, checked against Python: the same two
#   and gemm with one expected value changed, which has to be reported as FAILED
#
#   tests/calyx_test.sh        run it after changing CalyxKernelHost, build_calyx_kernel.sh, calyx_kernel.py,
#                              or the version of Calyx or verilator-sst
#
#   CALYX_LIB  the Calyx checkout (default: calyx beside this repository)
#   CALYX      its compiler (default: $CALYX_LIB/target/release/calyx)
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
for k in dot gemm; do
  "$HERE/scripts/build_calyx_kernel.sh" "$W/kernels/$k.futil" "calyx$k" "$W/$k" > "$W/$k.build.log" 2>&1 ||
    { echo "calyx_test.sh: building $k failed: $W/$k.build.log, $W/$k/build.log" >&2; exit 1; }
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

[ "$failed" = 0 ] && echo "calyx_test.sh: all cases OK" || { echo "calyx_test.sh: $failed NOT OK"; exit 1; }
