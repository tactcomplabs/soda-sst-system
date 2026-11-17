#!/bin/bash
# Two different PolyBench kernels on one Vanadis core: scripts/polybench_vanadis_multi.sh with two kernels
# (B_TARGET: where the second goes, default 0x50000000).
exec "$(dirname "${BASH_SOURCE[0]}")/polybench_vanadis_multi.sh" "$@"
