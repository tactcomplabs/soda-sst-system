# The model format

What this repository accepts as a kernel: a **model directory**, made by a model source (soda-benchmarks today),
holding the kernel's Verilog, the files of its interface, and a description, `model.json`. Everything here reads a
kernel through that directory and nothing else, so a model source can change how it works inside without this
repository noticing, and a new source only has to write the same directory.

Use this page when you write a model source, or change what this repository needs from one.

soda-benchmarks writes `model.json` with `sb_cli`'s `bambu-tb` backend (`make model` in an experiment). Here,
`scripts/prepare_kernel.sh <model_dir>` takes a model directory from any source: it checks it with `scripts/model.py`,
the format's one reader, and makes the kernel's work directory, which links back to it (`build/<name>/model_dir`).
`gen_kernel_api.py` and `results.sh` get the kernel's description and reference from it.

## The model directory

```text
<model_dir>/
  model.json          the description (below)
  forward_kernel.v    the files the description lists: the Verilog, and the files of its interface
  panda_libtech.v
  tb_init.mem
  tb_expected.mem
  07_results.txt
  HLS_output/simulation/mem_*.dat
```

For soda-benchmarks this is bambu's output directory (`output/bambu-devpanda-tb/baseline/`), with `model.json`
written next to the files bambu leaves there. Paths in `model.json` are relative to the directory.

## model.json

bicg, as soda-benchmarks would describe it:

```json
{
  "format": 1,
  "name": "bicg",
  "source": {
    "repository": "soda-benchmarks",
    "commit": "85df52a",
    "framework": "pytorch",
    "dataset": "MINI"
  },
  "parameters": [
    {"name": "A",  "role": "input",  "type": "float32", "shape": [42, 38], "position": 0},
    {"name": "r",  "role": "input",  "type": "float32", "shape": [42],     "position": 2},
    {"name": "p",  "role": "input",  "type": "float32", "shape": [38],     "position": 1},
    {"name": "out0", "role": "output", "type": "float32", "shape": [38],   "position": 3},
    {"name": "out1", "role": "output", "type": "float32", "shape": [42],   "position": 4}
  ],
  "reference": {"kind": "pytorch", "passed": true, "largest_error": 2.09e-07, "tolerance": 0.001},
  "interface": {
    "kind": "bambu-native",
    "top": "forward_kernel",
    "verilog": ["panda_libtech.v", "forward_kernel.v"],
    "clock_port": "clock",
    "bambu": {
      "version": "PandA 2026.11",
      "channels": 2,
      "memory_policy": "NO_BRAM",
      "device": "nangate45",
      "clock_period_ns": 5,
      "base_address": "0x40000000",
      "testbench": {"init": "tb_init.mem", "expected": "tb_expected.mem", "cycles": "07_results.txt"}
    }
  }
}
```

### The fields

| Field | Meaning | Used here by |
|---|---|---|
| `format` | the version of this format; this repository refuses a version it does not know | `scripts/model.py` |
| `name` | the kernel's name: the prefix of the C API (`bicg_run`) | `gen_kernel_api.py` |
| `source` | where the model came from. Informational: never acted on | — |
| `parameters` | one entry per argument, **in the order the kernel takes them** (`P0`, `P1`, ...) | `gen_kernel_api.py` |
| `parameters[].name` | the name in the framework, if it has one (PyTorch's `forward()` names its inputs, not its results; a TensorFlow
graph names both); otherwise `p0`, `p1`, ... for inputs and `out`, `out0`, `out1`, ... for results | the C API's parameter names |
| `parameters[].role` | `input`, `output`, or `inout` (read and written) | the C API (results last), the drivers' checks |
| `parameters[].type`, `shape` | element type (`float32`, `float64` or `int32`; others are refused) and shape; `[]` for a scalar | the C API's types and sizes (`BICG_A_ELEMS`) |
| `parameters[].position` | the argument's place in the framework's own signature, results after inputs. The C API presents the arguments in this order and hides the kernel's | `gen_kernel_api.py` |
| `reference` | **required.** The model source's check of the kernel against the framework it came from: `kind` (`pytorch`, `tensorflow`, `tflite`, ...), `passed`, `largest_error`, `tolerance` (relative above 1, absolute below), and for a quantized result also `tolerance_abs` and `largest_abs_error`: an element passes within either tolerance. This repository refuses a model without it, or with `passed` false ([why](#why-the-reference-is-required)) | `scripts/model.py`; `results.sh` reports it |
| `interface` | how the kernel connects: everything that depends on the tool that made it | below |

Every parameter is passed by address: the kernel receives a pointer and reaches the data through its memory
ports. A scalar is a one-element array (gemm's `alpha` and `beta`).

### The interface

`interface.kind` names the contract the engine drives. It is the one place a different kind of model would
change: the rest of `model.json` is the same for any source.

**`bambu-native`**, the one kind this repository runs today:

| Field | Meaning |
|---|---|
| `top` | the top module; the model library is built around it |
| `verilog` | the Verilog files, in the order Verilator reads them |
| `clock_port` | the clock input |
| `bambu.version` | `bambu --version`'s first line. Informational |
| `bambu.channels`, `memory_policy` | must be 2 and `NO_BRAM`: the engine drives two native channels, and every array must be in the system's memory ([Overview](Overview.md#the-bambu-side)) |
| `bambu.device`, `clock_period_ns` | the schedule bambu made, and so the cycle count. Informational |
| `bambu.base_address` | where bambu put the kernel's own memory; checked against `tb_init.mem` |
| `bambu.testbench` | bambu's pure-Verilog testbench: the memory before (`init`) and after (`expected`) a run, and bambu's own cycle count (`cycles`) |

The ports themselves are bambu's (`Mout_*`/`M_*`, `start_port`, `done_port`, `P0..Pn`) and are not listed: for this
kind they are fixed.

**Kinds not supported yet.** A hand-written RTL kernel, another HLS tool, or an AXI kernel would be a new
`interface.kind`, with its own fields: the names and protocol of its memory ports, how it is started and how it
says it is done, and how its memory is loaded before a run and checked after. The engine would need a driver for
that kind; `parameters`, `reference` and `source` stay as they are.

### Why the reference is required

bambu's testbench checks the Verilog against the kernel's LLVM IR compiled and run natively, so it shows only
that the Verilog does what the IR does. A mistake before the IR (arguments swapped by the outlining, a wrong
lowering, test data that hides errors, such as soda-opt's default of every input 1.0) passes that check and every
check here. Only a comparison with the framework's own result catches it, and only the model source has the
framework. So the source makes the comparison, and this repository accepts only a model that passed it.

A model source that has no framework result for a kernel cannot describe it yet. soda-benchmarks has one for its
PyTorch kernels (`torchscript.py --emit-testdata`), for the TensorFlow model EELS (`scripts/tf_testdata.py`, which
runs the frozen graph the kernel was made from) and for its TFLite models with a float interface
(`scripts/tflite_testdata.py`, which runs the `.tflite` file). Its int8-interface TFLite model and C examples have
none yet.

**Why a quantized result has an absolute tolerance.** The TFLite models are quantized inside: their float input is
quantized to int8, every layer computes in integers, and the result is dequantized. The kernel's integer arithmetic
comes from TOSA's lowering, not from TFLite's own kernels, and a quantized softmax, for one, approximates the
exponential differently and lands a step away. A relative tolerance of 1e-3 is a quarter of a step for a softmax
result (1/256), so the reference also allows two of the result's quantization steps (`tolerance_abs`).

## What is not in the description

- **The data.** The inputs and the expected results are in the interface's files (for `bambu-native`, the
  testbench's memory images). The C API and the drivers need only the layout, and the checks compare memory.
- **Anything about the system the kernel runs in:** clocks, caches, cores, where the kernel's memory is moved to.
  Those are this repository's choices, made in its configurations.
- **What this repository derives itself.** `kernel_memory.json` (the kernel's own memory, from the images) stays
  derived here, so a model source does not have to know how this repository lays out memory.

## Changing the format

A change that adds an optional field keeps `format` as it is; a reader ignores fields it does not know. A change
that removes a field, changes one's meaning, or makes one required raises `format`, and this repository says
which versions it reads.
