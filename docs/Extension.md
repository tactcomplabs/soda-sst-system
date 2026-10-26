# Coprocessor instructions (draft spec)

Two layers. The first is a generic way for a Rev program to send commands to the coprocessor
attached to its core; it knows nothing about what a command means. The second is the command set
of the bambu kernel coprocessor, which is one user of the first. Today the kernel coprocessor
recognises the encodings itself (`IssueInst`, see DESIGN.md); this is the contract that stays the
same if they become a Rev extension, so that programs do not have to be rebuilt.

## 1. Coprocessor forwarding (generic)

### Encoding

R-type, opcode custom-0 (`0b0001011`, 0x0b):

```
 31      25 24  20 19  15 14  12 11  7 6      0
 | funct7 |  rs2 | rs1  |funct3|  rd  | 0001011|
```

Assembler form: `cop.cmd rd, rs1, rs2` with `funct3` (device) and `funct7` (command) as immediates.

* `funct3` is the **device id**: which coprocessor device the command is for (up to 8 per opcode).
  A core with one device uses 0.
* `funct7` is the **command**; its meaning belongs to the device, not to the core.
* `rs1`, `rs2` are read by the core and given to the device; the device's answer, if any, is
  written to `rd` by the core (`rd` = x0 discards it).

### What the core guarantees

* `rs1` and `rs2` hold the values the program order gives them when the command is executed (the
  core has resolved its dependencies).
* `rd` is written like any instruction's result, and later instructions that read it wait for it.
* Commands for one device reach it in program order.
* A command for a device id that no device answers is an error (proposal: a fatal error naming the
  id; not implemented).

What a command does, whether it answers at once or later, and what ordering with memory it gives,
is the device's contract (section 2 for the bambu kernel).

### Status

Today, with `IssueInst`: the coprocessor sees raw instructions, must read the registers late and
stall the hart itself, and ignores `funct3` (any value means device 0). The extension would move
those duties into the core.

### For the Rev discussion on several coprocessors

Rev has one `co_proc` subcomponent slot per core, and `RevCore::SetCoProc` is fatal on a second.
Options to settle:

1. Keep one coprocessor object per core that owns several devices and routes by device id (no Rev
   change beyond the id reaching the coprocessor).
2. Let Rev attach a list of coprocessors per core and route by device id itself.
3. Use the other custom opcodes (custom-1..3) as a second dimension.

Whatever is chosen, the device id must reach the coprocessor together with the command.

## 2. The bambu kernel command set (device 0)

The kernel is a bambu-generated accelerator that runs to completion on arguments set beforehand.
The C wrappers in `sw/rev/bambu_kernel.h` emit these with `.insn`, for device id 0.

| funct7 | Name (C API) | rs1, rs2 | Result (rd) |
|---|---|---|---|
| 0 | `bk_set_arg` | rs1 = argument number, rs2 = value (a pointer, for gemm) | 0 |
| 1 | `bk_start`   | none: starts the kernel with the arguments set | 0 |
| 2 | `bk_status`  | none | 0 not started, 1 running, 2 finished (every request answered) |
| 3 | `bk_cycles`  | none | the cycles the last run took |

Other funct7 values are reserved.

* `bk_start` makes every store the hart has issued before it visible to the kernel.
* The kernel's commands take effect in program order: `bk_status` after `bk_start` reports running
  (or finished), never "not started".
* Nothing blocks while the kernel runs; the program polls `bk_status`.
* The kernel's own memory (heap, constants) is at fixed addresses from 0x40000000 (bambu's base
  address); two kernels in one system need different base addresses, which the flow does not
  provide yet.
