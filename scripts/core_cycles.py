#!/usr/bin/env python3
# core_cycles.py: the kernel cycles of each core's kernels, from a statistics CSV of configs/system.py
# (--stats-file). With --per-core the OS picks which core runs which process, so this, not stdout-<pid>,
# says what each core's kernel took.
#
#   scripts/core_cycles.py stats.csv
#
# One line per core and RoCC unit with runs: the number of runs, the cycles of all of them, and the
# fastest and slowest run.

import csv
import sys

if len(sys.argv) != 2:
    sys.exit("Usage: core_cycles.py <stats.csv>")
rows = [r for r in csv.DictReader(open(sys.argv[1])) if r["StatisticName"] == "kernel_cycles"]
for r in sorted(rows, key=lambda r: (len(r["ComponentName"]), r["ComponentName"])):
    if int(r["Count.u64"]):
        print("%s: %s runs, %s kernel cycles in all (%s to %s a run)" % (
            r["ComponentName"], r["Count.u64"], r["Sum.u64"], r["Min.u64"], r["Max.u64"]))
