#!/bin/bash
# Several Vanadis cores in configs/system.py (--cores): sst-elements' own multicore OpenMP test, a static musl
# program that starts three threads and binds thread i to core i, run on 3 and 4 cores. Its output must be
# upstream's gold file. On 2 cores the third thread has no core, and Vanadis's OS must stop the run.
#
#   tests/multicore_openmp.sh
#
# Uses the prebuilt program in the sst-elements source (SST_ELEMENTS_SRC); needs no kernel and no compiler.
set -e -o pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
SRC="${SST_ELEMENTS_SRC:-$SST_HOME/elements-src/sst-elements/src}"
T="$SRC/sst/elements/vanadis/tests/small/multicore/openmp"
EXE="$T/riscv64/openmp"
GOLD="$T/riscv64/3core/vanadis.stdout.gold"
[ -f "$EXE" ] && [ -f "$GOLD" ] || { echo "no $EXE or its gold file: set SST_ELEMENTS_SRC" >&2; exit 1; }
D="$HERE/build/multicore_openmp"
mkdir -p "$D"
fail=0
for N in 2 3 4; do
  mkdir -p "$D/$N"
  (cd "$D/$N" && rm -f stdout-* stderr-* && sst "$HERE/configs/system.py" -- --exe "$EXE" --cores "$N" > sst.out 2>&1) || true
  if [ "$N" -lt 3 ]; then
    if grep -q "out of hardware threads" "$D/$N/sst.out"; then echo "== $N cores: stopped, as expected (3 threads)"
    else echo "== $N cores: NOT OK, expected Vanadis to run out of hardware threads"; tail -5 "$D/$N/sst.out"; fail=1; fi
  elif cmp -s "$D/$N/stdout-100" "$GOLD"; then
    echo "== $N cores: PASSED ($(grep -o "simulated time: .*" "$D/$N/sst.out"))"
  else
    echo "== $N cores: NOT OK, output differs from $GOLD"; tail -5 "$D/$N/sst.out"; cat "$D/$N"/stdout-* 2>/dev/null; fail=1
  fi
done
exit $fail
