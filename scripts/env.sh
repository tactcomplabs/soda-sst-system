#!/bin/bash

# Put SST 16.0 (and, if present, the soda-benchmarks tools) on PATH. Source it, do not run it:
#
#   source scripts/env.sh
#
#   SODA_ROOT   directory that holds this repository and its siblings (default: the directory above
#               this repository)
#   SST_HOME    SST install (default: $HOME/SSTstable/sst16.0)
#   REV_SRC     Rev source tree, coproc-ext branch (default: $HOME/git/rev)
#   RVCC        Rev's newlib RISC-V compiler (default: the one Rev's own build uses, under ~/git/riscv-tools)

_ss_src="${BASH_SOURCE[0]-}"
[ -n "$_ss_src" ] || _ss_src="$0"
SODA_SYSTEM_ROOT="$(cd "$(dirname "$_ss_src")/.." && pwd)"
SODA_ROOT="${SODA_ROOT:-$(dirname "$SODA_SYSTEM_ROOT")}"
SST_HOME="${SST_HOME:-$HOME/SSTstable/sst16.0}"

# SST_HOME is either laid out as core-install/, elements-install/ and elements-src/ (one directory per
# part, as ~/SSTstable/sst16.0 is), or an ordinary install prefix with bin/
for d in "$SST_HOME/elements-install/bin" "$SST_HOME/core-install/bin" "$SST_HOME/bin"; do
    if [ -d "$d" ]; then PATH="$d:$PATH"; fi
done
REV_SRC="${REV_SRC:-$HOME/git/rev}"
RVCC="${RVCC:-$HOME/git/riscv-tools/riscv-gnu-toolchain/install/bin/riscv64-unknown-elf-gcc}"
export PATH SODA_SYSTEM_ROOT SODA_ROOT SST_HOME REV_SRC RVCC

# The kernel-generation tools (soda-opt, bambu, ...) come from soda-benchmarks.
[ -f "$SODA_ROOT/soda-benchmarks/scripts/soda_env.sh" ] && . "$SODA_ROOT/soda-benchmarks/scripts/soda_env.sh"
unset _ss_src d
