# The coprocessor instructions (draft spec)

The instructions a Rev program uses to drive a bambu kernel. Today the kernel coprocessor
recognises them itself (`IssueInst`, see DESIGN.md); this is the contract that stays the same if
they become a Rev extension, so that programs do not have to be rebuilt.

## Encoding

R-type, opcode custom-0 (`0b0001011`, 0x0b):

```
 31      25 24  20 19  15 14  12 11  7 6      0
 | funct7 |  rs2 | rs1  |funct3|  rd  | 0001011|
```

* `funct3` is the **kernel id**: which coprocessor kernel the instruction is for. Only id 0 is
  defined; a system with one kernel uses 0. The ids exist so that several kernels on one core can
  be added without changing the encoding (up to 8 per opcode).
* `funct7` is the operation:

| funct7 | Mnemonic | Operands | Result |
|---|---|---|---|
| 0 | `bk.arg`    | rs1 = argument number, rs2 = value | rd = 0 |
| 1 | `bk.start`  | none: starts the kernel with the arguments set, after the core's earlier stores are visible | rd = 0 |
| 2 | `bk.status` | none | rd = 0 not started, 1 running, 2 finished (every request answered) |
| 3 | `bk.cycles` | none | rd = the cycles the last run took |

Other funct7 values are reserved. The C wrappers in `sw/rev/bambu_kernel.h` emit these with `.insn`;
they pass kernel id 0.

## Ordering

* Instructions of one kernel take effect in program order: `bk.status` after `bk.start` reports
  running (or finished), never "not started".
* `bk.start` makes every store the hart has issued before it visible to the kernel.
* Nothing blocks while the kernel runs; the program polls `bk.status`.

## Status of this draft

* Implemented as above except `funct3`: the coprocessor accepts any value and treats it as id 0.
* Not yet defined: what a kernel id with no kernel behind it does (proposal: a trap or fatal error).

## For the Rev discussion on several coprocessors

Rev has one `co_proc` subcomponent slot per core, and `RevCore::SetCoProc` is fatal on a second.
Options to settle:

1. Keep one coprocessor object per core that owns several kernels and routes by kernel id (no Rev
   change beyond the id reaching the coprocessor).
2. Let Rev attach a list of coprocessors per core and route by id itself.
3. Use the other custom opcodes (custom-1..3) as a second dimension.

Whatever is chosen, the kernel id must reach the coprocessor together with the operation, and each
kernel needs its own memory range (bambu's heap is at a fixed base address today).
