#!/usr/bin/env python3
# core_cycles.py: each core's kernel cycles and L2 misses, from a statistics CSV of configs/system.py
# (--stats-file). With --per-core the OS picks which core runs which process, so this, not stdout-<pid>,
# says what each core's kernel took.
#
#   scripts/core_cycles.py stats.csv
#
# One line per core with kernel runs: the number of runs, the cycles of all of them, the fastest and slowest
# run, and the misses of the core's L2 over the whole simulation.

import csv
import sys

if len(sys.argv) != 2:
    sys.exit("Usage: core_cycles.py <stats.csv>")
rows = list(csv.DictReader(open(sys.argv[1])))
misses = {r["ComponentName"].split(".")[0]: r["Sum.u64"] for r in rows
          if r["StatisticName"] == "CacheMisses" and r["ComponentName"].endswith(".l2cache")}
cycles = [r for r in rows if r["StatisticName"] == "kernel_cycles"]
for r in sorted(cycles, key=lambda r: (len(r["ComponentName"]), r["ComponentName"])):
    if int(r["Count.u64"]):
        core = r["ComponentName"].split(":")[0]
        print("%s: %s runs, %s kernel cycles in all (%s to %s a run), %s L2 misses" % (
            r["ComponentName"], r["Count.u64"], r["Sum.u64"], r["Min.u64"], r["Max.u64"], misses.get(core, "no")))
