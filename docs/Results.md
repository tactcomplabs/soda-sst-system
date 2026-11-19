# Results

Every measurement in one place. The reasons behind the setup are in [DESIGN](DESIGN.md). The
results on moving the kernel's memory and running several kernels at once are in
[Addressing](Addressing.md), next to the mechanism they test.

**How the numbers were taken.** PolyBench MINI, float32, on PolyBench's own input data. "Kernel
cycles" are counted by the engine in the kernel's clock (1 GHz) from START to done. The three paths differ in
their whole memory system, not only the core: their settings are in
[configs, "What each configuration simulates"](../configs/README.md#what-each-configuration-simulates), and the
cross-path comparisons below compare those systems. "ideal" is the
no-core path with `--ideal-latency 0`. "host + L1" is the no-core path behind a 16 KiB L1 with 50 ns
memory. The core runs read the size the kernel asks for (`readSize` 1, their default) and run the
kernel back to back, the first run with cold caches. Small changes to a program's code move the
cycles of its first run by a fraction of a percent, so expect such differences when you rerun.

| To reproduce | Run |
|---|---|
| the gemm rows | `scripts/gemm_mini.sh` |
| a kernel's row in the 13-kernel table | `scripts/polybench_host.sh <k>`, `polybench_rev.sh <k>`, `polybench_vanadis.sh <k>` |
| the overlap table | `scripts/overlap.sh` |

## Correctness

Every kernel is checked along one chain, on the same input data:

PyTorch = bambu's native run of the lowered LLVM IR = the Verilog in Verilator = the Verilog in SST
(no core, ideal memory and behind an L1) = the Verilog on a Rev core = the Verilog on a Vanadis core.

The SST runs compare the kernel's output memory byte for byte with what bambu's native run left
(`tb_expected.mem`). `scripts/check_golden.py` ties that native run to PyTorch. Largest error against
PyTorch, with a tolerance of 1e-3:

| Kernel | Error | Kernel | Error | Kernel | Error |
|---|---|---|---|---|---|
| atax | 1.46e-07 | gesummv | 2.17e-07 | syr2k | 2.05e-07 |
| bicg | 2.09e-07 | mvt | 1.91e-07 | trmm | 2.07e-07 |
| gemm | 2.34e-07 | twomm | 1.41e-07 | symm | 2.18e-07 |
| gemver | 2.06e-07 | threemm | 1.19e-07 | doitgen | 1.32e-07 |
| | | syrk | 2.31e-07 | | |

The checks can fail: corrupting one expected value gives MISMATCH (exit status 1) in
`check_golden.py` and FAILED in the drivers. A gemm run with alpha and beta swapped gets 495 of 500
results wrong. `vadd_relu`, a kernel that is not from PolyBench, passes the same chain.

## The engine against bambu's testbench

**With ideal memory the engine's cycle count is bambu's minus 2, for all 13 kernels.** The 2 cycles are
the reset/start handshake. So the engine adds no timing of its own, and any extra cycles in the
other setups come from the memory system.

For gemm, kernel cycles are exactly 123,482 + 36,111 × L for an extra memory latency of L cycles
(L = 0, 1, 2, 5 and 20 all fit). From that, the average extra latency per request in each setup is
(cycles − 123,482) / 36,111:

| Setup | Average extra latency (cycles) |
|---|---|
| no core, L1, 50 ns memory | 4.5 |
| Rev core | 6.3 |
| Vanadis core | 9.2 |
| no core, no cache, 50 ns memory | 52 |

These differences follow from the configurations: the links between the kernel and the L1, the cache
clocks and the TLB on the Vanadis path. They were not measured hop by hop.

## gemm in every setup

Kernel cycles per run; the first run is cold:

| Setup | Runs |
|---|---|
| Ideal memory (`--ideal-latency 0`) | 123,482 123,416 123,426 |
| No core, L1, 50 ns | 286,132 273,417 272,327 273,318 |
| Rev core | 351,404 347,470 346,083 347,504 |
| Vanadis core | 455,281 425,574 425,582 |

- **The first run is the slowest wherever there is a cache**, by 1% to 7%. gemm's working set (about
  10 KiB) fits in the L1, so only the first touches miss. On Vanadis the first run also pays for the OS
  mapping each page on first touch (about 9 µs a page).
- **Even with ideal memory the runs differ slightly**, and later runs make a few fewer reads (34,542
  against 34,555). The kernel's `malloc` state stays in its memory between runs, so later runs take a
  different path through the allocator. Only the first run starts from a fresh heap, and only it
  matches bambu's testbench.
- **Read width.** Reading the full 8-byte channel (`readSize` 0) instead of the size the kernel asks for
  changes little: Rev 353,329 349,399 348,011 349,432, Vanadis 456,090 425,640 425,660.
- **Moving the kernel's memory** (`--heap-target`) changes none of these numbers.

## All 13 PolyBench kernels

Kernel cycles. bambu: its own testbench. ideal: `--ideal-latency 0`. host + L1: one run. Rev and Vanadis:
three runs, through the generic driver (gemm: the hand-written programs `sw/rev/gemm.c` and `sw/gemm.c`).

| Kernel | bambu | ideal | host + L1 | Rev core, per run | Vanadis core, per run |
|---|---|---|---|---|---|
| atax | 26,929 | 26,927 | 70,627 | 81,481 81,351 81,277 | 128,005 83,341 83,312 |
| bicg | 27,166 | 27,164 | 71,012 | 83,002 83,284 84,769 | 127,756 124,133 123,875 |
| gemm | 123,484 | 123,482 | 286,132 | 351,404 347,470 346,083 | 455,281 425,574 425,582 |
| gemver | 73,612 | 73,610 | 201,499 | 249,621 250,918 248,974 | 362,853 279,390 280,203 |
| gesummv | 10,758 | 10,756 | 29,942 | 28,341 28,320 28,299 | 36,253 31,735 31,351 |
| mvt | 27,813 | 27,811 | 73,603 | 84,893 85,421 86,302 | 131,757 126,550 126,619 |
| twomm | 134,668 | 134,666 | 304,290 | 374,591 374,868 375,732 | 480,997 462,872 452,333 |
| threemm | 188,661 | 188,659 | 418,263 | 518,203 517,935 517,907 | 648,759 628,205 627,739 |
| syrk | 191,833 | 191,831 | 408,897 | 526,234 526,709 527,222 | 662,540 598,003 597,603 |
| syr2k | 367,049 | 367,047 | 753,887 | 972,849 972,612 971,817 | 1,165,811 1,102,530 1,102,203 |
| trmm | 149,762 | 149,760 | 339,310 | 426,056 426,448 427,586 | 540,218 523,138 512,166 |
| symm | 161,286 | 161,284 | 368,238 | 462,732 461,602 462,417 | 594,759 549,146 549,888 |
| doitgen | 99,092 | 99,090 | 232,566 | 288,130 288,206 288,280 | 364,315 362,170 362,215 |

- Relative to ideal memory, a Rev core takes about 2.5 to 3.5 times the cycles, and the no-core path
  behind an L1 about 2 to 2.6 times.
- On a Rev core the three runs are nearly equal. The generic driver rewrites all the kernel's data
  before each run, so the data is already in the cache even for the first run.
- On a Vanadis core the first run is much slower for some kernels (atax 128,005 against 83,341). The OS
  maps a page on its first touch and the TLB starts cold; a Rev core has no MMU and pays neither.
- Cycle counts on real data equal those on bambu's default all-ones data: these kernels' control flow
  does not depend on the values.

## The core works while the kernel runs

`sw/rev/overlap.c` on a Rev core with the gemm kernel, in core cycles. It times some work alone, the
kernel alone (warm), and start + work + wait, for two kinds of work: `alu` (registers only) and
`mem` (streams a 4 KiB array of its own through the L1 the kernel also uses). The test fails if the
overlapped time is more than 15% above the longer of the two. A version that waits before working
fails it, so the test can fail.

| Work | work alone | kernel alone | sum | overlapped |
|---|---|---|---|---|
| alu, shorter than the kernel | 240,217 | 699,402 | 939,619 | 695,948 |
| mem, shorter than the kernel | 286,975 | 702,675 | 989,650 | 714,408 |
| alu, longer than the kernel | 720,217 | 699,402 | 1,419,619 | 720,494 |
| mem, longer than the kernel | 946,515 | 702,675 | 1,649,190 | 947,684 |

- The overlapped time is the longer of the two, to within a few cycles: whichever is shorter is hidden.
- Sharing the L1 costs about 1.7% when the kernel is the longer one (714,408 against 702,675), because
  the work's lines and the kernel's compete for 16 KiB.
