# HLS generators besides bambu

Which other high-level synthesis tools could feed kernels into this system, and how to run the one that already
does, Calyx. Read it when bambu's Verilog is not what you want to study: a different scheduling style
(dynamically scheduled circuits, pipelines to a target clock), a different input language, or a second
generator to compare against on the same memory system.

The survey reflects each project's main branch, documentation and releases as of 2026-12-14. These projects
move quickly; check a tool's repository before relying on a detail here.

## Summary

Calyx is the easiest generator to put behind verilator-sst. It emits plain SystemVerilog, floating point
included, and its `go`/`done` interface is close to what `BambuKernelHost` drives, so this repository runs
Calyx kernels with `CalyxKernelHost` ([Running a Calyx kernel](#running-a-calyx-kernel)). Its weak point is the
front end: Calyx is an IR, and its C-like and Python front ends are niche or experimental.

- **Calyx**: use it for a second kernel source today. Pick it when reusing the host's interface matters most.
- **Dynamatic**: pick it when C/C++ input and dynamically scheduled circuits matter. Keep kernels integer-only
  and free of load-store queues, or the output includes VHDL.
- **XLS**: the best Verilog generator, with pipelines scheduled to a target clock. Pick it when output quality
  matters more than setup: it needs Linux, DSLX as the language and a new streaming host element.
- **CIRCT `hlstool`**: easiest to install, with prebuilt macOS binaries and documented Verilator settings. Its
  HLS flows are research code in maintenance, and it takes MLIR rather than a language.

## Requirements

A generator fits when its output can replace bambu's Verilog in the verilator-sst flow without the soda-opt →
bambu front end:

- **High-level input**: C/C++, Python, Chisel or a similar language, not hand-written RTL.
- **Plain Verilog or SystemVerilog output**: no VHDL in the design.
- **No vendor primitives**: no Xilinx or Intel IP cores, macros or simulation libraries.
- **Verilator**: the output compiles and simulates in Verilator.
- **A drivable interface**: start and finish signals plus memory or stream ports that an SST host element can
  model, as `BambuKernelHost` does for bambu.

## Comparison

| | Dynamatic | Calyx | XLS | CIRCT `hlstool` |
| --- | --- | --- | --- | --- |
| Input | C/C++ | Calyx IR; Dahlia, Allo, `calyx-py` | DSLX; C++ through XLS[cc] (experimental) | MLIR (`affine`/`scf`/`cf`) |
| Scheduling | Dynamic (dataflow) | Static or dynamic | Static pipeline to a target clock | Dynamic (Handshake) or static (Calyx) |
| Plain Verilog, no vendor parts | Integer kernels without an LSQ only | Yes, float through HardFloat | Yes, float in DSLX | Yes; float likely needs native Calyx |
| Verilator | Built-in `simulate` option | Built into `fud`/`fud2` | Works; XLS itself tests with Icarus | Documented options; used in its tests |
| SST host interface | Handshake plus memory controller | `go`/`done` plus memory ports | Ready/valid streams or fixed-latency RAM ports | Ready/valid (ESI) or `go`/`done` |
| macOS | Build from source | Build with `cargo` | Linux or Docker only | Prebuilt binaries |
| Maturity | Active research; one release, v2.0.0 (Mar 2024); main active | Active research; v0.7.1 (Feb 2024); main active | Very active; nightly builds; labelled experimental | Core very active; HLS flows in maintenance |
| License | Apache-2.0 | MIT | Apache-2.0 | Apache-2.0 with LLVM exceptions |

## Dynamatic

Dynamatic ([EPFL-LAP/dynamatic](https://github.com/EPFL-LAP/dynamatic)) emits Verilog that Verilator can
simulate, but only for integer kernels that need no load-store queue (LSQ). It compiles C/C++ through MLIR
into dynamically scheduled circuits, so latency depends on the data.

- **Verilog output**: `write-hdl --hdl verilog`; VHDL is the default. The Verilog parts are listed in
  `data/rtl-config-verilog.json` and cover integer arithmetic, the handshake units and the plain memory
  controller.
- **Verilator**: `simulate --simulator verilator` is a documented option; Verilator takes Verilog only.
- **Floating point is VHDL**: with `FPU_IMPL=flopoco` the units are `.vhd` files. With `FPU_IMPL=vivado` they
  are `.v` files that depend on `*_vivado_support.vhd` modules, and the simulate script copies Vivado's `glbl.v`.
- **The LSQ is VHDL**: even in the Verilog configuration, the Python LSQ generator is marked `"hdl": "vhdl"`.
  Dynamatic adds an LSQ when it cannot prove memory accesses independent.
- **Releases**: build from main; the one release is far behind it.
- **Host element**: kernels use elastic handshakes plus memory controller ports, which needs a host element of
  its own.

Use it for integer kernels with affine accesses, such as int8 or int32 GEMM. Float kernels and irregular
accesses would need GHDL or a VHDL-to-Verilog converter.

## Calyx

The native Calyx compiler ([calyxir/calyx](https://github.com/calyxir/calyx)) emits plain SystemVerilog with no
vendor parts and treats Verilator as a first-class simulator. It is a Rust compiler for the Calyx IR and does
not need CIRCT, although CIRCT has its own Calyx dialect.

- **Primitives**: the standard library is `.sv` files under `primitives/`: core, operators, math, pipelined,
  stallable, sync and memories. No Xilinx `xpm_` macros. The `ifdef VERILATOR` blocks only add width checks.
- **Floating point**: add, multiply, divide and square root, compare, and int↔float conversion wrap Berkeley
  HardFloat, which is plain Verilog; `primitives/float/get_hardfloat.sh` downloads it.
- **Verilator**: both drivers, `fud` and `fud2`, have Verilator stages (`fud2 --through verilator`).
- **Interface**: top-level `reset`, `go` and `done`; `go` is held high until `done` rises.
- **Memories**: a memory marked `@external` is loaded from a data file in Calyx's own flow. Calyx's docs say
  `--synthesis` makes it ports on `main`; with Calyx `e1bca4b` that also needs the `external-to-ref` pass. The
  AXI wrapper generator in `yxi/axi-calyx` targets Xilinx kernels and lacks bursts.
- **Front ends**: Dahlia (C-like loops), a systolic-array generator, TVM Relay, NTT, queues, MrXL, and
  `calyx-py` for building Calyx from Python. Allo's Calyx backend is the main Python HLS route and is
  experimental.
- **Releases**: build from main with `cargo`; the last release is far behind it.

### Running a Calyx kernel

`CalyxKernelHost` (`sodakernel.CalyxKernelHost`) runs a Calyx kernel on a memHierarchy with no core: the Calyx
counterpart of [`kernel.py`](../configs/README.md#kernelpy)'s `BambuKernelHost`. Use it to check a Calyx
kernel's RTL on a memory system, or to compare it with a bambu kernel behind the same cache and memory.

It needs a Rust toolchain (rustup, which follows Calyx's `rust-toolchain.toml`) and a Calyx checkout built with
`cargo build --release -p calyx`:

```bash
export CALYX=<calyx checkout>/target/release/calyx CALYX_LIB=<calyx checkout>
scripts/build_calyx_kernel.sh <kernel>.futil <device> build/calyx-<device>/element
sst configs/calyx_kernel.py -- --device <device> --element-dir build/calyx-<device>/element \
    --data <kernel>.futil.data --expect <kernel>.expect
```

The data and expect files are Calyx's own, the ones its tests and `fud2 -s sim.data=` take. The run prints
`CalyxKernelHost: PASSED` when the memories end as the expect file says. Calyx's
`tests/correctness/seq-mem-dot-product.futil` is a first kernel to try.

How the pieces fit, and why:

- **Memories become ports.** `build_calyx_kernel.sh` compiles with
  `-p external-to-ref -x external-to-ref:activate=true -p all -b verilog --synthesis`, so each external memory
  `m` is the ports `m_addr0`, `m_content_en`, `m_write_en`, `m_write_data`, `m_read_data` and `m_done` on
  `main`. The host finds the memories from those names.
- **Any memory latency.** The kernel waits on `m_done` before it uses `m_read_data`, so the host answers each
  request through StandardMem whenever the memory system does, with one cycle of `m_done`, and holds
  `m_read_data` until its next answer, as Calyx's `seq_mem` does.
- **Undriven write ports read as zero.** Calyx leaves the write ports of a memory the kernel never writes
  undriven, so the model is built with `--x-initial 0`. A random start, as bambu's kernels get
  ([build_kernel.sh](../scripts/build_kernel.sh)), would read as writes.
- **Layout.** `calyx_kernel.py` places each memory on a cache line of its own from 0x40000000, in the order of
  the data file, and turns the data and expect files into images in bambu's `tb_init.mem` format, which the
  host loads and checks as `BambuKernelHost` does.

What it does not do is in [Overview, Limits and open work](Overview.md#limits-and-open-work).

## XLS

XLS ([google/xls](https://github.com/google/xls)) produces the cleanest and most configurable SystemVerilog of
the four, with nothing vendor-specific in it. Its costs are elsewhere: it supports only Linux, it does not test
with Verilator itself, and its C++ front end is experimental.

- **Output**: `codegen_main` writes SystemVerilog by default, or Verilog with `--use_system_verilog=false`.
  `--generator=pipeline` schedules to `--clock_period_ps` or `--pipeline_stages`. Module name, reset style and
  input or output flops are all options.
- **Floating point**: the DSLX standard library (`apfloat.x`, `float32.x`, bfloat16) compiles to ordinary logic.
- **Verilator**: XLS's own simulation framework uses Icarus Verilog only, and its ideas page lists Verilator
  support as open. The code generator works around Verilator quirks, and the docs name Verilator as an external
  simulator for its output.
- **Interface**: stateful procs use ready/valid streaming channels with AXI-Stream stability rules. Plain
  functions become pipelines that take an input every cycle. The experimental `--ram_configurations` turns a
  channel pair into fixed-latency `addr`/`wr_data`/`we`/`re`/`rd_data` ports. There is no `go`/`done`.
- **Front ends**: DSLX, a Rust-like language for dataflow, is the mature path. XLS[cc] in `xls/contrib/xlscc`
  is the C++ front end: experimental, not in the nightly binaries, and the reason a full build can take up to
  six hours.
- **Platform**: nightly binaries are `linux-x64` only, and source builds are documented for Ubuntu 22.04 with
  Bazel; on macOS, Docker (`Dockerfile-ubuntu-22.04`) or a Linux machine.

An XLS kernel would need a host element that drives streams or fixed-latency RAM ports.

## CIRCT hlstool

CIRCT ([llvm/circt](https://github.com/llvm/circt)) is the easiest of the four to install and has the
best-documented Verilator settings, but its HLS flows are research code in maintenance. Its HLS driver,
`hlstool`, takes MLIR rather than a programming language.

- **Flows**: `--dynamic-hw` lowers `cf` → Handshake → HW → SystemVerilog, the same dynamically scheduled
  approach as Dynamatic. `--calyx-hw` lowers `scf` → Calyx → HW → SystemVerilog.
- **Maturity**: CIRCT's HLS documentation says the flows are not production-ready, and its Calyx section is
  empty. Commits to Handshake, SCFToCalyx and `hlstool` are clean-ups with no functional change.
- **Input**: the `affine`, `scf` or `cf` MLIR dialects. C/C++ needs an outside front end such as Polygeist, or
  torch-mlir for models.
- **Verilator**: `docs/VerilogGeneration.md` recommends
  `--lowering-options=locationInfoStyle=wrapInAtSquareBracket,disallowLocalVariables`, and
  `docs/ToolsWorkarounds.md` covers Verilator's latch warnings. The integration tests use Verilator when it is
  installed.
- **No vendor parts**: vendor handling exists only as optional workaround flags, such as
  `mitigateVivadoArrayIndexConstPropBug`.
- **Floating point**: SCFToCalyx translates float operations into Calyx float primitives, but CalyxToHW and
  HandshakeToHW have no float handling, so float kernels likely need the native Calyx compiler as the last
  step (not confirmed by a run).
- **Interface**: Handshake designs use ready/valid ports typed through ESI, with memories as handshaked load and
  store ports. The Calyx flow keeps `go`/`done`.
- **Platform**: each release includes `circt-full` binaries for macOS arm64 and x64, Linux and Windows.
  Kanagawa is part of CIRCT as `kanagawatool`.

## Test suites

Each project's own suite of programs shows how much of its flow is exercised on every change. Dynamatic has
the largest suite of high-level programs compiled to Verilog and simulated in CI: 71 C kernels. Calyx and CIRCT
simulate smaller suites. XLS compiles its larger DSLX designs to Verilog and through synthesis, but checks them
in its interpreter rather than in RTL simulation.

| Project | Test programs | Language | Synthesized to | RTL simulated with |
| --- | --- | --- | --- | --- |
| Dynamatic | About 100 kernels in `integration-test/`, PolyBench-style (gemm, atax, 2mm, 3mm, fir, sobel, spmv), many with float variants; 71 in the basic CI suite | C | Verilog and VHDL, both checked for each kernel | ModelSim (the default `vsim`) on a self-hosted runner, with cycle counts reported |
| Calyx | 78 correctness programs; front-end tests for Dahlia, systolic arrays, NTT, Relay and Python-built queues; HardFloat float tests | Mostly Calyx IR; Dahlia, Relay, Python | SystemVerilog through `fud2` | Verilator (21 test groups) and Icarus (13 groups), in CI's Docker image |
| XLS | 60 DSLX files in `xls/examples`; 91 in `xls/modules` (AES, zstd, RLE, ML); 14 XLS[cc] C++ examples | DSLX; C++ | SystemVerilog, then Yosys and OpenROAD for area and timing | None found for these designs: `xls_dslx_test` runs the DSLX interpreter. Codegen's own C++ tests simulate with Icarus |
| CIRCT `hlstool` | 18 Handshake kernels (dot, matmul, max, nested loops); 3 Calyx tests | MLIR | SystemVerilog through `--dynamic-hw` | Icarus through cocotb; the Calyx tests only check IR |
| Chisel (rocket-chip) | RISC-V test programs (`riscv-tests`, architecture tests) run on the generated core | Chisel for the hardware; RISC-V for the programs | SystemVerilog through `firtool` | Verilator emulator, built in rocket-chip CI |
| Chisel (BOOM, in Chipyard) | `riscv-tests` assembly tests and C benchmarks on MediumBoomV3 and MediumBoomV4, checked instruction by instruction against the Spike simulator; Dhrystone from a checkpoint; a mixed BOOM and Rocket configuration; TraceGen memory tests | Chisel for the hardware; RISC-V assembly and C for the programs | SystemVerilog through `firtool` | Verilator (`sims/verilator`), on every Chipyard pull request; 7 of its 43 generator test groups cover BOOM |

The Chisel rows are a different kind of suite: the programs run on the generated hardware rather than being
synthesized into it. Chisel's `svsim` library drives Verilator or VCS for unit tests. BOOM's own repository pins
a Chipyard commit (`CHIPYARD.hash`); its regular testing is Chipyard's CI.

Only Calyx, rocket-chip and Chipyard simulate their suites in Verilator in CI. Dynamatic's kernels are the
closest match to the PolyBench kernels this repository runs, so they would make a good shared benchmark set.

## Other options

Considered but not surveyed in detail, because they miss a requirement or are not HLS.

| Option | Why it was left out |
| --- | --- |
| AMD Vitis HLS, Intel oneAPI FPGA | Commercial; output pulls in vendor IP that Verilator cannot simulate |
| Siemens Catapult, Cadence Stratus, Microchip SmartHLS | Commercial licences; Catapult can produce portable RTL but needs `ac_` types |
| ScaleHLS, HIDA, POM | MLIR optimisers that emit HLS C++, so they need Vitis or bambu behind them |
| Allo | Python front end; its vendor-free path goes through Calyx, covered above |
| PipelineC | C subset that emits VHDL, so Verilator needs a conversion step |
| Kanagawa | Part of CIRCT; lightly used outside Microsoft |
| Original LegUp | Abandoned |
| Chisel, SpinalHDL, Amaranth, PyMTL3, Hardcaml, Clash, Bluespec | Hardware construction languages, not HLS: plain Verilog that Verilator handles, but the schedule is written by hand |

## Sources

- Dynamatic: [repository](https://github.com/EPFL-LAP/dynamatic), [releases](https://github.com/EPFL-LAP/dynamatic/releases), [backend guide](https://epfl-lap.github.io/dynamatic/DeveloperGuide/CompilerIntrinsics/Backend.html), [documentation](https://epfl-lap.github.io/dynamatic/print.html); files `data/rtl-config-verilog.json`, `docs/UserGuide/CommandReference.md`, `docs/DeveloperGuide/CompilerIntrinsics/Cosimulation.md`, `tools/dynamatic/scripts/simulate.sh`
- Calyx: [repository](https://github.com/calyxir/calyx), [documentation](https://docs.calyxir.org); files `primitives/`, `primitives/float/get_hardfloat.sh`, `fud2/scripts/verilator.rhai`, `docs/lang/data-format.md`, `docs/running-calyx/interfacing.md`, `docs/frontends/index.md`, `docs/running-calyx/fud/axi-gen.md`
- XLS: [repository](https://github.com/google/xls), [releases](https://github.com/google/xls/releases); files `README.md`, `docs_src/codegen_options.md`, `docs_src/releases.md`, `docs_src/floating_point.md`, `docs_src/interpreters.md`, `docs_src/ideas_and_projects.md`, `xls/codegen/module_builder.cc`
- CIRCT: [repository](https://github.com/llvm/circt), [releases](https://github.com/llvm/circt/releases); files `docs/HLS.md`, `docs/VerilogGeneration.md`, `docs/ToolsWorkarounds.md`, `tools/hlstool/hlstool.cpp`, `integration_test/lit.cfg.py`, `lib/Conversion/SCFToCalyx`, `lib/Conversion/CalyxToHW`, `lib/Conversion/HandshakeToHW`
- Test suites: Dynamatic [`integration-test/`](https://github.com/EPFL-LAP/dynamatic/tree/main/integration-test), `tools/integration/TEST_SUITE.cpp`, `docs/DeveloperGuide/TestingCI/IntegrationTests.md`, `.github/workflows/ci.yml`; Calyx `runt.toml`, `.github/workflows/rust.yml`; XLS `xls/examples/BUILD`, `xls/modules/zstd/BUILD`; CIRCT `integration_test/Dialect/Handshake`, `integration_test/Dialect/Calyx`; [rocket-chip](https://github.com/chipsalliance/rocket-chip) `build.sc`, `.github/workflows/mill-ci.yml`; Chisel [`svsim`](https://github.com/chipsalliance/chisel/tree/main/svsim)
- BOOM: [Chipyard](https://github.com/ucb-bar/chipyard) `.github/workflows/run-generator-tests.yml`, `.github/workflows/config/generator-tests.json`, `.github/scripts/run-generator-test.py`; [riscv-boom](https://github.com/riscv-boom/riscv-boom) `CHIPYARD.hash`, `.circleci/config.yml`
