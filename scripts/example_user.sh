#!/bin/bash
# The worked examples of using a kernel in your own program, in examples/rev_user/, on the system
# of examples/rev_user/system.py (not the one the flow's scripts use):
#
#   gemm_chain.c   calls the gemm kernel twice on its own data, feeding the first result into the
#                  second call, and works on the core while the first runs
#   bicg_pair.c    calls the bicg kernel, which returns two results and takes its parameters in a
#                  different order than the PyTorch module lists them
#
#   vadd_relu.c    out = relu(a + b), a kernel that is not from PolyBench (soda-benchmarks benches/Custom)
#   trmm_symm.c    trmm or symm, which have constant tables (Vanadis)
#   two_kernels.c  gemm on RoCC unit 0 and bicg on unit 1 of a Vanadis core, at the same time, from one
#                  program (kernel_unit_gemm.c and kernel_unit_bicg.c hold each kernel's calls)
#
#   scripts/example_user.sh        builds the kernels first if scripts/polybench_host.sh has not run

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

. "$HERE/scripts/judge.sh"
example() {   # example <kernel> <program>
  local kernel="$1" prog="$2" work="$HERE/build/$1"
  # a build without model.json (docs/ModelFormat.md) is rebuilt; polybench_host.sh throws the old one away
  [ -f "$work/model/build/libverilatorsst${kernel}Direct.dylib" ] && [ -f "$work/exp/output/bambu-devpanda-tb/baseline/model.json" ] ||
    "$HERE/scripts/polybench_host.sh" "$kernel"
  "$HERE/scripts/package_kernel.sh" "$kernel" > /dev/null
  "$RVCC" -march=rv64gc -static -O1 -I"$work/package" -I"$HERE/sw/rev" -I"$REV_SRC/common/syscalls" \
    -o "$work/$prog.exe" "$HERE/examples/rev_user/$prog.c" 2> /dev/null
  mkdir -p "$work/example_run"
  echo "== $prog on your own system (examples/rev_user)"
  (cd "$work/example_run" &&
    sst "$HERE/examples/rev_user/system.py" -- --exe "$work/$prog.exe" --device "$kernel" --model-dir "$work/model" 2>&1 |
      grep -E "call|bicg|vadd_relu|PASSED|FAILED|FATAL|Simulation is complete") | judged "$prog on Rev" || true
}

vanadis_example() {   # vanadis_example <kernel> <program> [defines]: the same program source on a Vanadis core
  local kernel="$1" prog="$2" defs="${3:-}" work="$HERE/build/$1"
  local cc="${CC:-riscv64-elf-gcc}"
  "$cc" -march=rv64imafd -mabi=lp64d -O1 -mno-relax -nostdlib -static -ffreestanding $defs -I"$work/package/vanadis" \
    -I"$HERE/sw" -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments \
    -Wl,--defsym=KHEAP_SIZE="$("$HERE/scripts/kheap_size.py" "$work/model")" \
    -o "$work/$prog.vanadis.exe" "$HERE/sw/crt0.S" "$HERE/examples/rev_user/$prog.c"
  mkdir -p "$work/example_run_vanadis"
  echo "== $prog on a Vanadis core (configs/system.py)"
  (cd "$work/example_run_vanadis" && rm -f stdout-* stderr-* &&
    sst "$HERE/configs/system.py" -- --exe "$work/$prog.vanadis.exe" --device "$kernel" --model-dir "$work/model" 2>&1 |
      grep -E "FATAL|Simulation is complete" ; cat stdout-*) | judged "$prog${defs:+ ($defs)} on Vanadis" || true
}

example gemm gemm_chain
example bicg bicg_pair
example vadd_relu vadd_relu       # a kernel that is not a PolyBench one (soda-benchmarks benches/Custom)

# the same two programs on a Vanadis core, if its compiler is there
if command -v "${CC:-riscv64-elf-gcc}" > /dev/null; then
  vanadis_example gemm gemm_chain
  vanadis_example bicg bicg_pair
  vanadis_example vadd_relu vadd_relu
  # trmm and symm carry constant tables in the kernel's memory, which the generated header writes there
  for k in trmm symm; do
    [ -f "$HERE/build/$k/model/build/libverilatorsst${k}Direct.dylib" ] && [ -f "$HERE/build/$k/exp/output/bambu-devpanda-tb/baseline/model.json" ] ||
      "$HERE/scripts/polybench_host.sh" "$k"
    "$HERE/scripts/package_kernel.sh" "$k" > /dev/null
    vanadis_example "$k" trmm_symm "-DUSE_$(echo "$k" | tr a-z A-Z)"
  done

  # two different kernels from one program: each kernel's calls in a file of its own, compiled for its unit;
  # the second kernel's memory linked, and relocated by the system, at 0x50000000
  gw="$HERE/build/gemm"; bw="$HERE/build/bicg"; tw="$HERE/build/two_kernels"
  mkdir -p "$tw"
  cc="${CC:-riscv64-elf-gcc}"
  cflags="-march=rv64imafd -mabi=lp64d -O1 -mno-relax -nostdlib -static -ffreestanding -I$HERE/sw"
  $cc $cflags -DBK_UNIT=0 -I"$gw/package/vanadis" -c -o "$tw/gemm_unit.o" "$HERE/examples/rev_user/kernel_unit_gemm.c"
  $cc $cflags -DBK_UNIT=1 -I"$bw/package/vanadis" -c -o "$tw/bicg_unit.o" "$HERE/examples/rev_user/kernel_unit_bicg.c"
  $cc $cflags -T "$HERE/sw/link.ld" -Wl,--no-warn-rwx-segments \
    -Wl,--defsym=KHEAP_SIZE="$("$HERE/scripts/kheap_size.py" "$gw/model")" -Wl,--defsym=KHEAP1=0x50000000 \
    -Wl,--defsym=KHEAP1_SIZE="$("$HERE/scripts/kheap_size.py" "$bw/model")" -o "$tw/two_kernels.exe" \
    "$HERE/sw/crt0.S" "$HERE/examples/rev_user/two_kernels.c" "$tw/gemm_unit.o" "$tw/bicg_unit.o"
  echo "== two_kernels on a Vanadis core: gemm on unit 0, bicg on unit 1 (configs/system.py)"
  (cd "$tw" && rm -f stdout-* stderr-* &&
    sst "$HERE/configs/system.py" -- --exe two_kernels.exe --device gemm --model-dir "$gw/model" \
      --kernel "bicg:$bw/model:0x50000000" 2>&1 | grep -E "bambu_check|FATAL|Simulation is complete" ; cat stdout-*) |
    judged "two_kernels on Vanadis" || true
fi
judged_exit
