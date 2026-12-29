#!/usr/bin/env python3
"""Make the tables of docs/Results.md from scripts/results.sh's output.

    scripts/results_tables.py build/results/results.tsv build/results/meta.txt > tables.md

results.tsv has one row per kernel and setup: kernel, setup, status, values. The values are the kernel
cycles of each run (space-separated), and for the no-core rows also "reads writes" of the first run. The
"golden" row's values are "largest_error tolerance", then "framework tolerance_abs largest_abs_error".
A "streams<N>" row (results.sh streams) has each core's kernel cycles, the simulated time, each core's
L2 misses, and the kernels' span in ns (first start to last end); such a run has only those rows, and only
their table and the status are made.
"""
import re
import sys

KERNELS = ["atax", "bicg", "doitgen", "gemm", "gemver", "gesummv", "mvt", "symm", "syr2k", "syrk",
           "threemm", "trmm", "twomm", "anomaly_detection", "keyword_spotting", "visual_wake_words"]
FRAMEWORKS = {"pytorch": "PyTorch", "tensorflow": "TensorFlow", "tflite": "TFLite"}

rows = {}
for line in open(sys.argv[1]):
    f = line.rstrip("\n").split("\t")
    f += [""] * (7 - len(f))
    rows.setdefault((f[0], f[1]), []).append(f[2:])
meta = open(sys.argv[2]).read().strip()


def get(k, setup):
    """The cycles of each run of a setup (a list of ints), or [] if there is none or it did not pass."""
    r = rows.get((k, setup))
    if not r or r[0][0] != "PASSED":
        return []
    return [int(x) for x in r[0][1].split()]


def first(k, setup):
    c = get(k, setup)
    return c[0] if c else None


def runs(k, setup):
    c = get(k, setup)
    return " ".join("{:,}".format(x) for x in c) if c else "—"


def n(x):
    return "{:,}".format(x) if x is not None else "—"


kernels = [k for k in KERNELS if (k, "bambu") in rows] + sorted({k for k, _ in rows if k not in KERNELS})
out = ["<!-- made by scripts/results_tables.py from scripts/results.sh's output -->", "", "```text", meta, "```", ""]


def status_section():
    bad = [(k, s, r[0]) for (k, s), rs in rows.items() for r in rs if r[0] != "PASSED"]
    return ["## Status", "", "All rows passed." if not bad else
            "Did not pass: " + ", ".join("%s %s (%s)" % b for b in sorted(bad))]


streams = sorted(((k, s) for k, s in rows if s.startswith("streams")),
                 key=lambda ks: ("l2ways" in ks[1], int(re.match(r"streams(\d+)", ks[1]).group(1))))
if streams:
    base = base_rate = None
    out += ["## Streams: a copy of the program and the kernel on each core", "",
            "| Kernel | Cores | L2 ways | Simulated time | Inferences per ms | Kernels' span "
            "| Inferences per ms of the span | Kernel cycles, by core (cpu0 first) | L2 misses, by core "
            "| Slowest core against 1 core |",
            "|---|---|---|---|---|---|---|---|---|---|"]
    for k, s in streams:
        r = rows[(k, s)][0]
        cores = int(re.match(r"streams(\d+)", s).group(1))
        m = re.search(r"l2ways(\d+)", s)
        ways = m.group(1) if m else "16"
        cyc = [int(x) for x in r[1].split()] if r[0] == "PASSED" else []
        t = r[2].split()
        ms = float(t[0]) * {"s": 1e3, "ms": 1, "us": 1e-3}.get(t[1], float("nan")) if len(t) == 2 else None
        span = int(r[4]) / 1e6 if r[0] == "PASSED" and r[4] else None   # ms
        if cores == 1 and ways == "16" and cyc and base is None:
            base, base_rate = cyc[0], (1 / span if span else None)
        slow = "%+.1f%%" % (100.0 * (max(cyc) - base) / base) if cyc and base else "—"
        rate = cores / span if span else None
        rate_s = "—" if rate is None else "%.3f" % rate + (
            " (%.2f×)" % (rate / base_rate) if base_rate and cores > 1 else "")
        out.append("| %s | %d | %s | %s | %s | %s | %s | %s | %s | %s |" % (
            k, cores, ways, r[2] or "—", "%.3f" % (cores / ms) if ms else "—",
            "%.4f ms" % span if span else "—", rate_s,
            " ".join(n(c) for c in cyc) or "—", " ".join(n(int(x)) for x in r[3].split()) or "—", slow))
    out += ["", "Inferences per ms is over the whole simulation, the program's setup (loading it and mapping its "
            "pages) included; the kernels' span is from the first kernel's start to the last one's end, and its "
            "inferences per ms is against the 16-way 1-core run in brackets. The slowest core is against the "
            "16-way 1-core run too. The L2 misses are over the whole simulation, the setup included.", ""]
    print("\n".join(out + status_section()))
    sys.exit(0)

golden = {}
for k in kernels:
    r = rows.get((k, "golden"))
    err, tol = (r[0][1].split() + ["", ""])[:2] if r else ("", "")
    fw, tol_abs, abs_err = (r[0][2].split() + ["", "", ""])[:3] if r else ("", "", "")
    golden[k] = (FRAMEWORKS.get(fw, fw or "—"), err or "—", tol, tol_abs, abs_err)
with_abs = any(g[3] not in ("", "0") for g in golden.values())
out += ["## Correctness", ""]
if with_abs:
    out += ["| Kernel | Against | Largest error | Tolerance | Absolute tolerance | Largest absolute error |",
            "|---|---|---|---|---|---|"]
    out += ["| %s | %s | %s | %s | %s | %s |" % ((k,) + g[:3] + ((g[3], g[4]) if g[3] not in ("", "0") else ("—", "—")))
            for k, g in golden.items()]
else:
    out += ["| Kernel | Against | Largest error | Tolerance |", "|---|---|---|---|"]
    out += ["| %s | %s | %s | %s |" % ((k,) + g[:3]) for k, g in golden.items()]
out.append("")

out += ["## The engine against bambu's testbench", "",
        "| Kernel | bambu | ideal memory, first run | difference |", "|---|---|---|---|"]
for k in kernels:
    b, i = first(k, "bambu"), first(k, "ideal")
    out.append("| %s | %s | %s | %s |" % (k, n(b), n(i), n(i - b) if b and i else "—"))
out.append("")

sweep = [(lat, first("gemm", "sweep%d" % lat)) for lat in (0, 1, 2, 5, 10, 20)]
sweep = [(lat, c) for lat, c in sweep if c is not None]
if len(sweep) >= 2:
    (l0, c0), (l1, c1) = sweep[0], sweep[-1]
    slope = (c1 - c0) / (l1 - l0)
    exact = all(c == c0 + slope * (lat - l0) for lat, c in sweep)
    reads_writes = (rows.get(("gemm", "sweep0")) or [["", "", ""]])[0][2]
    out += ["## gemm: extra memory latency on ideal memory", "",
            "| Extra latency L (kernel cycles) | Kernel cycles |", "|---|---|"]
    out += ["| %d | %s |" % (lat, n(c)) for lat, c in sweep]
    out += ["", "Kernel cycles = %s + %s x L%s. Requests of the run (reads writes): %s." %
            (n(c0), n(int(slope)) if slope == int(slope) else "%.1f" % slope,
             " exactly, for every L" if exact else " (not exact: see the table)", reads_writes or "—"), ""]
    out += ["Extra latency per latency-bound request, (first-run cycles - %s) / %s:" % (n(c0), n(int(slope))), "",
            "| Setup | First run | Extra latency (cycles) |", "|---|---|---|"]
    for label, setup in (("no core, L1, 50 ns", "l1"), ("no core, L1, 50 ns, read size 1", "l1_readsize1"),
                         ("no core, no cache, 50 ns", "nocache"), ("Rev core", "rev"), ("Vanadis core", "vanadis")):
        c = first("gemm", setup)
        out.append("| %s | %s | %s |" % (label, n(c), "%.1f" % ((c - c0) / slope) if c else "—"))
    out.append("")

gemm_setups = []
for label, setup in (("ideal memory", "ideal"), ("no core, L1, 50 ns (read size 0)", "l1"),
                     ("no core, L1, 50 ns, read size 1", "l1_readsize1"),
                     ("no core, L1, 50 ns, kernel and L1 at 200 MHz", "l1_200MHz"),
                     ("no core, no cache, 50 ns", "nocache"),
                     ("Rev core (read size 1)", "rev"), ("Rev core, read size 0", "rev_readsize0"),
                     ("Vanadis core (read size 1)", "vanadis"), ("Vanadis core, read size 0", "vanadis_readsize0")):
    if ("gemm", setup) in rows:
        gemm_setups.append("| %s | %s |" % (label, runs("gemm", setup)))
if gemm_setups:
    out += ["## gemm in every setup", "", "| Setup | Kernel cycles per run |", "|---|---|"] + gemm_setups + [""]

out += ["## All kernels", "",
        "| Kernel | bambu | ideal | no core, L1, per run | Rev core, per run | Vanadis core, per run |",
        "|---|---|---|---|---|---|"]
for k in kernels:
    out.append("| %s | %s | %s | %s | %s | %s |" % (k, n(first(k, "bambu")), n(first(k, "ideal")),
                                                     runs(k, "l1"), runs(k, "rev"), runs(k, "vanadis")))
out.append("")
ratios = {}
for setup in ("l1", "rev", "vanadis"):
    rs = [(first(k, setup) / first(k, "ideal"), k) for k in kernels if first(k, setup) and first(k, "ideal")]
    if rs:
        lo, hi = min(rs), max(rs)
        ratios[setup] = "%.2f (%s) to %.2f (%s)" % (lo[0], lo[1], hi[0], hi[1])
out += ["First run against ideal memory: " + "; ".join("%s %s" % (s, r) for s, r in ratios.items()), ""]

ov = rows.get(("gemm", "overlap"))
if ov:
    out += ["## The core works while the kernel runs (gemm, Rev core, core cycles)", "", "```text"]
    out += [r[1] for r in ov] + ["```", ""]

print("\n".join(out + status_section()))
