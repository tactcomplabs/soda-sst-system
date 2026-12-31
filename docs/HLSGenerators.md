# HLS generators besides bambu

A survey of the high-level synthesis tools that could feed kernels into the verilator-sst flow instead of
soda-opt and bambu, with how to run a kernel from [Calyx](#running-a-calyx-kernel) or [CIRCT](#running-a-kernel-from-circt). It stands on its own: the rest of this
repository's documentation covers the bambu flow and only points here for those two.

The survey reflects each project's main branch, documentation and releases as of 2026-12-14. These projects
move quickly; check a tool's repository before relying on a detail here.

## Summary

Kernels from two of these run here, without a core and on a Rev or a Vanadis core: Calyx's
([how](#running-a-calyx-kernel)) and CIRCT's ([how](#running-a-kernel-from-circt)). For integer kernels CIRCT is the
easier of the two to write for: it takes loops over arrays in MLIR and finds the schedule itself. Calyx's compiler has
floating point, but its input is a schedule written by hand or made by a front end, and those are niche or experimental.

- **Calyx**: pick it for floating point, or to write the hardware's schedule yourself.
- **Dynamatic**: pick it when C/C++ input and dynamically scheduled circuits matter. Keep kernels integer-only
  and free of load-store queues, or the output includes VHDL.
- **XLS**: the best Verilog generator, with pipelines scheduled to a target clock. Pick it when output quality
  matters more than setup: it needs Linux, DSLX as the language and a new streaming host element.
- **CIRCT `hlstool`**: pick it for integer kernels that exist as MLIR or are easily written in it. It is the easiest to
  install, with prebuilt binaries, and part of LLVM. Its HLS flows are research code in maintenance, without
  floating point, and it takes MLIR rather than a language.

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

`CalyxKernelHost` runs a Calyx kernel on a memHierarchy with no core, as `BambuKernelHost` does for a bambu
kernel. It needs a Rust toolchain (rustup) and a Calyx checkout built with `cargo build --release -p calyx`:

```bash
export CALYX=<calyx checkout>/target/release/calyx CALYX_LIB=<calyx checkout>
scripts/build_calyx_kernel.sh <kernel>.futil <device> build/calyx-<device>/element
sst configs/array_kernel.py -- --device <device> --element-dir build/calyx-<device>/element \
    --data <kernel>.futil.data --expect <kernel>.expect [--no-cache] [--mem-latency 50ns]
```

The data and expect files are Calyx's own test files; the run prints `CalyxKernelHost: PASSED` when the
memories end as the expect file says. Calyx's `tests/correctness/seq-mem-dot-product.futil` is a first kernel
to try.

`tests/calyx_test.sh` does all of this for that kernel, an integer GEMM (`examples/calyx_gemm`, also on a Rev and a Vanadis core)
and a systolic array (`examples/calyx_systolic`), with and without a cache, and checks the results and cycle counts. Run
it after changing the C++, the scripts, or the version of Calyx. It looks for the checkout in `calyx` beside this
repository (`CALYX_LIB` for another place) and prints the commands to make one if it is missing.

- **Memories as ports**: the build compiles with `external-to-ref`, so each external memory `m` is the ports
  `m_addr0`, `m_content_en`, `m_write_en`, `m_write_data`, `m_read_data` and `m_done` on `main`.
- **Any memory latency**: the kernel waits on `m_done`, so the host answers whenever the memory system does.
- **`--x-initial 0`**: Calyx leaves a read-only memory's write ports undriven, and a random value there would
  read as writes.
- **Memories that must answer at once**: a kernel on a fixed schedule with `comb_mem` memories, as Calyx's systolic
  arrays are, cannot wait for a memory system. Give it buffers of its own and load them first, as the
  [systolic array](#a-systolic-array) here does.
- **Not handled**: memories of more than one dimension, and non-integer data.

#### On a Rev core

Use it when a program should start the kernel on data of its own. The kernel is a coprocessor of the core, started by
the same instructions as a bambu kernel ([HOWTO-Rev](HOWTO-Rev.md) has what Rev needs), and its arguments are the
addresses of its memories, in the order the kernel declares them. `build_calyx_kernel.sh` also writes
`<device>_kernel.h` in the element directory, with `<device>_run` and `<device>_start` for the program. Calyx's
kernels have no memory of their own, so nothing has to be reserved or moved.

```bash
$RVCC -march=rv64gc -static -O1 -I<element> -Isw/rev -I$REV_SRC/common/syscalls -o prog.exe prog.c
SST_LIB_PATH=build/elements sst configs/rev_system.py -- --exe prog.exe --device <device> --element-dir <element>
```

`examples/calyx_gemm/gemm_rev.c` is a program to copy. For a memory wider than C's integers (more than 64 bits) the
header takes a `void *`: point it at an array of the program's own type, aligned to the memory's width. In a system of your own, `bambu_rev.add_array_kernel` takes the
place of `add_kernel`.

#### On a Vanadis core

Use it for a core with an MMU, a deeper cache hierarchy or several cores, or to put kernels from bambu and Calyx in one
system. The kernel is a RoCC accelerator of the core ([HOWTO-Vanadis](HOWTO-Vanadis.md) has what Vanadis needs). The
program and the generated header are the ones for Rev; only the compiler flags and the `sw/` files differ:

```bash
riscv64-elf-gcc -march=rv64imafd -mabi=lp64d -O1 -mno-relax -nostdlib -static -ffreestanding -I<element> \
    -Isw/vanadis -Isw -T sw/link.ld -Wl,--no-warn-rwx-segments -o prog.exe sw/crt0.S prog.c
SST_LIB_PATH=build/elements sst configs/system.py -- --exe prog.exe --device <device> --element-dir <element>
```

- **No option says it is Calyx's**: the configurations see it from the `kernel_arguments.json` in the element directory.
- **With other kernels**: each `--kernel DEVICE:ELEMENT_DIR` is one more on the same core, up to four, from any of the tools.
  `examples/calyx_gemm/two_tools.c` runs bambu's GEMM and Calyx's at the same time. Only bambu's need memory reserved.
- **Set arguments with the header or `bk_set_arg`**: Vanadis also runs accelerator instructions of a mispredicted path,
  and these functions hold them back ([DESIGN](DESIGN.md#on-vanadis-a-rocc-accelerator-on-the-processor-bus-before-the-tlb)).
  That costs about 45 core cycles per argument (12 tiles of the array that loads B by rows, with and without it), less
  when the arguments are set while the kernel runs for longer than that.
- **A bad pointer below 4 GiB is not caught**: the check only knows the 32-bit range. The kernel reads whatever the MMU
  gives it, and the result is wrong.

#### An integer GEMM from three generators

The same loop (20 x 25 x 30, 32-bit integers): hand-scheduled in Calyx (`examples/calyx_gemm`), as MLIR loops through
CIRCT's `hlstool` (`examples/circt/gemm.mlir`), and compiled from C by bambu. Kernel cycles, with Calyx `e1bca4b` and
CIRCT 1.166.1. `tests/calyx_test.sh` and `tests/circt_test.sh` check their columns but the first row, which was measured
by hand, as bambu's column was. On the cores it is the first run; the later ones differ by at most 5 cycles.

| Setup | Calyx | CIRCT | bambu |
| --- | --- | --- | --- |
| ideal memory (Calyx and CIRCT: in plain Verilator) | 98,664 | 80,123 | 34,020 |
| no core, L1, 50 ns | 234,044 | 155,002 | 110,825 |
| Rev core | 270,164 | 191,122 | 147,520 |
| Vanadis core | 287,178 | 208,123 | not measured |
| no core, no cache, 50 ns | 1,006,164 | 927,122 | 906,520 |

Calyx's and CIRCT's make the same 30,500 reads and 500 writes, and the slower the memory, the less the kernel matters.
The table says what these kernels do, not what the tools can: Calyx's is one schedule without pipelining, and CIRCT's has
one set of flags.

#### A systolic array

Use it to see what a kernel with many requests in flight does to a memory system: the GEMMs above have one or two.
`examples/calyx_systolic/gen_systolic.py` takes the array Calyx's own generator writes and adds what it needs to run on
a memory system: buffers, a lane per row and column that loads them, and a lane per row that stores the result. All
lanes run at once, each with one request in flight, so the default 8 x 8 array has up to 16. `--rows`, `--cols` and
`--depth` set the size; `--load` and `--store` set how many bits a lane reads or writes per request, 32 by default and up
to 512, a cache line. `--beta`, a power of two, makes it A x B + beta x C, with C's rows as arguments before the
result's; it takes up to 6 more cycles behind the L1. `--alpha` multiplies the product by a constant. `--b-rows` loads B
by rows, a whole row of the tile per request, so that a row-major B needs no copy; each of its rows is then an argument.
The generator needs a Python with numpy, such as torch-mlir's:

```bash
<python with numpy> examples/calyx_systolic/gen_systolic.py build/systolic      # CALYX_LIB as above
scripts/build_calyx_kernel.sh build/systolic/systolic.futil systolic build/systolic/element
sst configs/array_kernel.py -- --device systolic --element-dir build/systolic/element \
    --data build/systolic/systolic.futil.data --expect build/systolic/systolic.expect [--l1-requests 1]
```

Each row of A, column of B and row of the result is a memory of its own. A row-major A is therefore one array in
memory, and B has to be stored by columns.

An 8 x 8 result with a depth of 32 and 32-bit requests, against the GEMM of `examples/calyx_gemm` at that size (`--ni 8 --nj 8 --nk 32`).
`tests/calyx_test.sh` checks the array's column; the GEMM's was measured by hand.

| Setup, no core | Systolic array | GEMM | GEMM / array |
| --- | --- | --- | --- |
| L1, 50 ns | 712 | 33,218 | 47 |
| L1 that takes one request a cycle | 898 | 35,250 | 39 |
| no cache, 50 ns | 2,410 | 136,900 | 57 |

- **Where the gain comes from**: 64 multipliers instead of one, and 512 reads instead of 4,160, since the buffers keep
  what the GEMM reads again. The GEMM also scales its result and adds a third matrix, a small part of its time.
- **Memory is most of what is left**: the array itself runs for about depth + rows + cols + 4 cycles, 52 here. The rest
  is loading and storing, which wider requests shorten.
- **What the memory system allows**: by default memHierarchy's L1 takes any number of requests a cycle, which suits 16
  lanes better than hardware would; `--l1-requests` limits it. The memory (`simpleMem`) starts one request a cycle, though
  its help says any number, and has any number in flight.

The same array with wider requests. `tests/calyx_test.sh` checks the first row and, but for the one-request L1, the last;
the others were measured by hand.

| Bits per load / store | Reads + writes | L1, 50 ns | L1, one request a cycle | no cache, 50 ns |
| --- | --- | --- | --- | --- |
| 32 / 32 | 512 + 64 | 712 | 898 | 2,410 |
| 64 / 64 | 256 + 32 | 512 | 602 | 1,250 |
| 128 / 128 | 128 + 16 | 412 | 454 | 670 |
| 256 / 256 | 64 + 8 | 358 | 376 | 376 |
| 512 / 256 | 32 + 8 | 338 | 344 | 260 |

- **Behind the L1 the gain flattens**: wider requests save hits, not misses, and every width misses on the same lines.
  128 bits has most of it.
- **With no cache it does not**: each request costs a trip to memory, so the time follows the number a lane makes. At a
  line per request the L1 only adds to the trip, since each line is used once.
- **Width is free in the model**: neither the L1 nor the memory takes longer for 64 bytes than for 4.

`examples/calyx_systolic/systolic_rev.c` runs the array from a program on a Rev core, with any width. It has an argument
per row and column, 24 for 8 x 8, so the program sets them in a loop with `bk_set_arg` instead of calling the header's
function. It also counts core cycles, so the core needs Zicntr:

```bash
$RVCC -march=rv64gc -static -O1 -Isw/rev -I$REV_SRC/common/syscalls -o systolic.exe examples/calyx_systolic/systolic_rev.c
SST_LIB_PATH=build/elements sst configs/rev_system.py -- --machine RV64GC_Zicntr_Xcoproc \
    --exe systolic.exe --device systolic --element-dir build/systolic/element
```

The kernel runs at 1 GHz and the core at 2 GHz. The call is from the first argument to the end of the wait: the first of
three runs sets the arguments, the second only starts and waits. `tests/calyx_test.sh` checks the kernel cycles of the
first and last row; the rest were measured by hand.

| Bits per load / store | Kernel cycles | Core cycles, first call | Core cycles, second call |
| --- | --- | --- | --- |
| 32 / 32 | 587 | 1,552 | 1,245 |
| 64 / 64 | 331 | 1,039 | 732 |
| 128 / 128 | 202 | 781 | 474 |
| 256 / 256 | 134 | 646 | 339 |
| 512 / 256 | 108 | 595 | 288 |

The same product computed on the core takes about 43,700 core cycles (`-O1`), and the Calyx GEMM of this size 36,804
kernel cycles.

- **Fewer cycles than without a core**: the program has just written the data, so it is in the L1 and nothing misses.
  Data that is not would cost what the table above shows, or more.
- **Width keeps paying here**: with no misses, the time follows the number of requests.
- **The call has a price of its own**: setting 24 arguments adds about 300 core cycles, more than a wide kernel runs for.
  Set them once when the data stays where it is.

##### A whole GEMM in tiles

`examples/calyx_systolic/gemm_tiled_rev.c` does the 20 x 25 x 30 GEMM of the table further up on the 8 x 8 array, in 12
tiles; build and run it as `systolic_rev.c`. It is a program to copy when a kernel is smaller than the problem. It starts
from plain row-major matrices, as bambu's kernel does, so the core has work of its own: it packs A and B for the array
before the tiles, and takes the product out of its padding and adds 2 x C after them. With a kernel generated with
`--beta 2`, `-DKERNEL_ADDS_C` leaves that last part to the kernel, which writes the result where it belongs.
`-DA_IN_PLACE` with it also leaves A where it is, so only B is packed. `-DB_BY_ROWS` with both, for a kernel generated
with `--alpha 3 --beta 2 --b-rows`, leaves B where it is as well. The program runs on a Vanadis core too.

Core cycles at 2 GHz, the third of three runs (`-O1`), measured by hand; `tests/calyx_test.sh` checks the kernel cycles
of all but the 32-bit rows after the first. The other kernels' are twice their kernel cycles on Rev, without the call.

| | Pack | Tiles | Finish | Whole GEMM |
| --- | --- | --- | --- | --- |
| array, 32-bit requests (7,742 kernel cycles) | 26,592 | 16,365 | 22,678 | 65,635 |
| array, 512 / 256-bit requests (2,042 kernel cycles) | 26,592 | 4,959 | 22,678 | 54,229 |
| array that adds C, 32-bit requests (7,626 kernel cycles) | 26,821 | 16,758 | 360 | 43,939 |
| array that adds C, 512 / 256-bit requests (1,830 kernel cycles) | 26,821 | 5,464 | 360 | 32,645 |
| the same, A in place, 32-bit requests (7,535 kernel cycles) | 15,635 | 16,287 | 352 | 32,274 |
| the same, A in place, 512 / 256-bit requests (1,640 kernel cycles) | 15,635 | 4,869 | 352 | 20,856 |
| the same, B by rows, 32-bit requests (7,138 kernel cycles) | 3 | 15,236 | 62 | 15,301 |
| the same, B by rows, 512 / 256-bit requests (1,650 kernel cycles) | 3 | 4,952 | 62 | 5,017 |
| bambu's GEMM (147,520 kernel cycles) | | | | 295,040 |
| Calyx's GEMM (270,164 kernel cycles) | | | | 540,328 |
| the core alone | | | | 337,897 |

- **The core's own work is the first thing to remove**: in the first row it is three quarters of the time, and the array
  could be infinitely fast without gaining more than a quarter. Each step after it takes work from the core, not from the
  array: together they gain 11 times with the widest requests, where widening them had gained a sixth.
- **Wide requests pay once the core is out of the way**: 3 times between the last two array rows, a sixth between the first two.
- **Kernel cycles alone mislead here**: they say the array is 19 to 90 times faster than bambu's GEMM in every row; the
  whole GEMM goes from 4.5 to 59 times faster.
- **Not the same hardware**: the array has 64 multipliers, the other two kernels 1 each. The next section makes the array
  smaller.
- **Tiles that overlap instead of padding**: when the kernel writes the result itself, the last tiles start early enough
  to end with the matrix, and compute some elements twice. That only works because C is an input of its own: a kernel
  that added to the result in place would add twice.
- **Reading A in place**: a row of A has 30 elements and the array reads 32. The two past its end are multiplied by the
  zeros B is filled up with, so they do not count, but the kernel does read them: the program needs memory it may read
  after the last row. The scaling by 3 moves to B, which is copied anyway.
- **Reading B by rows**: each row has a pointer of its own, so any distance between rows will do, and the two rows B does
  not have point to zeros. It costs a register for each row, a request for each row (24 more in flight), and 56
  arguments instead of 32.
- **The program's path changes the count a little**: Rev puts it on the program's stack, so a longer path moves the stack
  to other cache lines. The same kernel took up to 74 kernel cycles more, about one miss. The numbers here are from paths
  as long as the test's; the same path always gives the same number.
- **Set the next tile's pointers while this one runs**: the kernel takes its arguments when it starts, so that is safe.
  Setting them between the runs (`-DSET_BETWEEN`) adds 900 to 2,600 core cycles to the tiles. That is 2 to 6% of the whole
  while the core packs, but 16 to 38% with B by rows. Even so, in the last row a third of the time is the core's: 1,650
  kernel cycles are 3,300 of the 4,952 core cycles.

##### The same GEMM with fewer multipliers

How much of that is the array, and how much its size? The same program and generator with `--rows` and `--cols` 1 and 2
(`-DROWS=1 -DCOLS=1 -DDEPTH=32` for the program), against bambu's GEMM with its one multiplier and two memory channels of
32-bit accesses. All with C added in the kernel and A in place; whole GEMM in core cycles, the third of three runs,
measured by hand. `tests/calyx_test.sh` checks the kernel cycles of the first 2 x 2 row.

| Array | Multipliers | Bits per load / store | B | Whole GEMM | bambu / array |
| --- | --- | --- | --- | --- | --- |
| 1 x 1 | 1 | 32 / 32 | columns | 481,224 | 0.6 |
| 1 x 1 | 1 | 512 / 32 | columns | 119,464 | 2.5 |
| 2 x 2 | 4 | 32 / 32 | columns | 142,773 | 2.1 |
| 2 x 2 | 4 | 64 / 64 | rows | 74,881 | 3.9 |
| 2 x 2 | 4 | 512 / 64 | rows | 32,863 | 9.0 |
| 8 x 8 | 64 | 32 / 32 | columns | 32,274 | 9.1 |
| 8 x 8 | 64 | 512 / 256 | rows | 5,017 | 59 |
| bambu's GEMM | 1 | 32 / 32 | | 295,040 | 1 |

- **On equal terms bambu's kernel is faster**: 1.6 times, with one multiplier and 32-bit requests on both sides. The array
  loads a tile, computes and stores, one after the other, and a lane waits for each answer before its next request.
- **Four multipliers gain 3.4 times over one**, which puts the array 2.1 times ahead of bambu's kernel with four times its
  multipliers. With 32-bit requests both small arrays spend most of a tile loading it.
- **Wide requests matter more than multipliers at this size**: one multiplier with 512-bit loads beats four with 32-bit
  ones. bambu's kernel has no such requests, so those rows compare memory interfaces, not generators.
- **bambu from C, not from PyTorch**: this is the kernel bambu makes of the plain loop in C. The one from the PyTorch model
  has 3 multipliers and takes 200,806 kernel cycles, 401,612 core cycles.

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
  approach as Dynamatic. `--calyx-hw` lowers `scf` → Calyx → HW → SystemVerilog. Only the first is used here.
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
- **Floating point**: `--dynamic-hw` refuses it (`unsupported data type 'f32'`). SCFToCalyx translates float operations
  into Calyx float primitives, but CalyxToHW has no float handling, so float kernels likely need the native Calyx
  compiler as the last step (not confirmed by a run).
- **Interface**: Handshake designs use ready/valid ports, with memories as handshaked load and store ports. The Calyx
  flow keeps `go`/`done`.
- **Platform**: each release includes `circt-full` binaries for macOS arm64 and x64, Linux and Windows.
  Kanagawa is part of CIRCT as `kanagawatool`.

### Running a kernel from CIRCT

Use it for an integer kernel you have as MLIR loops, or can write as such: there is no schedule to give. Unpack
`circt-full-shared-<platform>.tar.gz` of a [release](https://github.com/llvm/circt/releases) (1.166.1 is the one tested)
in `circt` beside this repository, or set `CIRCT` to its `bin` directory.

```bash
scripts/build_circt_kernel.sh examples/circt/gemm.mlir circtgemm build/circt-gemm/element
python3 examples/calyx_gemm/gen_gemm.py build/circt-gemm       # the data and the expected result
sst configs/array_kernel.py -- --device circtgemm --element-dir build/circt-gemm/element \
    --data build/circt-gemm/gemm.futil.data --expect build/circt-gemm/gemm.expect [--no-cache] [--mem-latency 50ns]
```

From there on it is as for a Calyx kernel. The data files have the same format, with an integer argument given as
`--scalar NAME=VALUE`. `<device>_kernel.h` has `<device>_run` and `<device>_start`, and the commands for
[Rev](#on-a-rev-core) and [Vanadis](#on-a-vanadis-core) are the same, as is running it beside kernels from other tools.
`tests/circt_test.sh` runs all of it.

- **What a source may have**: one function that returns nothing, with arrays of 8, 16, 32 or 64-bit integers, of any
  number of dimensions but a fixed size, and integers of those widths as arguments. The build script stops on others and
  says why. An array is row-major in memory, as in C, and the C arguments are named as in the MLIR.
- **One array, one place**: the kernel takes different arguments to be different arrays, and keeps no order between them.
  Do not pass overlapping arrays if one of them is written.
- **Any memory latency**: each load and store in the source is a port with up to 4 requests in flight (the owners'
  `queueSize`), answered in order. Where a load needs an earlier store to the same array, the circuit waits for it (`examples/circt/running_sum.mlir`).
- **Store ports are split**: `hlstool` makes a store's address and data one struct port, which verilator-sst does not
  read, so the build script runs CIRCT's `hw-flatten-io` pass between two calls of `hlstool`.
- **Buffering**: the script passes `--buffering-strategy=cycles`. `hlstool`'s default puts a buffer on every connection:
  the same results, and 525,579 cycles instead of 80,123 for the GEMM on ideal memory. `HLSTOOL_FLAGS` replaces the flag.
- **The GEMM against the other generators'**: [the table](#an-integer-gemm-from-three-generators).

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
