#!/bin/bash
# Build the verilator-sst Direct model of a bambu kernel (no testbench). The library lands in
# <out>/build (libverilatorsst<name>Direct.dylib); the configurations and bambu_rev.add_kernel put that
# directory on SST_LIB_PATH themselves.
#
#   scripts/build_kernel.sh <bambu_dir> <name> <out_dir>
#
#   bambu_dir  the kernel's model directory (docs/ModelFormat.md): bambu's output
#   name       device name; the SST library is verilatorsst<name>Direct
#   out_dir    the element directory (scripts/prepare_kernel.sh gives <work_dir>/element)
#
# The top module is the kernel's own module (TOP_FNAME, default forward_kernel), with the ports
# bambu gives it: clock, reset, start_port, P0.., the memory ports and done_port.

set -e -o pipefail

[ "$#" -eq 3 ] || { echo "Usage: $0 <bambu_dir> <name> <out_dir>" >&2; exit 1; }
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"     # SODA_ROOT, for the verilator-sst source
VERILATOR_SST_SRC="${VERILATOR_SST_SRC:-$SODA_ROOT/verilator-sst}"
[ -f "$VERILATOR_SST_SRC/CMakeLists.txt" ] || { echo "ERROR: set VERILATOR_SST_SRC" >&2; exit 1; }

BAMBU_DIR="$(cd "$1" && pwd)"
NAME="$2"
mkdir -p "$3"; OUT="$(cd "$3" && pwd)"
TOP="${TOP_FNAME:-forward_kernel}"

mkdir -p "$OUT/verilog"
cat "$BAMBU_DIR/panda_libtech.v" "$BAMBU_DIR/$TOP.v" > "$OUT/verilog/kernel_top.sv"

# bambu before the fix in its Verilog writer (spike/devpanda-macos-testbench) wrote the address of each
# object it allocates outside the top module as an unsized decimal: `parameter MEM_var_12_0=2147483648`
# and, where the module is instantiated, `.MEM_var_12_0(2147483648)`. An unsized decimal is a signed
# 32-bit value, and a parameter without a range takes the type of its override, so an address of 2 GiB
# or more is sign-extended when it is used: 0x80000000 becomes 0xFFFFFFFF80000000. A sized literal keeps
# it as it is (docs/Addressing.md, heaps above 2 GiB). Verilog from a fixed bambu is left as it is.
sed -E "s/(MEM_var_[0-9]+_0)=([0-9]+)([,; ]|$)/\1=64'd\2\3/g; s/(\.MEM_var_[0-9]+_0)\(([0-9]+)\)/\1(64'd\2)/g" \
  "$OUT/verilog/kernel_top.sv" > "$OUT/verilog/kernel_top.sv.tmp"
mv "$OUT/verilog/kernel_top.sv.tmp" "$OUT/verilog/kernel_top.sv"

# Verilator's and verilator-sst's options are soda-benchmarks', shared with its replay of bambu's
# testbench under SST, so that both verilate bambu's Verilog the same way. This build's own: the kernel
# alone is the top, the engine drives its ports through function calls, not SST links, and a register
# the kernel never sets starts random (--x-initial unique; a new seed every run, from verilator-sst), so
# a run that passes shows the kernel does not depend on one.
OPTIONS="$SODA_ROOT/soda-benchmarks/scripts/verilator_sst_options.sh"
[ -f "$OPTIONS" ] || { echo "ERROR: $OPTIONS not found: soda-benchmarks eb8661d or later is needed" >&2; exit 1; }
. "$OPTIONS"
cmake -S "$VERILATOR_SST_SRC" -B "$OUT/build" "${VERILATOR_SST_CMAKE_OPTIONS[@]}" \
  -DVERILATOR_OPTIONS="$BAMBU_VERILATOR_OPTIONS --x-initial unique" \
  -DVERILOG_SOURCE_DIR="$OUT/verilog" \
  -DVERILOG_DEVICE="$NAME" \
  -DVERILOG_TOP="$TOP" \
  -DVERILOG_TOP_SOURCES=kernel_top.sv \
  -DENABLE_LINK_HANDLING=OFF \
  > "$OUT/cmake-config.log" 2>&1
cmake --build "$OUT/build" -j "$(sysctl -n hw.ncpu 2>/dev/null || nproc)" > "$OUT/build.log" 2>&1
# the kernel's own memory (where it allocates its heap), for the checks in configs/bambu_check.py
"$(dirname "$0")/kernel_memory.py" "$BAMBU_DIR" "$OUT/kernel_memory.json"
echo "built: $(find "$OUT/build" -name "libverilatorsst${NAME}Direct*" | head -1)"
