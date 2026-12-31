#!/bin/bash
# Build a kernel from CIRCT's hlstool into an SST model, for the CirctKernel* owners (docs/HLSGenerators.md, "Running a
# kernel from CIRCT").
#
#   scripts/build_circt_kernel.sh <kernel.mlir> <name> <out_dir>
#
#   <kernel.mlir>  one function on integer arrays (and integers), in the affine, scf or cf dialect
#   <name>         the device name, for --device and the C header
#   <out_dir>      gets verilog/kernel_top.sv, build/ (the library), kernel_arguments.json and <name>_kernel.h
#
#   CIRCT          CIRCT's bin directory (default: the newest circt/firtool-*/bin beside this repository)
#   HLSTOOL_FLAGS  hlstool's flags besides the flow (default: --buffering-strategy=cycles, a buffer only where the
#                  circuit has a cycle; hlstool's own default buffers everything, which takes several times the cycles)
#   VERILATOR_SST_SRC  the verilator-sst source (default: beside this repository)
set -e -o pipefail

[ "$#" -eq 3 ] || { echo "Usage: $0 <kernel.mlir> <name> <out_dir>" >&2; exit 1; }
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"     # SODA_ROOT, for the verilator-sst source
VERILATOR_SST_SRC="${VERILATOR_SST_SRC:-$SODA_ROOT/verilator-sst}"
[ -f "$VERILATOR_SST_SRC/CMakeLists.txt" ] || { echo "ERROR: set VERILATOR_SST_SRC" >&2; exit 1; }
CIRCT="${CIRCT:-$(ls -d "$SODA_ROOT"/circt/firtool-*/bin 2> /dev/null | sort -V | tail -1)}"
[ -x "$CIRCT/hlstool" ] || { echo "ERROR: set CIRCT to the bin directory of a CIRCT release (circt-full)" >&2; exit 1; }

MLIR="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
NAME="$2"
mkdir -p "$3"; OUT="$(cd "$3" && pwd)"
TOP="$(python3 "$HERE/scripts/gen_circt_api.py" "$MLIR" "$NAME" "$OUT")"

# A store's address and data are one struct port, which verilator-sst does not take: hw-flatten-io makes two of it.
# So hlstool runs twice, up to its RTL dialects and from there to Verilog.
mkdir -p "$OUT/verilog"
"$CIRCT/hlstool" --dynamic-hw --ir --output-level=rtl ${HLSTOOL_FLAGS---buffering-strategy=cycles} "$MLIR" -o "$OUT/rtl.mlir"
"$CIRCT/circt-opt" --hw-flatten-io=join-char=_ "$OUT/rtl.mlir" -o "$OUT/rtl_flat.mlir"
"$CIRCT/hlstool" --dynamic-hw --input-level=rtl --verilog \
  --lowering-options=locationInfoStyle=wrapInAtSquareBracket,disallowLocalVariables \
  "$OUT/rtl_flat.mlir" -o "$OUT/verilog/kernel_top.sv"

# --x-initial unique, a random start as for bambu's kernels: the reset has to be enough
cmake -S "$VERILATOR_SST_SRC" -B "$OUT/build" \
  -DENABLE_CUSTOM_MODULE=ON -DDISABLE_TESTING=ON -DCLOCK_PORT_NAME=clock \
  -DVERILATOR_OPTIONS="-Wno-fatal -Wno-lint -sv --no-timing --x-assign fast --x-initial unique" \
  -DVERILOG_SOURCE_DIR="$OUT/verilog" \
  -DVERILOG_DEVICE="$NAME" \
  -DVERILOG_TOP="$TOP" \
  -DVERILOG_TOP_SOURCES=kernel_top.sv \
  -DENABLE_LINK_HANDLING=OFF \
  > "$OUT/cmake-config.log" 2>&1
cmake --build "$OUT/build" -j "$(sysctl -n hw.ncpu 2>/dev/null || nproc)" > "$OUT/build.log" 2>&1
echo "built: $(find "$OUT/build" -name "libverilatorsst${NAME}Direct*" | head -1)"
