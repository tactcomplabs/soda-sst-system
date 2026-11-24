#!/bin/bash
# Make a kernel's work directory from its model directory, wherever the model came from: the one way a
# kernel comes into this repository.
#
#   scripts/prepare_kernel.sh <model_dir> [work_dir]
#
#   model_dir  the kernel's model directory (docs/ModelFormat.md): bambu's output and model.json
#   work_dir   defaults to build/<name>, with the kernel's name from model.json
#
# Checks the model (scripts/model.py refuses one this repository cannot run) and writes
#
#   <work_dir>/model_dir   a link to the model directory, which the other scripts follow
#   <work_dir>/element/    the kernel's SST element (scripts/build_kernel.sh), the library the
#                          configurations load with --element-dir
#
# and builds this repository's SST elements (build/elements). The element is rebuilt when the link
# points elsewhere or model.json is newer than it.

set -e -o pipefail

[ "$#" -ge 1 ] || { echo "Usage: $0 <model_dir> [work_dir]" >&2; exit 1; }
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
MODEL="$(cd "$1" && pwd)"
python3 "$HERE/scripts/model.py" "$MODEL"
NAME="$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["name"])' "$MODEL/model.json")"
WORK="${2:-$HERE/build/$NAME}"
mkdir -p "$WORK"; WORK="$(cd "$WORK" && pwd)"

LIB="$WORK/element/build/libverilatorsst${NAME}Direct.dylib"
if [ "$(readlink "$WORK/model_dir" || true)" != "$MODEL" ]; then
  rm -rf "$WORK/element"
  ln -sfn "$MODEL" "$WORK/model_dir"
fi
if [ ! -f "$LIB" ] || [ "$MODEL/model.json" -nt "$LIB" ]; then
  "$HERE/scripts/build_kernel.sh" "$MODEL" "$NAME" "$WORK/element"
fi

# say so if Rev was not found (its coprocessors are then not built), instead of failing later
cmake_out="$(cmake -S "$HERE" -B "$HERE/build/elements" -DVERILATOR_SST_SRC="$SODA_ROOT/verilator-sst")"
grep "Rev not found" <<< "$cmake_out" || true
cmake --build "$HERE/build/elements" > /dev/null
echo "prepare_kernel.sh: $NAME in $WORK (model_dir -> $MODEL)"
