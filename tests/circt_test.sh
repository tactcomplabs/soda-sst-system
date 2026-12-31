#!/bin/bash
# Kernels from CIRCT's hlstool without a core, on a Rev core and on a Vanadis core (docs/HLSGenerators.md, "Running a
# kernel from CIRCT"), from source each time:
#
#   gemm   examples/circt/gemm.mlir, the integer GEMM of examples/calyx_gemm: two-dimensional arrays, one load each
#   sum    examples/circt/running_sum.mlir: an integer argument, 16-bit elements, and an array that is read and written, where
#          a load needs the store of the iteration before
#
#   *_l1, *_nocache   no core, behind an L1 and with no cache; gemm_wrong has one expected value changed: FAILED
#   rev_*  on a Rev core, checked on the core: three runs each, a wrong result (FAILED), and a bad pointer, which has to
#          stop the run with its address. Skipped without Rev (REV_SRC's sodarev library, RVCC)
#   van_*  the same programs on a Vanadis core, and two_tools.c, bambu's gemm and CIRCT's on one core at once. Skipped
#          without a riscv64-elf-gcc (CC), and two_tools without bambu's gemm (build/gemm, scripts/prepare_kernel.sh)
#   reject_*  sources that are not handled have to be refused by the build script, with the reason
#
#   tests/circt_test.sh        run it after changing ArrayKernelEngine or its owners, CirctKernelEngine, KernelRevCoProc,
#                              KernelRoCC, build_circt_kernel.sh, gen_circt_api.py, array_api.py, array_kernel.py, or the
#                              version of CIRCT or verilator-sst
#
#   CIRCT  the bin directory of a CIRCT release (default: the newest circt/firtool-*/bin beside this repository)
#
# The cycle counts are compared too with the release they were recorded with. Prints a line per case, exits 1 if any is
# NOT OK. Works in build/circt-test/.

set -e -o pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
RECORDED=1.166.1
export CIRCT="${CIRCT:-$(ls -d "$SODA_ROOT"/circt/firtool-*/bin 2> /dev/null | sort -V | tail -1)}"
if [ ! -x "$CIRCT/hlstool" ]; then
  echo "circt_test.sh: no hlstool in '$CIRCT'. Unpack circt-full-shared-<platform>.tar.gz of release firtool-$RECORDED" >&2
  echo "  (https://github.com/llvm/circt/releases) in $SODA_ROOT/circt, or set CIRCT to its bin directory" >&2
  exit 1
fi
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

W="$HERE/build/circt-test"
rm -rf "$W"; mkdir -p "$W/kernels"
{ cmake -S "$HERE" -B "$HERE/build/elements" -DVERILATOR_SST_SRC="$SODA_ROOT/verilator-sst" &&
  cmake --build "$HERE/build/elements"; } > "$W/elements.build.log" 2>&1 ||
  { echo "circt_test.sh: building the SST elements failed: $W/elements.build.log" >&2; exit 1; }
python3 "$HERE/examples/calyx_gemm/gen_gemm.py" "$W/kernels" > /dev/null
python3 - "$W/kernels/" <<'PY'
import json, sys
w = sys.argv[1]
d = json.load(open(w + "gemm.expect"))
d["out"][-1] += 1
json.dump(d, open(w + "wrong.expect", "w"))
wrap = lambda v: (v + 0x8000) % 0x10000 - 0x8000
a = [wrap(i * 7919) for i in range(64)]
r = a[:]
for i in range(1, 64):
    r[i] = wrap(-3 * r[i - 1] + a[i])
json.dump({"a": {"data": a, "format": {"numeric_type": "bitnum", "is_signed": True, "width": 16}}},
          open(w + "sum.futil.data", "w"))
json.dump({"a": r}, open(w + "sum.expect", "w"))
PY
"$HERE/scripts/build_circt_kernel.sh" "$HERE/examples/circt/gemm.mlir" circtgemm "$W/gemm" > "$W/gemm.build.log" 2>&1 & g=$!
"$HERE/scripts/build_circt_kernel.sh" "$HERE/examples/circt/running_sum.mlir" circtsum "$W/sum" > "$W/sum.build.log" 2>&1 & s=$!
wait $g || { echo "circt_test.sh: building gemm failed: $W/gemm.build.log, $W/gemm/build.log" >&2; exit 1; }
wait $s || { echo "circt_test.sh: building sum failed: $W/sum.build.log, $W/sum/build.log" >&2; exit 1; }

at="$("$CIRCT/circt-opt" --version | grep -oE 'firtool-[0-9.]+[^ ]*' | head -1 || true)"
case "$at" in "firtool-$RECORDED") timed=1 ;; *) timed=0; echo "circt_test.sh: CIRCT is ${at:-an unknown release}, not firtool-$RECORDED: cycle counts are shown, not checked" ;; esac

# run CASE KERNEL EXPECT ARGS...: each writes its memory images in a directory of its own
run() {
  local case="$1" k="$2" expect="$3"; shift 3
  mkdir -p "$W/$case"
  sst "$HERE/configs/array_kernel.py" -- --device "circt$k" --element-dir "$W/$k" --work-dir "$W/$case" \
    --data "$W/kernels/$k.futil.data" --expect "$W/kernels/$expect.expect" "$@" > "$W/$case.log" 2>&1 || true
}
run gemm_l1 gemm gemm &
run gemm_nocache gemm gemm --no-cache &
run gemm_wrong gemm wrong &
run sum_l1 sum sum --scalar k=-3 &
run sum_nocache sum sum --scalar k=-3 --no-cache &

gemm_h=('-DKERNEL_H="circtgemm_kernel.h"' -DKERNEL_RUN=circtgemm_run)
# The programs for Rev run from a path of a fixed length: its length moves the stack, and with it the counts
EXE="$(mktemp -d /tmp/circt.XXXXXX)"
trap 'rm -rf "$EXE"' EXIT
# rev CASE PROGRAM KERNEL DEFINES...: the program built with DEFINES, on a Rev core
rev() {
  local case="$1" program="$2" k="$3"; shift 3
  mkdir -p "$W/$case"
  "$RVCC" -march=rv64gc -static -O1 -I"$W/$k" -I"$HERE/sw/rev" -I"$REV_SRC/common/syscalls" "$@" \
    -o "$EXE/$case" "$HERE/examples/$program.c" > "$W/$case.log" 2>&1 || return 0
  (cd "$W/$case" && sst "$HERE/configs/rev_system.py" -- --exe "$EXE/$case" --device "circt$k" \
    --element-dir "$W/$k") >> "$W/$case.log" 2>&1 || true
}
have_rev=0
if ls "$HERE"/build/elements/libsodarev.* > /dev/null 2>&1 && [ -x "$RVCC" ]; then
  have_rev=1
  rev rev_gemm calyx_gemm/gemm_rev gemm "${gemm_h[@]}" &
  rev rev_wrong calyx_gemm/gemm_rev gemm "${gemm_h[@]}" -DCORRUPT &
  rev rev_badptr calyx_gemm/gemm_rev gemm "${gemm_h[@]}" -DBAD_POINTER=0x90000000 &
  rev rev_sum circt/running_sum sum &
fi

VCC="${CC:-riscv64-elf-gcc}"
VFLAGS="-march=rv64imafd -mabi=lp64d -O1 -mno-relax -nostdlib -static -ffreestanding -I$HERE/sw/vanadis -I$HERE/sw"
VLINK="-T $HERE/sw/link.ld -Wl,--no-warn-rwx-segments $HERE/sw/crt0.S"
# van CASE PROGRAM KERNEL DEFINES...: the same on a Vanadis core
van() {
  local case="$1" program="$2" k="$3"; shift 3
  mkdir -p "$W/$case"
  "$VCC" $VFLAGS -I"$W/$k" "$@" -o "$W/$case/$case" $VLINK "$HERE/examples/$program.c" > "$W/$case.log" 2>&1 || return 0
  (cd "$W/$case" && sst "$HERE/configs/system.py" -- --exe "$case" --device "circt$k" --element-dir "$W/$k") \
    >> "$W/$case.log" 2>&1 || true
  cat "$W/$case"/stdout-* >> "$W/$case.log" 2> /dev/null || true
}
# bambu's kernel on unit 0, with its own memory where the program is linked to have it, and CIRCT's on unit 1
van_two_tools() {
  local case=van_two_tools b="$HERE/build/gemm" heap; local d="$W/$case"
  mkdir -p "$d"
  { heap="$("$HERE/scripts/kheap_size.py" "$b/element")" &&
    python3 "$HERE/scripts/gen_kernel_api.py" "$b/model_dir" "$d/gemm_kernel.h" --vanadis &&
    "$VCC" $VFLAGS -DBK_UNIT=0 -I"$d" -c -o "$d/bambu.o" "$HERE/examples/rev_user/kernel_unit_gemm.c" &&
    "$VCC" $VFLAGS -DBK_UNIT=1 "${gemm_h[0]}" -DKERNEL_START=circtgemm_start -I"$W/gemm" -c -o "$d/circt.o" \
      "$HERE/examples/calyx_gemm/int_unit.c" &&
    "$VCC" $VFLAGS -o "$d/$case" $VLINK -Wl,--defsym=KHEAP_SIZE="$heap" "$HERE/examples/calyx_gemm/two_tools.c" \
      "$d/bambu.o" "$d/circt.o" &&
    (cd "$d" && sst "$HERE/configs/system.py" -- --exe "$case" --device gemm --element-dir "$b/element" \
      --kernel "circtgemm:$W/gemm"); } > "$W/$case.log" 2>&1 || true
  cat "$d"/stdout-* >> "$W/$case.log" 2> /dev/null || true
}
have_van=0; have_two=0
if command -v "$VCC" > /dev/null; then
  have_van=1
  van van_gemm calyx_gemm/gemm_rev gemm "${gemm_h[@]}" -DRUNS=2 &
  van van_wrong calyx_gemm/gemm_rev gemm "${gemm_h[@]}" -DRUNS=1 -DCORRUPT &
  van van_badptr calyx_gemm/gemm_rev gemm "${gemm_h[@]}" -DRUNS=1 -DBAD_POINTER=0x190000000 &
  van van_sum circt/running_sum sum &
  if [ -f "$HERE/build/gemm/element/kernel_memory.json" ] && [ -f "$HERE/build/gemm/model_dir/model.json" ]; then
    have_two=1
    van_two_tools &
  fi
fi

# reject CASE SOURCE: the build has to stop before it makes anything
reject() {
  echo "$2" > "$W/kernels/$1.mlir"
  "$HERE/scripts/build_circt_kernel.sh" "$W/kernels/$1.mlir" "$1" "$W/$1" > "$W/$1.log" 2>&1 && echo "built it" >> "$W/$1.log" || true
}
reject reject_float 'func.func @f(%a: memref<4xf32>) { return }'
reject reject_return 'func.func @f(%a: memref<4xi32>) -> i32 { %c = arith.constant 0 : i32 return %c : i32 }'
reject reject_dynamic 'func.func @f(%a: memref<?xi32>) { return }'
reject reject_unused 'func.func @f(%a: memref<4xi32>) { return }'
wait

failed=0
# check CASE EXPECT [CYCLES]: EXPECT is a regular expression the log must contain
check() {
  local line cycles
  line="$(grep -aE "$2" "$W/$1.log" | head -1 || true)"
  cycles="$(sed -nE 's/.*kernel cycles per run: ([0-9 ]+).*/\1/p; s/.*: ([0-9]+) kernel cycles, .*/\1/p' "$W/$1.log")"
  if [ -z "$line" ]; then
    echo "NOT OK $1: no /$2/ ($W/$1.log): $(tail -1 "$W/$1.log")"; failed=$((failed + 1))
  elif [ -n "${3:-}" ] && [ "$timed" = 1 ] && [ "$cycles" != "$3" ]; then
    echo "NOT OK $1: kernel cycles $cycles, recorded $3"; failed=$((failed + 1))
  else
    echo "ok $1: $line${cycles:+ (kernel cycles: $cycles)}"
  fi
}
check gemm_l1 'CirctKernelHost: PASSED' "155002"
check gemm_nocache 'CirctKernelHost: PASSED' "927122"
check gemm_wrong 'CirctKernelHost: FAILED'
check sum_l1 'CirctKernelHost: PASSED' "968"
check sum_nocache 'CirctKernelHost: PASSED' "6869"
if [ "$have_rev" = 1 ]; then
  check rev_gemm '^PASSED' "191122 191122 191122"
  check rev_wrong '^FAILED'
  check rev_badptr 'the kernel read 4 bytes at 0x90000000, outside the memory'
  check rev_sum '^PASSED' "1135 1135 1135"
else
  echo "circt_test.sh: no Rev coprocessor library or compiler: the Rev cases are skipped"
fi
if [ "$have_van" = 1 ]; then
  check van_gemm '^PASSED' "208123 208122"
  check van_wrong '^FAILED'
  check van_badptr 'the kernel read 4 bytes at 0x190000000, outside the memory'
  check van_sum '^PASSED' "1264 1265 1266"
  if [ "$have_two" = 1 ]; then
    check van_two_tools '^PASSED' "455296 208328"
  else
    echo "circt_test.sh: no bambu gemm in build/gemm: two_tools is skipped"
  fi
else
  echo "circt_test.sh: no $VCC: the Vanadis cases are skipped"
fi
check reject_float 'argument .* is not handled'
check reject_return 'returns a value, which is not handled'
check reject_dynamic 'argument .* is not handled'
check reject_unused 'is an array that is not used'

[ "$failed" = 0 ] && echo "circt_test.sh: all cases OK" || { echo "circt_test.sh: $failed NOT OK"; exit 1; }
