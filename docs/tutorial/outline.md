# Tutorial outline: from a PyTorch kernel to a system with soda-sst-system

**Format:** a talk with live demos, about 57 minutes.
**Audience:** broad. Most will have RTL/HLS experience or have used other simulators; few will know SST well.
**Style:** present tense throughout, describing how things are now.

---

## 0. Title and what you'll leave with (1 min)

- By the end you'll be able to:
  - set up the repositories
  - run gemm end to end
  - run any kernel on any of the three paths
  - call a kernel from your own program
  - read the results

## 1. Why this exists (4 min)

- bambu's testbench *is* the whole simulation. It proves the RTL computes the right thing, but not that it works in a system: no memory map, no memory shared with a core, no cache or DRAM latency.
- This repository replaces the testbench with a system. A core (or a stand-in for one) sets up the buffers, starts the kernel and checks the result, and the kernel's memory requests go through a real memHierarchy.
- Framing for each part of the audience:
  - **RTL/HLS:** your testbench proves the design is correct; this shows how it behaves in a system.
  - **Simulator people:** an accelerator model with cycle-accurate RTL inside a timing simulator, not an analytical stand-in.
- Figure: `docs/img/flow_and_hosts.svg`

## 2. The landscape (4 min)

- A picture of the repositories and the hand-off between them:
  - soda-benchmarks runs torch-mlir or tf-opt, then soda-opt, then bambu, and produces a bambu output directory with `model.json`.
  - soda-sst-system takes that directory and runs it with verilator-sst, SST and memHierarchy, on no core, Vanadis or Rev.
- The `$SODA_ROOT/` directory layout; `scripts/env.sh` sets the paths.
- The forks and feature branches are kept on purpose. The README names the commit needed from each. Full table in Appendix A.
- macOS only, for now.

## 3. SST for people who know another simulator (5 min, required)

- **What SST is:** a discrete-event simulator. A Python configuration builds a graph of components, and you run it with `sst config.py -- <options>`.
- **Mapping slide:**
  - component and subcomponent ≈ a module or SimObject (a subcomponent sits in a named slot)
  - link with a latency ≈ a timed port or channel
  - element library ≈ a plugin, found on `SST_LIB_PATH`
  - memHierarchy ≈ the cache and DRAM models (`highlink` faces the core, `lowlink` faces memory)
  - statistics ≈ counters, written to CSV
- **The phases:** init happens before time starts, which is how memory images load without taking time. Finish is where the results print.
- **The two cores, one line each:**
  - Vanadis: out of order, with an MMU and an emulated Linux; takes accelerators through RoCC.
  - Rev: simple timing (a cost per instruction), no MMU; takes a coprocessor (the `Xcoproc` extension on the `coproc-ext` branch).

## 4. The flow, stage by stage (8 min), with ▶ Demo 1 running underneath

- **Start `scripts/gemm_mini.sh` from a clean `build/gemm` as this section begins.** It takes about 3 minutes.
- The stages: PyTorch → torch-mlir → soda-opt → bambu → model directory with `model.json` → `prepare_kernel.sh` → `build/<kernel>/` (`model_dir`, `element/`, `kernel_memory.json`) → SST.
- **The checks along the way, which together make the chain trustworthy:**
  - PyTorch against bambu's native run (the verdict is recorded in `model.json`)
  - bambu's own testbench
  - in SST, ideal memory = bambu's cycles − 2
- **An "HLS side" slide for the RTL/HLS people:**
  - native memory ports, not AXI (which is why C kernels don't enter this flow)
  - `NO_BRAM`: every array access becomes a memory request
  - a 5 ns schedule clock (`BAMBU_CLOCK_PERIOD`), separate from the simulation's kernel clock
  - `--testbench-style=verilog` writes the images (`tb_init.mem`, `tb_expected.mem`) the flow reads
  - build a kernel with other settings in its own work directory
- **The Verilator bridge:** the Verilated kernel becomes an SST subcomponent (the "Direct" model), whose ports its owner reads and writes.
- Switch to the terminal once or twice as stages finish.

### 4a. Map: what each step writes (2 min)

**Graphic: the `build/` tree for one kernel, colour-coded by the script that wrote each part.** This map comes back in later sections with the relevant part highlighted ("you are here").

```text
build/
├── sb/gemm/                         ← polybench_host.sh (soda-benchmarks' sb_cli experiment)
│   └── output/
│       ├── 01_tosa.mlir … 05_llvm_baseline.ll    the front end's intermediate files
│       └── bambu-devpanda-tb/baseline/        ← THE MODEL DIRECTORY (the hand-off)
│           ├── model.json                      the description; records the check against PyTorch
│           ├── forward_kernel.v, panda_libtech.v   the Verilog
│           ├── tb_init.mem, tb_expected.mem    the input image and the expected output
│           ├── 07_results.txt                  bambu's testbench: pass, cycles
│           ├── HLS_output/simulation/mem_*.dat the kernel's own memory (heap, constants)
│           └── bambu-log, HLS_output/dot, …    bambu's own output; nothing here reads it
├── gemm/                            ← THE WORK DIRECTORY (prepare_kernel.sh)
│   ├── model_dir → ../sb/gemm/output/bambu-devpanda-tb/baseline   (a link)
│   ├── element/                     the Verilated kernel as an SST library
│   │   ├── build/libverilatorsstgemmDirect.dylib
│   │   └── kernel_memory.json       where the kernel's own memory is
│   ├── kernel_data.h, kernel_globals.mem   ← gen_driver.py (polybench_rev.sh / _vanadis.sh)
│   ├── driver_rev.exe, rev_run/            ← polybench_rev.sh
│   ├── vanadis_run/driver_vanadis.exe, stdout-<pid>  ← polybench_vanadis.sh (the program's printf)
│   ├── package/  <k>_kernel.h, bambu_kernel.h, USE.txt, vanadis/   ← package_kernel.sh
│   └── example_run/, example_run_vanadis/  ← example_user.sh / example_eels.sh
├── elements/                        this repository's SST libraries: libsodakernel, libsodarev, libsodaexample
└── results/                         ← results.sh: tables.md, results.tsv, logs/, runs/, meta.txt
```

**Three points to say out loud:**
- **The model directory is the hand-off.** Everything after it reads only that directory (plus `model.json`), whatever produced it. From the whole bambu tree, the system reads five kinds of file: the Verilog, the two `.mem` images, `07_results.txt` and `mem_*.dat`. The rest is bambu's own output.
- **The work directory points back to it.** `build/<k>/model_dir` is a link, so there's one copy of the Verilog, not two.
- **The program's output isn't in the SST log on Vanadis.** The emulated OS writes it to `stdout-<pid>` in the directory the run started in, which is why the scripts run SST from inside `vanadis_run/`.

**Slide: what each script reads and writes**

| Script | Reads | Writes |
|---|---|---|
| `polybench_host.sh <k>` | the kernel's name (PyTorch source in soda-benchmarks) | `build/sb/<k>/` with the model directory, then everything `prepare_kernel.sh` writes; runs SST with no core |
| `prepare_kernel.sh <model_dir>` | a model directory, from any source | `build/<k>/model_dir` (link), `element/`, `kernel_memory.json`; `build/elements/` if needed |
| `polybench_rev.sh <k>` | `build/<k>/` | `kernel_data.h`, `kernel_globals.mem`, `driver_rev.exe`; runs in `rev_run/` |
| `polybench_vanadis.sh <k>` | `build/<k>/` | `kernel_data.h`; `vanadis_run/driver_vanadis.exe`, `stdout-*`, `stderr-*` |
| `polybench_vanadis_multi.sh <k1> <k2> …` | each `build/<k>/` | `build/multi_<k1>_<k2>…/` |
| `package_kernel.sh <k>` | `build/<k>/model_dir/model.json` | `build/<k>/package/` (Rev headers; Vanadis ones in `package/vanadis/`) |
| `example_user.sh` | `build/<k>/package/`, `examples/rev_user/*.c` | `<k>.exe`, `<k>.vanadis.exe`, `example_run/`, `example_run_vanadis/` |
| `results.sh` | every `build/<k>/` | `build/results/` (`tables.md`, `results.tsv`, `logs/`, `runs/`, `meta.txt`) |

- **Where the numbers are:** a run prints its result to the terminal. `--stats-file` writes the same per-run statistics as a CSV, and `results.sh` collects every run's log into `build/results/logs/<k>.<setup>.log`.

## 5. One engine, three owners, and how to pick a path (5 min)

- `BambuKernelEngine` turns bambu's memory ports into SST memory requests. It's the same in every setup; only its owner changes:
  - `BambuKernelHost`: no core (`configs/kernel.py`)
  - `BambuKernelRoCC`: a Vanadis core (`configs/system.py`)
  - `BambuKernelRevCoProc`: a Rev core (`configs/rev_system.py`)
- The "choose a path" table. Start with no core; add a core only if you need software in the loop. Pick Rev for the simplest setup, Vanadis for virtual memory or several kernels.
- **Map callout:** `build/gemm/` (the work directory) and the three run directories (no core runs in place; `rev_run/`, `vanadis_run/`).
- **Walk through the Demo 1 output line by line:** bambu's testbench → the PyTorch check → ideal memory → L1 (cold, then warm) → Vanadis → Rev.

## 6. ▶ Demo 2: a sweep over `--ideal-latency` (4 min)

- A no-core run on the gemm already built, at several latencies.
- Cycles grow in a straight line with latency, and the slope shows how latency-bound the kernel is.
- Optionally `--runs 3`, to show cold and warm runs.
- Add `--stats-file` once and open the CSV, so people see where the numbers live besides the terminal.

## 7. Your kernels: PolyBench and beyond (6 min)

- `polybench_host.sh <k>`, then `polybench_rev.sh <k>`, `polybench_vanadis.sh <k>` and `polybench_vanadis_multi.sh <k1> <k2> …`
- Other ways in:
  - EELS (TensorFlow) through `make model`
  - the TFLite models with a float32 interface
  - any bambu output directory, by hand
- What doesn't go in: C and AXI kernels.
- **Map callout:** the model directory is the only entry point, whichever route made it. EELS and TFLite make theirs inside soda-benchmarks' `models/`; `prepare_kernel.sh` turns any of them into `build/<k>/`. Several kernels on Vanadis write `build/multi_<k1>_<k2>…/`.
- How long things take: about 3 minutes for gemm, about 20 or 50 minutes for `results.sh`, about an hour for EELS on Vanadis, days for TFLite. **Captured output for anything long.**

## 8. A kernel from your own program and your own system (6 min)

- **Map callout:** `build/<k>/package/` is the only part of `build/` your own program needs: the header, `bambu_kernel.h` and `USE.txt` (how to build and run with it). Vanadis uses the copies in `package/vanadis/`.
- `package_kernel.sh` → `<kernel>_kernel.h`
- The C API is `<k>_run`, `<k>_start` and `bk_wait`; one source builds for both cores.
- `examples/rev_user/` on screen; optionally run one short Rev example.
- Your own SST system: `bambu_rev.add_kernel` for Rev; for Vanadis, copy the kernel parts of `configs/system.py` (see OwnSystem.md).
- The core can keep working while the kernel runs (`overlap.sh`).

## 9. What to expect: memory, errors, results (5 min)

- **The kernel's own memory:** bambu's heap sits at 0x40000000, and the program can't see it.
  - `bambu_check` catches a system that doesn't serve it, before the run.
  - `--valid-range` catches a bad argument pointer at run time.
  - `KHEAP` on Vanadis reserves the range in the program.
  - `--heap-target` moves it at run time, without a rebuild.
- **Failure messages:**
  - `judge.sh` and FAILED, FATAL or MISMATCH
  - `bambu_check: …`
  - "Rev not found"
  - delete `build/elements` after changing `REV_SRC` or `SST_ELEMENTS_SRC`
- **Map callout:** `kernel_memory.json` in `element/` is what `bambu_check` and relocation read.
- **Reading results:** the gemm-in-every-setup table (ideal, then L1, then Rev, then Vanadis); the first run is cold; runs are deterministic. `results.sh` writes a provenance block with every number.

## 10. Limits, the doc map, and Q&A (2 min plus questions)

- The limits list: Overview.md, "Limits and open work"
- The README's "I want to…" table as the place to start

---

## Appendix (handout or backup slides, not presented)

**A. Repositories, branches and minimum commits**

| Repository | Branch or version | Minimum |
|---|---|---|
| soda-benchmarks | fork `tdysart/soda-benchmarks`, `tjd-verilator-sst` | eb8661d; eb3da87 for TFLite; 9c0e7c5 for int32 |
| soda-opt | `pnnl/soda-opt` `main`, built against LLVM 19.1.5 | c1e883e |
| bambu | fork `tdysart/PandA-bambu`, `spike/devpanda-macos-testbench` | required branch |
| torch-mlir, TensorFlow | upstream; torch-mlir built in place with its venv | — |
| verilator-sst | `tactcomplabs`, `feature/mdpi-testbench-support` | e422a36 for two instances of one kernel; b4de7ce for `visual_wake_words`; 9a4f810 for runs longer than a few minutes |
| Rev | `tactcomplabs/rev`, `coproc-ext`, plus its newlib toolchain (`RVCC`) | — |
| SST core, sst-elements | 16.0, built from source | — |
| Vanadis compiler | `riscv64-elf-gcc` | — |

The `env.sh` variables: `SODA_ROOT`, `SST_HOME`, `SST_ELEMENTS_SRC`, `TORCH_MLIR_DIR`, `REV_SRC`, `RVCC`.

**B. Install notes:** SST 16.0 built from source, the Rev `coproc-ext` branch, the two RISC-V compilers. Installing the toolchain itself is covered in soda-benchmarks' `docs/ModelConversionTools.md`.

**C. The "I want to…" map from the README.**

**D. Words these docs use:** model directory, work directory, owner, host, Direct model, generic driver, the kernel's heap, device. The full SST glossary stays in Overview.md.

The captured `gemm_mini.sh` output is on the Demo 1 output slide, which doubles as the backup if the live run fails. The two map slides and the reads-and-writes table from section 4a are the handout to keep open while working.

---

## Pre-talk checklist (for the presenter, not a slide)

- The toolchain builds cleanly on the demo machine, and `env.sh` is sourced.
- `rm -rf build/gemm` so Demo 1 runs from a clean state; build anything Demo 2 or section 8 needs beforehand.
- A large terminal font, and the Demo 1 output slide ready as the backup.
- Time both demos in a dry run, and pick Demo 2's latencies.
