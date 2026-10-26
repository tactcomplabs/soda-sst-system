#
# bambu_stats.py
#
# Switch on the statistics of the bambu kernel components and write them to a CSV file:
#
#   bambu_stats.output("stats.csv")          # once, before the components are made
#   bambu_stats.enable(kernel_component)     # the BambuKernel* (sub)component
#
# One value is added per kernel run, so each statistic's count is the number of runs, and its sum,
# min and max are what to tabulate: kernel_cycles, kernel_reads, kernel_writes, kernel_stalls,
# kernel_ignored.
#

import sst

STATS = ["kernel_cycles", "kernel_reads", "kernel_writes", "kernel_stalls", "kernel_ignored"]


def output(path):
    sst.setStatisticLoadLevel(1)
    sst.setStatisticOutput("sst.statOutputCSV", {"filepath": path, "separator": ","})


def enable(component):
    component.enableStatistics(STATS)
