# Coprocessor instructions

Two layers. The first is a generic way for a Rev program to send commands to the coprocessor
attached to its core, in the encoding RoCC (Rocket Chip) uses; it knows nothing about what a
command means. The second is the command set of the bambu kernel coprocessor, which is one user of
the first. Rev implements the first layer as the `Xcoproc` extension (branch `coproc-ext`), and the
kernel coprocessor the second; "Status" below lists where the implementation differs from the text.
A kernel on a Vanadis core uses Vanadis's own RoCC instructions instead: [section 3](#3-on-a-vanadis-core-the-rocc-command-set).

## 1. Coprocessor forwarding (generic, RoCC-compatible)

### Encoding

R-type, one of the four custom opcodes, with `funct3` split into three flags as in RoCC:

```
 31      25 24  20 19  15  14  13  12  11  7 6      0
 | funct7 |  rs2 | rs1  | xd | xs1| xs2|  rd  | opcode |
```

| Field | Meaning |
|---|---|
| opcode | custom-0 `0001011` (0x0b), custom-1 `0101011` (0x2b), custom-2 `1011011` (0x5b), custom-3 `1111011` (0x7b); selects the **device** (here: the coprocessor a command is for; not the kernel name that `--device` gives the configurations) |
| funct7 | the **command**; its meaning belongs to the device |
| xs1, xs2 | the device reads `rs1`, `rs2`: the core reads them at execute and hands the values over |
| xd | the device answers, and the core writes the answer to `rd` |
| rd, rs1, rs2 | register numbers; fields whose flag is 0 are not used (write them as x0) |

Mnemonic (as Rev prints it; GNU as does not know it): `cop<n>.cmd`, `<n>` the custom opcode
number. Programs emit the instruction with `.insn`. Software written for RoCC (`.insn r CUSTOM_0, funct3, funct7, rd, rs1, rs2`,
the `ROCC_INSTRUCTION_*` macros) uses the same bits.

### What the core guarantees

* A source register with its flag set holds the value program order gives it when the command is
  executed (the core has resolved its dependencies).
* With `xd` set, `rd` is written like any instruction's result, and later instructions that read
  it wait for it; with `xd` clear the core does not wait for the device.
* Commands for one device reach it in program order.
* An opcode with no device behind it is an error (Rev: a fatal error naming the opcode; with the
  extension not enabled, Rev's "failed to decode" error).

What a command does, when it answers, and what ordering with memory it gives, is the device's
contract (section 2 for the bambu kernel).

Two coprocessors in this repository use it: the bambu kernel (section 2) and `SumCoProc`, the
example of a coprocessor of your own (`examples/rev_memcoproc`), which defines its own commands.

### How this compares

* **RoCC** (Rocket Chip, Chipyard, Spike, Gemmini; Vanadis has one): the same encoding and
  guarantees; a device is bound to the custom opcodes it handles; the accelerator has its own
  memory port into the hierarchy, as the kernel does here.
* **CV-X-IF** (OpenHW CORE-V): different mechanism, same intent: the coprocessor sees the raw
  instruction and accepts or rejects it, with issue, commit and result channels. Rev's `IssueInst`
  is closer to this. Here the core decodes the instruction (the extension), which is what lets it
  read operands and write `rd` itself.
* Only four devices per core (one per custom opcode). More would need a device id in the upper
  bits of `funct7`, at the cost of fewer commands per device.

### Status

Implemented for Rev in the `coproc-ext` branch of `tactcomplabs/rev`: the extension `Xcoproc`
(`RV64GC_Xcoproc` in the `machine` string; one table entry per custom opcode, mnemonics
`cop0.cmd` .. `cop3.cmd`), and `RevCoProc::Command(cmd, result)` for the device. Differences from
the text above:

* The answer is taken when the instruction executes: `Command()` returns it at once. A device
  whose answer comes later would need the core to hold `rd` (not implemented).
* The decoder keeps the program's funct3 and funct7 for these opcodes; a device sees them as
  `RevCoProcCmd` (the command, the flags, the source values, the hart, the memory object).
* An opcode with no device answering (`Command()` returns false, or the core has no coprocessor)
  stops the simulation with an error.
* The alternative, a coprocessor taking the raw instruction through `IssueInst`, is why the extension exists
  ([DESIGN](DESIGN.md#on-rev-a-coprocessor-driven-by-the-xcoproc-extension)).

### For the Rev discussion on several coprocessors

Rev has one `co_proc` subcomponent slot per core, and `RevCore::SetCoProc` is fatal on a second.
Options to settle:

1. Keep one coprocessor object per core that owns several devices and routes by opcode (no Rev
   change beyond the opcode reaching the coprocessor).
2. Let Rev attach a list of coprocessors per core, each declaring the opcodes it handles (as
   Chipyard's `OpcodeSet`), and route by opcode itself.
3. Add a device id in `funct7` for more than four devices.

Whatever is chosen, the opcode (and any device id) must reach the coprocessor with the command.

## 2. The bambu kernel command set (custom-0)

The kernel is a bambu-generated accelerator that runs to completion on arguments set beforehand.
The C wrappers in `sw/rev/bambu_kernel.h` emit these with `.insn`.

| funct7 | Name (C API) | flags | rs1, rs2 | Result (rd) |
|---|---|---|---|---|
| 0 | `bk_set_arg` | xs1 xs2 | rs1 = argument number, rs2 = value (a pointer, for gemm) | none |
| 1 | `bk_start`   | none | none: starts the kernel with the arguments set | none |
| 2 | `bk_status`  | xd | none | 0 not started, 1 running, 2 finished (every request answered) |
| 3 | `bk_cycles`  | xd | none | the cycles the last run took |

So `funct3` is `011` for `bk_set_arg`, `100` for `bk_status` and `bk_cycles`, `000` for
`bk_start`. Other funct7 values are reserved.

* `bk_start` makes every store the hart has issued before it visible to the kernel.
* The kernel's commands take effect in program order: `bk_status` after `bk_start` reports running
  (or finished), never "not started".
* Nothing blocks while the kernel runs; the program polls `bk_status`.
* The kernel's own memory (heap, constants) is at fixed addresses from 0x40000000 (bambu's base
  address); two kernels in one system each need their own, which relocation gives without rebuilding
  ([Addressing](Addressing.md#relocating-the-kernels-memory)). On Rev it does not arise: a core takes one
  coprocessor.
* `sw/rev/bambu_kernel.h` emits exactly the encodings above. A program must use them: with `funct3` = 0 (`xd` clear),
  `bk_status` would not write `rd`.

## 3. On a Vanadis core: the RoCC command set

Vanadis has its own RoCC interface, so the kernel on a Vanadis core (`BambuKernelRoCC`, or `CalyxKernelRoCC` or `CirctKernelRoCC`)
is not the `Xcoproc` extension above. The program uses the same `bk_*` functions (`sw/vanadis/bambu_kernel.h`), on these
instructions. The opcode selects the RoCC unit, and with it the kernel: custom-0 to custom-3 for units 0 to 3
(`BK_UNIT`).

| funct7 | Command | rs1 | rs2 | Effect |
|---|---|---|---|---|
| 0 | SETARG | argument number (in the kernel's order) | value | sets the argument; a number beyond the kernel's stops the simulation |
| 1 | START | — | — | starts the kernel on the arguments set; START while it runs stops the simulation |
| 2 | SETSTATUS | address of the status record | — | where the unit writes the kernel's state |

Every instruction uses `rd = x0`, and nothing comes back in a register: Vanadis writes a RoCC response into
the physical register numbered like the ISA register, which after renaming belongs to another register
([DESIGN](DESIGN.md#on-vanadis-a-rocc-accelerator-on-the-processor-bus-before-the-tlb)). Instead the unit writes a
16-byte status record in the program's memory, `{uint32 state; uint32 reserved; uint64 cycles}`: state 1 when
the kernel starts, then 2 and the kernel's cycles when it finishes. `bk_start` issues SETSTATUS, clears the
record and starts the kernel, and `bk_wait` polls the record with loads. Those loads go through the same processor bus, TLB and L1
as the kernel's requests, which a Rev core's `bk_status` instruction does not do.

SETARG and START must not be issued on a mispredicted path, nor START before the program's stores are out. `bk_set_arg`
and `bk_start` take care of it (`bk_gate`; [DESIGN](DESIGN.md#on-vanadis-a-rocc-accelerator-on-the-processor-bus-before-the-tlb)
says why). A program that emits the instructions itself, as `sw/driver.c` does with `sw/rt.h`'s macros, has to.

A new command needs a case in `KernelRoCC::execute` (`src/KernelRoCC.cpp`) and a function in
`sw/vanadis/bambu_kernel.h`; keep `rd = x0`.
