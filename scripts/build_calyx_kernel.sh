#!/bin/bash
# Build the verilator-sst Direct model of a Calyx kernel, for sodakernel.CalyxKernelHost (no core) and
# sodarev.CalyxKernelRevCoProc (a Rev core). Calyx compiles
# the kernel with its @external memories as ports on main; the library lands in <out>/build
# (libverilatorsst<name>Direct.dylib), as scripts/build_kernel.sh does for a bambu kernel.
#
#   scripts/build_calyx_kernel.sh <kernel.futil> <name> <out_dir>
#
#   CALYX      the calyx compiler (default: calyx on PATH)
#   CALYX_LIB  the Calyx checkout its primitives come from (calyx -l; required)

set -e -o pipefail

[ "$#" -eq 3 ] || { echo "Usage: $0 <kernel.futil> <name> <out_dir>" >&2; exit 1; }
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"     # SODA_ROOT, for the verilator-sst source
VERILATOR_SST_SRC="${VERILATOR_SST_SRC:-$SODA_ROOT/verilator-sst}"
[ -f "$VERILATOR_SST_SRC/CMakeLists.txt" ] || { echo "ERROR: set VERILATOR_SST_SRC" >&2; exit 1; }
CALYX="${CALYX:-calyx}"
[ -n "$CALYX_LIB" ] && [ -d "$CALYX_LIB/primitives" ] || { echo "ERROR: set CALYX_LIB to a Calyx checkout" >&2; exit 1; }

FUTIL="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
NAME="$2"
mkdir -p "$3"; OUT="$(cd "$3" && pwd)"

# external-to-ref makes each @external memory a set of ports on main; --synthesis leaves out the
# $readmemh/$writememh of Calyx's own testbench flow
mkdir -p "$OUT/verilog"
"$CALYX" -l "$CALYX_LIB" -p external-to-ref -x external-to-ref:activate=true -p all -b verilog --synthesis \
  "$FUTIL" > "$OUT/verilog/kernel_top.sv"

# Calyx's top is main and its clock is clk. --x-initial 0, unlike the random start of bambu's kernels
# (scripts/build_kernel.sh): Calyx leaves the write ports of a memory the kernel never writes
# (m_write_en, m_write_data) undriven, and a random value there would read as writes.
cmake -S "$VERILATOR_SST_SRC" -B "$OUT/build" \
  -DENABLE_CUSTOM_MODULE=ON -DDISABLE_TESTING=ON -DCLOCK_PORT_NAME=clk \
  -DVERILATOR_OPTIONS="-Wno-fatal -Wno-lint -sv --no-timing --x-assign fast --x-initial 0" \
  -DVERILOG_SOURCE_DIR="$OUT/verilog" \
  -DVERILOG_DEVICE="$NAME" \
  -DVERILOG_TOP=main \
  -DVERILOG_TOP_SOURCES=kernel_top.sv \
  -DENABLE_LINK_HANDLING=OFF \
  > "$OUT/cmake-config.log" 2>&1
cmake --build "$OUT/build" -j "$(sysctl -n hw.ncpu 2>/dev/null || nproc)" > "$OUT/build.log" 2>&1
# what a program on a core needs: the order of the arguments and a C header. A kernel it cannot
# write one for (memories that are not integers of 8 to 512 bits) still runs without a core
python3 "$HERE/scripts/gen_calyx_api.py" "$FUTIL" "$NAME" "$OUT" || echo "no header for a core: only configs/calyx_kernel.py runs this kernel"
echo "built: $(find "$OUT/build" -name "libverilatorsst${NAME}Direct*" | head -1)"
