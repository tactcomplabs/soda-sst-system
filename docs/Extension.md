# Coprocessor instructions (draft spec)

Two layers. The first is a generic way for a Rev program to send commands to the coprocessor
attached to its core, in the encoding RoCC (Rocket Chip) uses; it knows nothing about what a
command means. The second is the command set of the bambu kernel coprocessor, which is one user of
the first. Today the kernel coprocessor recognises the instructions itself (`IssueInst`, see
DESIGN.md); this is the contract the Rev extension would implement.

## 1. Coprocessor forwarding (generic, RoCC-compatible)

### Encoding

R-type, one of the four custom opcodes, with `funct3` split into three flags as in RoCC:

```
 31      25 24  20 19  15  14  13  12  11  7 6      0
 | funct7 |  rs2 | rs1  | xd | xs1| xs2|  rd  | opcode |
```

| Field | Meaning |
|---|---|
| opcode | custom-0 `0001011` (0x0b), custom-1 `0101011` (0x2b), custom-2 `1011011` (0x5b), custom-3 `1111011` (0x7b); selects the **device** |
| funct7 | the **command**; its meaning belongs to the device |
| xs1, xs2 | the device reads `rs1`, `rs2`: the core reads them at execute and hands the values over |
| xd | the device answers, and the core writes the answer to `rd` |
| rd, rs1, rs2 | register numbers; fields whose flag is 0 are not used (write them as x0) |

Assembler form: `cop<n>.cmd rd, rs1, rs2` with `funct7` and the flags as immediates, `<n>` the
custom opcode number. Software written for RoCC (`.insn r CUSTOM_0, funct3, funct7, rd, rs1, rs2`,
the `ROCC_INSTRUCTION_*` macros) uses the same bits.

### What the core guarantees

* A source register with its flag set holds the value program order gives it when the command is
  executed (the core has resolved its dependencies).
* With `xd` set, `rd` is written like any instruction's result, and later instructions that read
  it wait for it; with `xd` clear the core does not wait for the device.
* Commands for one device reach it in program order.
* An opcode with no device behind it is an illegal instruction (Rev: its existing "failed to
  decode" fatal error).

What a command does, when it answers, and what ordering with memory it gives, is the device's
contract (section 2 for the bambu kernel).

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
* Before this, `IssueInst` took the raw instruction (replaced by a NOP), read the registers late
  and stalled the hart itself, and ignored the flag bits.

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
  address); two kernels in one system need different base addresses, which the flow does not
  provide yet.
* The current `bambu_kernel.h` and the existing `.exe` files use `funct3` = 0 for all four; the
  coprocessor ignores it today. The header would change to the flags above together with the
  extension, and programs be rebuilt once.
