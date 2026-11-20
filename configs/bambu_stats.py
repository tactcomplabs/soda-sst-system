#
# bambu_stats.py
#
# Switch on the statistics of the bambu kernel components and write them to a CSV file:
#
#   bambu_stats.output("stats.csv")          # once, before the components are made
#   bambu_stats.enable(kernel_component)     # the BambuKernel* (sub)component
#   bambu_stats.enable_component(l1, ["CacheHits", "CacheMisses"])   # any other component, by name
#   bambu_stats.enable_component(memctrl)                              # or all of its statistics
#
# Enable statistics per component like this: enabling them by component type or for all components
# gave an empty CSV with SST 16.0. `sst-info <element>.<Component>` lists a component's statistics.
#
# One value is added per kernel run, so each statistic's count is the number of runs, and its sum,
# min and max are what to tabulate: kernel_cycles, kernel_reads, kernel_writes, kernel_stalls (requests held
# up by back pressure), kernel_stall_cycles (the cycles they waited, summed over the channels), kernel_ignored.
#

import sst

STATS = ["kernel_cycles", "kernel_reads", "kernel_writes", "kernel_stalls", "kernel_stall_cycles", "kernel_ignored"]


def output(path):
    sst.setStatisticLoadLevel(1)
    sst.setStatisticOutput("sst.statOutputCSV", {"filepath": path, "separator": ","})


def enable(component):
    component.enableStatistics(STATS)


def enable_component(component, names=None):
    """Any other component's statistics into the same CSV: the given names, or all of them."""
    if names:
        component.enableStatistics(names)
    else:
        component.enableAllStatistics()
