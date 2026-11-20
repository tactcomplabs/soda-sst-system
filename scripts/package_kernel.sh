#!/bin/bash
# What a user needs to put a kernel in their own program and system, gathered in one directory:
#
#   scripts/package_kernel.sh <kernel> [work_dir]      (after scripts/polybench_host.sh <kernel>)
#
# writes <work_dir>/package/ (work_dir defaults to build/<kernel>):
#
#   <kernel>_kernel.h     the functions a program calls (<kernel>_run, <kernel>_start), the PyTorch
#                         module's argument order, sizes
#   bambu_kernel.h        the instructions they use, and what a program must keep to
#   <kernel>_globals.mem  the kernel's own constants, only for kernels that have some (trmm, symm)
#   USE.txt               how to compile the program and what to add to the SST configuration
#
# The kernel's hardware model (the library that add_kernel in configs/bambu_rev.py loads) stays in
# <work_dir>/model; docs/Integrating.md explains the whole thing.

set -e -o pipefail

[ "$#" -ge 1 ] || { echo "Usage: $0 <kernel> [work_dir]" >&2; exit 1; }
KERNEL="$1"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
WORK="$(cd "${2:-$HERE/build/$KERNEL}" && pwd)"
EXP="$WORK/exp"
RUN="$EXP/output/bambu-devpanda-tb/baseline"
TORCH_MLIR_DIR="${TORCH_MLIR_DIR:-$SODA_ROOT/torch-mlir}"
[ -f "$WORK/model/build/libverilatorsst${KERNEL}Direct.dylib" ] || { echo "run scripts/polybench_host.sh $KERNEL first" >&2; exit 1; }
TD="$EXP/output/testdata.h"
[ -f "$TD" ] || TD="$EXP/output/kernel_testdata.h"   # builds from before the flow used soda-benchmarks' own

. "$TORCH_MLIR_DIR/venv/bin/activate"
export PYTHONPATH="$TORCH_MLIR_DIR/build/tools/torch-mlir/python_packages/torch_mlir:$SODA_ROOT/soda-benchmarks"

PKG="$WORK/package"
rm -rf "$PKG"; mkdir -p "$PKG"
python3 "$HERE/scripts/gen_kernel_api.py" "$EXP" "$TD" "$PKG/${KERNEL}_kernel.h"
cp "$HERE/sw/rev/bambu_kernel.h" "$PKG/"
python3 "$HERE/scripts/gen_driver.py" "$RUN" /dev/null "$PKG/${KERNEL}_globals.mem" > /dev/null
GLOBALS=""
if [ -s "$PKG/${KERNEL}_globals.mem" ]; then
  GLOBALS=", globals_file=\"$PKG/${KERNEL}_globals.mem\""
else
  rm -f "$PKG/${KERNEL}_globals.mem"
fi

# the same for a Vanadis core: its own bambu_kernel.h and a <kernel>_kernel.h that maps the kernel's memory
VPKG="$PKG/vanadis"; mkdir -p "$VPKG"
python3 "$HERE/scripts/gen_kernel_api.py" "$EXP" "$TD" "$VPKG/${KERNEL}_kernel.h" "$RUN" > /dev/null
cp "$HERE/sw/vanadis/bambu_kernel.h" "$VPKG/"
KHEAP_SIZE="$(python3 "$HERE/scripts/kheap_size.py" "$WORK/model")"
cat > "$VPKG/USE.txt" <<TXT
Kernel $KERNEL on a Vanadis core (RoCC accelerator; the same program source as for a Rev core)

In the program (freestanding RISC-V, no libc):

    #include "${KERNEL}_kernel.h"
    ... ${KERNEL}_run(...) or ${KERNEL}_start(...) then bk_wait() ...

    riscv64-elf-gcc -march=rv64imafd -mabi=lp64d -O2 -mno-relax -nostdlib -static -ffreestanding \\
      -I$VPKG -I$HERE/sw -T $HERE/sw/link.ld -Wl,--no-warn-rwx-segments \\
      -Wl,--defsym=KHEAP_SIZE=$KHEAP_SIZE -o prog.exe $HERE/sw/crt0.S prog.c

(-Wl,--defsym=KHEAP=<address> if the kernel's memory is elsewhere than 0x40000000; with the same
address as --heap-target below.)

In the SST configuration: configs/system.py (a Vanadis core, the kernel as its RoCC unit 0), or your own
that calls the same:

    sst $HERE/configs/system.py -- --exe prog.exe --device $KERNEL --model-dir $WORK/model

and put the elements on SST_LIB_PATH:   $HERE/build/elements
The first call is slower (pages are mapped on first touch); bk_touch(ptr, bytes) maps a buffer beforehand.
TXT

cat > "$PKG/USE.txt" <<TXT
Kernel $KERNEL

In the program (C, for a Rev core: riscv64-unknown-elf-gcc -march=rv64gc -static):

    #include "${KERNEL}_kernel.h"
    ... ${KERNEL}_run(...) or ${KERNEL}_start(...) then bk_wait() ...
    compile with:  -I$PKG   -I$HERE/sw/rev   -I$REV_SRC/common/syscalls
                   (bambu_kernel.h is in the first two; syscalls.h, for rev_write, in Rev's source)

In the SST configuration (Python), after the RevCPU and its memory port are made (the RevCPU needs
"enableCoProc": 1, "enableMemH": 1 and "machine": "[0:RV64GC_Xcoproc]", a Rev with branch coproc-ext):

    sys.path.insert(0, "$HERE/configs")
    import bambu_rev
    kernel_if = bambu_rev.add_kernel(cpu, "$KERNEL", model_dir="$WORK/model"$GLOBALS)
    # then connect kernel_if's "lowlink" to the same cache as the core's (docs/Integrating.md)
    # and, with the memory configured, bambu_check.check(...) against it (docs/Addressing.md)

and put the elements on SST_LIB_PATH:   $HERE/build/elements
TXT
echo "package in $PKG:"; ls "$PKG"
