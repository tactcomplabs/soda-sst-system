# Results

Every number here comes from a run of `scripts/results.sh`, which uses the commands the other docs give
and records how it ran: one run for the 13 PolyBench kernels, and one of `scripts/results.sh tflite` for the
TFLite models and one of `scripts/results.sh streams` for several cores, each with its own record in its
section ([TFLite models](#the-tflite-models), [streams](#streams-a-kernel-on-every-core)). The reasons behind the setup are in [DESIGN](DESIGN.md). The results on moving the
kernel's memory and on several kernels at once are in [Addressing](Addressing.md), next to the mechanism they
test.

## How to reproduce them

```bash
FRESH=1 scripts/results.sh       # rebuild the 13 kernels from PyTorch, then measure everything (about 50 minutes)
scripts/results.sh               # the same on the kernels already built (about 20 minutes)
FRESH=1 scripts/results.sh tflite   # the TFLite models from TFLite, into build/results-tflite/ (days)
RESUME=1 scripts/results.sh tflite  # rerun only the jobs that did not pass, keeping the rest
scripts/results.sh streams          # anomaly_detection on several cores, into build/results-streams/anomaly_detection/ (about 3 hours)
STREAM_SETUPS="1:16 4:16 4:256" scripts/results.sh streams keyword_spotting   # keyword_spotting on 1 and 4 cores (about 3 days)
```

It writes `build/results/`: `tables.md` (the tables below, made by `scripts/results_tables.py`), `results.tsv`
(every value), `logs/` (every run's output) and `meta.txt`. A run that does not pass, or prints no result,
fails the script, and so does a kernel whose ideal-memory cycles are not bambu's less 2. The runs are
deterministic: separate runs give the same cycle counts. This page's numbers come from the run below, written by
`results.sh` into `meta.txt` exactly as shown; every kernel was rebuilt from PyTorch for it. The uncommitted changes
on top of adab99f are the commit that follows it, the one that adds this page's numbers. The bambu that ran has the
same source tree as commit 5acfe7651 of its branch. It reports revision 44c3c56 because two changes to its macOS build
(the `record_output` tool's link options, and a glibc header in its DPI library) were not yet committed; they change
nothing bambu generates:

```text
commit: adab99f (with uncommitted changes)
date: 2026-12-07 18:35 EST
sst: SST-Core Version (16.0.0)
verilator: Verilator 5.052 2026-09-05 rev vUNKNOWN-built20260905
host: Darwin arm64
RUNS: 3
kernels: atax bicg doitgen gemm gemver gesummv mvt symm syr2k syrk threemm trmm twomm
kernels rebuilt from their framework for this run: yes
soda-benchmarks: eb3da87
soda-opt: c1e883e
verilator-sst: b4de7ce
bambu: PandA 2026.11 - Revision 44c3c56a21cd1c22d28fd6377f810aef8d7ebe9d-spike/devpanda-macos-testbench
torch-mlir: 4350672
rev: 49d3aa0 (coproc-ext)
```

## What is measured

* **Kernels:** the 13 PolyBench kernels, MINI dataset, float32, on PolyBench's own input data
  (`init_array`), synthesised by the soda-benchmarks flow (bambu, nangate45, 5 ns clock period).
* **Kernel cycles** are counted by the engine in the kernel's clock: from the cycle after the start pulse until
  the kernel raises `done_port`. They leave out the reset and start handshake (2 cycles against bambu's
  testbench), the requests still in flight when the kernel signals done, and everything the core does around
  the kernel (SETARG, START, polling). They are the kernel's time, not the program's.
* **Clocks:** the kernel runs at 1 GHz in every setup, not the 200 MHz it was synthesised for
  ([configs, "The kernel's clock"](../configs/README.md#what-each-configuration-simulates)).
* **Setups:** the three paths have different memory systems, not only different cores. Their settings are in
  [configs, "What each configuration simulates"](../configs/README.md#what-each-configuration-simulates); read every
  comparison between paths as a comparison of whole systems.

| Setup | Command | Read size | Program |
|---|---|---|---|
| bambu | bambu's own testbench, in Verilator (`07_results.txt`) | 8 bytes | bambu's |
| ideal | `configs/kernel.py --ideal-latency 0 --runs 3` | 8 bytes | none |
| no core, L1 | `configs/kernel.py --mem-latency 50ns --runs 3` | 8 bytes | none |
| Rev core | `scripts/polybench_rev.sh <kernel>` (`RUNS=3`) | the kernel's | the generic driver, `sw/rev/driver.c` |
| Vanadis core | `scripts/polybench_vanadis.sh <kernel>` (`RUNS=3`) | the kernel's | the generic driver, `sw/driver.c` |

**What the first run is.** Each setup runs the kernel three times back to back, and the first run differs for a
different reason on each path. Without a core the caches start cold. On a Rev core the generic driver writes the
kernel's data just before each run, so the data is already in the L1 even for the first run. On a Vanadis core the
same is true of the data, but the first run also pays for the OS mapping each page on first touch and for a cold
TLB.

## Correctness

Every kernel is checked along one chain, on the same input data:

PyTorch = bambu's native run of the lowered LLVM IR = the Verilog in Verilator = the Verilog in SST (no core,
ideal memory and behind an L1) = the Verilog on a Rev core = the Verilog on a Vanadis core.

The last three links are exact: every SST run compares the kernel's output memory byte for byte with what bambu's
native run left (`tb_expected.mem`), and passes only with 0 bytes wrong. The first link is within a tolerance:
soda-benchmarks (its `scripts/check_golden.py`, recorded in the model's `model.json`) compares bambu's native run
with PyTorch element by element, with the error
`|bambu - PyTorch| / max(1, |PyTorch|)` (absolute below 1, relative above) against a tolerance of 1e-3.

| Kernel | Largest error | Kernel | Largest error | Kernel | Largest error |
|---|---|---|---|---|---|
| atax | 1.46e-07 | gesummv | 2.17e-07 | syr2k | 2.05e-07 |
| bicg | 2.09e-07 | mvt | 1.91e-07 | syrk | 2.31e-07 |
| doitgen | 1.32e-07 | symm | 2.18e-07 | threemm | 1.19e-07 |
| gemm | 2.34e-07 | | | trmm | 2.07e-07 |
| gemver | 2.06e-07 | | | twomm | 1.41e-07 |

Outside `results.sh`, checked once: the checks can fail (corrupting one expected value gives MISMATCH, exit status
1, in soda-benchmarks' `check_golden.py` and FAILED in the drivers), and `vadd_relu`, a kernel that is not from PolyBench, passes the
same chain (`scripts/example_user.sh` and the `polybench_*.sh` scripts).

## The engine against bambu's testbench

**With ideal memory the engine's cycle count is bambu's minus 2, for all 13 kernels**: the 2 cycles are the reset
and start handshake that kernel cycles leave out. So the engine adds no timing of its own, and the extra cycles
in the other setups are what the system around the kernel costs.

| Kernel | bambu | ideal | | Kernel | bambu | ideal |
|---|---|---|---|---|---|---|
| atax | 26,929 | 26,927 | | mvt | 27,813 | 27,811 |
| bicg | 27,166 | 27,164 | | symm | 161,286 | 161,284 |
| doitgen | 99,092 | 99,090 | | syr2k | 367,049 | 367,047 |
| gemm | 123,484 | 123,482 | | syrk | 191,833 | 191,831 |
| gemver | 73,612 | 73,610 | | threemm | 188,661 | 188,659 |
| gesummv | 10,758 | 10,756 | | trmm | 149,762 | 149,760 |
| | | | | twomm | 134,668 | 134,666 |

## How latency-bound a kernel is (gemm)

The ideal memory can add a fixed latency of L kernel cycles to every request (`--ideal-latency L`). For gemm:

| L | 0 | 1 | 2 | 5 | 10 | 20 |
|---|---|---|---|---|---|---|
| Kernel cycles | 123,482 | 159,593 | 195,704 | 304,037 | 484,592 | 845,702 |

**Kernel cycles = 123,482 + 36,111 × L, exactly, for every L.** The run makes 39,091 requests (34,555 reads, 4,536
writes), so 36,111 of them, 92%, have their latency fully exposed: the kernel waits for them. That follows from its
schedule ([DESIGN](DESIGN.md#every-array-access-is-a-memory-request-and-the-kernel-waits-for-each-answer)): no on-chip
buffers, and a request on a channel waits for its answer before the next, so only the two channels overlap.

With that slope, the average latency a setup adds to each exposed request is (first-run cycles − 123,482) /
36,111. It is an average: in a real memory system the latency varies from request to request, and the slope was
measured with the same latency on every request.

| Setup (gemm, first run) | Kernel cycles | Average added latency (kernel cycles) |
|---|---|---|
| no core, L1, 50 ns memory | 286,132 | 4.5 |
| no core, no cache, 50 ns memory (`--no-cache`) | 2,006,472 | 52.1 |
| Rev core | 352,404 | 6.3 |
| Vanadis core | 455,286 | 9.2 |

The differences between these rows are the differences between the whole systems: memory latency, links, clocks,
read width, the TLB and L2 on Vanadis, and the core's own traffic. They were not measured hop by hop.

## gemm in every setup

| Setup | Kernel cycles per run |
|---|---|
| ideal memory | 123,482 123,416 123,426 |
| no core, L1, 50 ns, read size 0 (the default) | 286,132 273,417 272,327 |
| no core, L1, 50 ns, read size 1 (`--read-size 1`) | 286,278 273,343 272,327 |
| no core, L1, 50 ns, kernel and L1 at 200 MHz (`--clock 200MHz`) | 199,886 |
| no core, no cache, 50 ns | 2,006,472 |
| Rev core, read size 1 (the default) | 352,404 353,805 352,720 |
| Rev core, read size 0 (`--read-size 0`) | 354,333 355,804 354,719 |
| Vanadis core, read size 1 (the default) | 455,286 426,046 426,041 |
| Vanadis core, read size 0 (`--read-size 0`) | 455,310 426,073 426,029 |

* **Ideal memory differs between runs too**, by a few cycles, and later runs make slightly fewer requests (34,542
  reads against 34,555): the kernel's own `malloc` state stays in its memory between runs, so later runs take a
  different path through the allocator. Only the first run starts from a fresh heap and matches bambu's testbench.
* **Read width** changes little: under 1% on every path.
* **The 200 MHz row** slows the L1 with the kernel (without a core the L1 runs at the kernel's clock), so it is not
  the kernel's clock alone. A 50 ns access costs a fifth as many kernel cycles at 200 MHz.
* **Moving the kernel's memory** (`--heap-target`) changes none of these numbers ([Addressing](Addressing.md)).

## All 13 kernels

Kernel cycles of three runs back to back.

| Kernel | bambu | ideal | no core, L1, per run | Rev core, per run | Vanadis core, per run |
|---|---|---|---|---|---|
| atax | 26,929 | 26,927 | 70,627 55,011 55,011 | 81,481 81,351 81,277 | 128,077 83,309 83,335 |
| bicg | 27,166 | 27,164 | 71,012 63,170 64,349 | 83,002 83,284 84,769 | 127,755 124,169 123,824 |
| doitgen | 99,092 | 99,090 | 232,566 223,103 223,229 | 288,130 288,206 288,280 | 364,315 362,206 362,228 |
| gemm | 123,484 | 123,482 | 286,132 273,417 272,327 | 352,404 353,805 352,720 | 455,286 426,046 426,041 |
| gemver | 73,612 | 73,610 | 201,499 190,184 192,778 | 249,621 250,918 248,974 | 362,853 279,319 280,119 |
| gesummv | 10,758 | 10,756 | 29,942 20,534 20,445 | 28,341 28,320 28,299 | 36,253 31,735 31,351 |
| mvt | 27,813 | 27,811 | 73,603 65,021 65,625 | 84,893 85,421 86,302 | 131,757 126,514 126,632 |
| symm | 161,286 | 161,284 | 368,238 359,931 358,566 | 462,732 461,602 462,417 | 594,758 549,092 549,839 |
| syr2k | 367,049 | 367,047 | 753,887 751,176 751,241 | 972,849 972,612 971,817 | 1,165,810 1,102,591 1,102,193 |
| syrk | 191,833 | 191,831 | 408,897 402,710 404,794 | 526,234 526,709 527,222 | 662,538 598,002 597,609 |
| threemm | 188,661 | 188,659 | 418,263 405,319 405,373 | 518,203 517,935 517,907 | 648,758 628,139 627,740 |
| trmm | 149,762 | 149,760 | 339,310 331,932 331,202 | 426,056 426,448 427,586 | 540,217 523,080 512,104 |
| twomm | 134,668 | 134,666 | 304,290 292,454 290,642 | 374,590 374,868 375,732 | 480,996 462,872 452,323 |

* **Against ideal memory**, the first run takes 2.05 (syr2k) to 2.78 (gesummv) times as many cycles without a core
  behind the L1, 2.63 (gesummv) to 3.39 (gemver) on a Rev core and 3.18 (syr2k) to 4.93 (gemver) on a Vanadis core.
* **The first run on the no-core path** is the cold one: the third run is 0.4% (syr2k) to 32% (gesummv) faster. gesummv's first run is even
  slower there than on a Rev core (29,942 against 28,341), because on Rev the driver has just written the data into
  the L1; its later runs on the no-core path (20,534) are much faster than Rev's.
* **On a Vanadis core the first run** is much slower for some kernels (atax 128,077 against 83,309): page mapping
  and a cold TLB, which a Rev core, with no MMU, does not have.
* **Cycle counts do not depend on the data:** with soda-opt's default all-ones testbench data they are the same
  (checked by hand, not by `results.sh`), since these kernels' control flow does
  not depend on the values.

## The core works while the kernel runs

`sw/rev/overlap.c` (`scripts/overlap.sh`) on a Rev core with the gemm kernel. Times are **core cycles** (`rdcycle`,
the core at 2.0 GHz; the kernel at 1 GHz, so a kernel cycle is two core cycles). It times some work alone, the
kernel alone (warm), and start + work + wait, for two kinds of work: `alu` (registers only) and `mem` (streams a
4 KiB array of its own through the L1 the kernel also uses). The test fails if the overlapped time is more than 15%
above the longer of the two; a version that waits before working fails it.

| Work | work alone | kernel alone | sum | overlapped |
|---|---|---|---|---|
| alu, shorter than the kernel | 240,217 | 699,402 | 939,619 | 695,948 |
| mem, shorter than the kernel | 286,975 | 702,525 | 989,500 | 714,437 |
| alu, longer than the kernel | 720,217 | 699,402 | 1,419,619 | 720,494 |
| mem, longer than the kernel | 946,515 | 702,528 | 1,649,043 | 947,662 |

* The overlapped time is the longer of the two, to within a few cycles: whichever is shorter is hidden.
* Sharing the L1 costs about 1.7% when the kernel is the longer one (714,437 against 702,525), because the work's
  lines and the kernel's compete for 16 KiB.

## The TFLite models

`anomaly_detection`, `keyword_spotting` and `visual_wake_words`, from soda-benchmarks' `models/tflite`
([Overview](Overview.md#the-bambu-side)), measured by `scripts/results.sh tflite` into `build/results-tflite/`
in the same setups as the PolyBench kernels, with one run in each (`RUNS=1`): `visual_wake_words` alone takes
days on a Vanadis core. The kernel may run 1 billion cycles (`MAX_CYCLES`), not the configurations' 200 million,
which `visual_wake_words` exceeds on a core. Their reference is TFLite's interpreter, and a result passes within two quantization steps
as well as within the tolerance ([ModelFormat](ModelFormat.md#why-the-reference-is-required)).

Their record, written by `results.sh` into `meta.txt` exactly as shown. The first run measured every row but
`visual_wake_words` on the cores, which reached the configurations' 200 million cycles on Rev; the resumed run
measured those two with the higher limit:

```text
commit: cbebd67
date: 2026-12-08 12:00 EST
sst: SST-Core Version (16.0.0)
verilator: Verilator 5.052 2026-09-05 rev vUNKNOWN-built20260905
host: Darwin arm64
RUNS: 1
kernels: anomaly_detection keyword_spotting visual_wake_words
kernels rebuilt from their framework for this run: no
soda-benchmarks: eb3da87
soda-opt: c1e883e
verilator-sst: 9a4f810
bambu: PandA 2026.11 - Revision 44c3c56a21cd1c22d28fd6377f810aef8d7ebe9d-spike/devpanda-macos-testbench
torch-mlir: 4350672
rev: 49d3aa0 (coproc-ext)
resumed: 2026-12-20 17:25 EST, rerun: visual_wake_words:cores; commit f0b5088, verilator-sst 9a4f810, RUNS 1, MAX_CYCLES 1000000000
```

### Correctness

Along the same chain as the PolyBench kernels, with TFLite's interpreter in place of PyTorch. The SST runs are exact
against bambu's native run; the first link compares bambu's native run with TFLite.

| Kernel | Largest error | Tolerance | Absolute tolerance (two quantization steps) |
|---|---|---|---|
| anomaly_detection | 0 | 0.001 | 1.74381 |
| keyword_spotting | 0.00781 | 0.001 | 0.0078125 |
| visual_wake_words | 0 | 0.001 | 0.0078125 |

`keyword_spotting` passes on the absolute tolerance: its largest error is two quantization steps of its output,
where TOSA's integer softmax rounds differently from TFLite's.

### Kernel cycles

One run in each setup. With ideal memory the engine's count is bambu's minus 2 for all three, as for PolyBench.

| Kernel | bambu | ideal | no core, L1 | Rev core | Vanadis core |
|---|---|---|---|---|---|
| anomaly_detection | 1,122,039 | 1,122,037 | 3,680,766 | 5,049,289 | 5,642,474 |
| keyword_spotting | 13,740,649 | 13,740,647 | 45,795,001 | 61,811,266 | 67,190,929 |
| visual_wake_words | 43,165,223 | 43,165,221 | 150,896,076 | 200,642,674 | 209,752,064 |

* **Against ideal memory**, a run takes 3.28 (anomaly_detection) to 3.50 (visual_wake_words) times as many cycles
  without a core behind the L1, 4.50 (keyword_spotting) to 4.65 (visual_wake_words) on a Rev core and 4.86
  (visual_wake_words) to 5.03 (anomaly_detection) on a Vanadis core. Without a core and on Rev that is more than
  any PolyBench kernel's first run (at most 2.78 and 3.39); on Vanadis it is close to gemver's 4.93.
* **`visual_wake_words` on a core** runs past 200 million cycles, the configurations' default limit, which is why
  `results.sh tflite` raises it to 1 billion.

## Streams: a kernel on every core

MLPerf Tiny models on several Vanadis cores with `--per-core` ([configs/README](../configs/README.md#systempy)):
each core runs its own copy of the program, which drives its own copy of the kernel, so the cores compete only for
the path to memory (the router and the directory). It answers how much the cores cost each other, and so how far
streams scale throughput. Two models with different memory behaviour: anomaly_detection has more than three times
keyword_spotting's L2 misses in a kernel a twelfth as long, so it shows what page placement can cost;
keyword_spotting's data fits its L2s whatever the placement.

### anomaly_detection

Measured by `scripts/results.sh streams` into `build/results-streams/anomaly_detection/`,
with one run in each stream (`RUNS=1`), from the run below; the uncommitted changes on top of 407dff8 are the commit
that adds these numbers:

```text
commit: 407dff8 (with uncommitted changes)
date: 2026-12-10 11:13 EST
sst: SST-Core Version (16.0.0)
verilator: Verilator 5.052 2026-09-05 rev vUNKNOWN-built20260905
host: Darwin arm64
RUNS: 1
stream setups (cores:L2 ways): 1:16 2:16 4:16 1:256 4:256
kernels: anomaly_detection
kernels rebuilt from their framework for this run: no
soda-benchmarks: eb3da87
soda-opt: c1e883e
verilator-sst: 9a4f810
bambu: PandA 2026.11 - Revision 44c3c56a21cd1c22d28fd6377f810aef8d7ebe9d-spike/devpanda-macos-testbench
torch-mlir: 4350672
rev: 49d3aa0 (coproc-ext)
```

| Kernel | Cores | L2 ways | Simulated time | Inferences per ms | Kernels' span | Inferences per ms of the span | Kernel cycles, by core (cpu0 first) | L2 misses, by core | Slowest core against 1 core |
|---|---|---|---|---|---|---|---|---|---|
| anomaly_detection | 1 | 16 | 15.726 ms | 0.064 | 5.6425 ms | 0.177 | 5,642,466 | 10,504 | +0.0% |
| anomaly_detection | 2 | 16 | 17.5196 ms | 0.114 | 5.6657 ms | 0.353 (1.99×) | 5,641,971 5,641,387 | 10,503 10,503 | -0.0% |
| anomaly_detection | 4 | 16 | 22.3717 ms | 0.179 | 7.2788 ms | 0.550 (3.10×) | 7,256,295 5,724,644 5,653,917 5,646,222 | 14,057 10,687 10,503 10,503 | +28.6% |
| anomaly_detection | 1 | 256 | 15.7259 ms | 0.064 | 5.6425 ms | 0.177 | 5,642,468 | 10,504 | +0.0% |
| anomaly_detection | 4 | 256 | 20.9125 ms | 0.191 | 5.6781 ms | 0.704 (3.97×) | 5,652,987 5,652,120 5,647,162 5,642,619 | 10,504 10,504 10,504 10,504 | +0.2% |

The slowest core is against the 16-way 1-core run. Two throughputs are given: over the whole simulation, the
program's setup (loading it and mapping its pages) included, and over the kernels' span, from the first kernel's
start to the last one's end, with the speedup against one core in brackets. The L2 misses are over the whole
simulation, the setup included.

* **The shared path to memory costs almost nothing:** with the 256-way L2s, four streams' kernels are within 0.2%
  of one alone, and two streams are the same as one with either L2.
* **Page placement can cost a core much more:** with the default 16-way L2 (1024 sets, 64 KiB, so 16 page colours)
  one core's kernel took 28.6% longer, with a third more L2 misses than the others. Which physical pages each
  process gets is up to Vanadis's OS; when a process's pages crowd a few colours its lines evict each other. With
  256 ways the L2 has 64 sets, one page's worth, so placement cannot cause conflicts, and all four cores have the
  same misses as one core. Use `--l2-ways 256` (`L2_WAYS=256` in `scripts/polybench_vanadis.sh`) to measure the
  streams without this effect, and the default to see what placement can do.
* **Throughput:** over the kernels' span, two streams give 1.99 times one stream's inferences per ms, and four
  give 3.97 times with 256-way L2s, 3.10 with 16-way ones, where the slow core sets the span. Over the whole
  simulation the four give only 2.8 to 3.0 times, because the setup, which every stream does before its kernel
  starts, takes longer with more cores (about 10 ms on one, 15 ms on four). Use the span to compare kernels and
  memory systems, and the whole simulation for what a program that starts, infers once and stops would see.

### keyword_spotting

Measured by `STREAM_SETUPS="1:16 4:16 4:256" scripts/results.sh streams keyword_spotting` into
`build/results-streams/keyword_spotting/`, with one run in each stream (`RUNS=1`), from the run below. Each kernel
is about 12 times as long as anomaly_detection's, so it is run on one and four cores only:

```text
commit: c9e07b6
date: 2026-12-11 17:00 EST
sst: SST-Core Version (16.0.0)
verilator: Verilator 5.052 2026-09-05 rev vUNKNOWN-built20260905
host: Darwin arm64
RUNS: 1
stream setups (cores:L2 ways): 1:16 4:16 4:256
kernels: keyword_spotting
kernels rebuilt from their framework for this run: no
soda-benchmarks: eb3da87
soda-opt: c1e883e
verilator-sst: 9a4f810
bambu: PandA 2026.11 - Revision 44c3c56a21cd1c22d28fd6377f810aef8d7ebe9d-spike/devpanda-macos-testbench
torch-mlir: 4350672
rev: 49d3aa0 (coproc-ext)
```

| Kernel | Cores | L2 ways | Simulated time | Inferences per ms | Kernels' span | Inferences per ms of the span | Kernel cycles, by core (cpu0 first) | L2 misses, by core | Slowest core against 1 core |
|---|---|---|---|---|---|---|---|---|---|
| keyword_spotting | 1 | 16 | 69.3247 ms | 0.014 | 67.1907 ms | 0.015 | 67,190,712 | 3,055 | +0.0% |
| keyword_spotting | 4 | 16 | 72.9039 ms | 0.055 | 67.2377 ms | 0.059 (4.00×) | 67,189,704 67,194,456 67,190,424 67,190,640 | 3,055 3,056 3,056 3,056 | +0.0% |
| keyword_spotting | 4 | 256 | 72.9039 ms | 0.055 | 67.2377 ms | 0.059 (4.00×) | 67,189,704 67,194,456 67,190,424 67,190,640 | 3,055 3,056 3,056 3,056 | +0.0% |

* **Four streams scale fully:** every core's kernel is within 0.01% of one alone, and over the kernels' span four
  streams give 4.00 times one stream's inferences per ms. Over the whole simulation they give 3.80 times; the
  setup is about 2 ms on one core and 5.6 ms on four, small beside a 67 ms kernel.
* **The L2's ways make no difference here:** the 16-way and 256-way runs are the same to the cycle. Each core misses
  in its L2 only on the first touch of each line (3,055 misses, the same as one core alone), so no line is ever
  evicted and the page colours cannot matter. Placement costs a stream only when its data crowds the L2, as
  anomaly_detection's does.
