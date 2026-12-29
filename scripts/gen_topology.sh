#!/bin/bash
# The SST graph of each configuration, as docs/img/topology/<name>.svg, so the wiring can be read
# without reading the Python.
#
#   scripts/gen_topology.sh [name ...]      (no names: all of them)
#
# For each configuration this runs sst with --run-mode init, which builds the graph and stops, with
# --dot-verbosity=4 (the subcomponents), and scripts/dot_fold.py folds the subcomponents into their
# components and Graphviz (dot) draws it. Nothing is simulated, but a configuration reads a
# kernel's files while it is built, so the kernels used here need to exist:
#   scripts/gemm_mini.sh                          gemm
#   scripts/polybench_host.sh symm|mvt|syrk       the others of the four-kernel graph, and
#   scripts/polybench_vanadis_multi.sh gemm symm mvt syrk    its program
# Needs Graphviz (brew install graphviz). The pictures hold what the configuration builds and not
# its parameters (latencies, sizes: configs/ and docs/); regenerate them when a configuration changes.

set -u -o pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$HERE/scripts/env.sh"
command -v dot > /dev/null || { echo "gen_topology.sh: Graphviz (dot) is not installed" >&2; exit 1; }
export SST_LIB_PATH="$HERE/build/elements${SST_LIB_PATH:+:$SST_LIB_PATH}"

B="$HERE/build"
M="$B/gemm/element"
OUT="$HERE/docs/img/topology"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT"

# name -> title and configuration with its arguments (the program and run directory only need to be paths)
NAMES="baseline host host_pair vanadis vanadis_4kernels vanadis_2cores rev rev_plain"
title() {
  case "$1" in
    baseline)         echo "configs/baseline.py: a memory system and no accelerator" ;;
    host)             echo "configs/kernel.py: a kernel without a core (BambuKernelHost)" ;;
    host_pair)        echo "configs/kernel_pair.py: two kernels on one memory" ;;
    vanadis)          echo "configs/system.py: a Vanadis core with a kernel as a RoCC accelerator" ;;
    vanadis_4kernels) echo "configs/system.py: four kernels on RoCC units custom-0 to custom-3" ;;
    vanadis_2cores)   echo "configs/system.py --cores 2 --per-core: a kernel on each core" ;;
    rev)              echo "configs/rev_system.py: a Rev core with a kernel as its coprocessor" ;;
    rev_plain)        echo "configs/rev_plain.py: a Rev core alone" ;;
  esac
}
cmd() {
  case "$1" in
    baseline)         echo "$HERE/configs/baseline.py" ;;
    host)             echo "$HERE/configs/kernel.py -- --device gemm --model $B/gemm/model_dir --element-dir $M" ;;
    host_pair)        echo "$HERE/configs/kernel_pair.py -- --device gemm --model $B/gemm/model_dir --element-dir $M" ;;
    vanadis)          echo "$HERE/configs/system.py -- --exe $HERE/sw/gemm --device gemm --element-dir $M" ;;
    vanadis_4kernels) echo "$HERE/configs/system.py -- --exe $B/multi_gemm_symm_mvt_syrk/drivern.exe --device gemm --element-dir $M --kernel symm:$B/symm/element:0x50000000 --kernel mvt:$B/mvt/element:0x51000000 --kernel syrk:$B/syrk/element:0x52000000" ;;
    vanadis_2cores)   echo "$HERE/configs/system.py -- --exe $HERE/sw/gemm --device gemm --element-dir $M --cores 2 --per-core" ;;
    rev)              echo "$HERE/configs/rev_system.py -- --exe $HERE/sw/rev/gemm.exe --device gemm --element-dir $M" ;;
    rev_plain)        echo "$HERE/configs/rev_plain.py -- --exe $HERE/sw/rev/gemm.exe" ;;
  esac
}

[ "$#" -gt 0 ] && WANT="$*" || WANT="$NAMES"
rc=0
for n in $WANT; do
  [ -n "$(cmd "$n")" ] || { echo "gen_topology.sh: no configuration called $n ($NAMES)" >&2; rc=1; continue; }
  # sst stops after writing the graph if the program or the library is missing: the graph is what counts
  (cd "$TMP" && sst --run-mode init --dot-verbosity=4 --output-dot="$TMP/$n.dot" $(cmd "$n") > "$TMP/$n.log" 2>&1)
  if [ ! -s "$TMP/$n.dot" ]; then
    echo "$n: no graph (the configuration failed before it was built):" >&2; grep -E "FATAL|rror|bambu_check|not found|No such" "$TMP/$n.log" | sort -u | head -3 >&2
    echo "  (build the kernels it uses first: see the top of this script)" >&2; rc=1; continue
  fi
  # the Vanadis graphs are a long chain (core, TLB, L1, bus, L2, router, directory, memory): left to right
  # they are too wide to read at a page's width, so they go top to bottom
  case "$n" in vanadis*) dir=TB ;; *) dir=LR ;; esac
  "$HERE/scripts/dot_fold.py" "$TMP/$n.dot" "$TMP/$n.folded.dot" "$(title "$n")" "$dir" || { rc=1; continue; }
  dot -Tsvg "$TMP/$n.folded.dot" -o "$OUT/$n.svg" && echo "$OUT/$n.svg"
done
exit $rc
