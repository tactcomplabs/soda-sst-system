# A coprocessor of your own on Rev: `SumCoProc`

An example of Rev's `RevMemCoProc` base class (Rev repository, `include/RevMemCoProc.h`,
`documentation/CoProcessors.md`), and of a use of the generic coprocessor instructions
([`docs/Extension.md`](../../docs/Extension.md)), with no bambu in it. `SumCoProc` sums an array of 32-bit words in the
program's memory, reading it through a memory port of its own, while the core goes on with other
work. Use it as a template.

```bash
scripts/example_memcoproc.sh
# sum on the coprocessor 8796574480384, on the core 8796574480384; the core polled 27 times while it ran
# PASSED
```

It needs Rev's `coproc-ext` branch built and installed, and Rev's newlib toolchain; the kernel flow
is not needed.

## The three pieces

| File | What it is |
|---|---|
| `SumCoProc.{h,cpp}` | the coprocessor: an SST subcomponent (library `sodaexample`, built by CMake with Rev) |
| `sum.c` | the program: `.insn` wrappers for the four commands, and the core's own work while it waits |
| `system.py` | the SST configuration: a Rev core, the coprocessor and its memory interface on one bus in front of one L1 |

## What `RevMemCoProc` gives you, and what you write

`SumCoProc` derives from `RevMemCoProc`. The base class loads the memory interface from the
subcomponent slot `memory`, registers the coprocessor's own clock (the `clock` parameter, passed to
the base constructor) and gives the interface that clock, routes the interface's responses to
`HandleMemory`, and forwards `init`, `setup`, `complete` and `finish` to the interface. Rev calls
those on its coprocessor, SST only on top-level components, so without the forwarding a memory
interface in a coprocessor never takes part in memHierarchy's init phases ("cannot find a
destination for address").

You write:

* **`Command(cmd, result)`**: the instructions. With the `Xcoproc` extension the core reads the
  source registers named by `cmd.xs1` and `cmd.xs2`, calls `Command`, and writes `result` to `rd` if
  `cmd.xd`; `funct7` is `cmd.funct7`. SETARRAY stores the arguments, STATUS and RESULT answer at
  once, START only records that it was given.
* **`ClockTick`** (once per core cycle): begins a START. It first makes the core's stores visible to
  the coprocessor, whose port is a different one: a fence in the core's memory controller, then a
  read through it, which comes back only after everything queued before has been sent. This is the
  one thing about two ports on one cache that a program cannot do for itself.
* **`MemClock`** (the coprocessor's own clock): issues one 8-byte read per cycle, up to
  `maxOutstanding` in flight.
* **`HandleMemory`**: adds up what comes back, and deletes the response.
* `IssueInst` returns false: the instructions come through the extension, not as unknown ones.

## The program and the configuration

The instructions are custom-0 with `funct3` = `{xd, xs1, xs2}`: SETARRAY `.insn r 0x0b, 3, 0, ...`
(reads rs1 and rs2), START `0, 1`, STATUS and RESULT `4, 2` and `4, 3` (write `rd`). The program
starts the coprocessor, does its own work polling STATUS, and compares the result with one computed
on the core. It must not write the array while the coprocessor reads it (the interface has no
interlock).

The configuration needs what any Rev coprocessor with a memory port needs: `"enableCoProc": 1` and
`"enableMemH": 1` on the core, `"machine": "[0:RV64GC_Xcoproc]"`, the coprocessor as the core's
`co_proc` subcomponent with the memory interface in its `memory` slot, and that interface on the same
bus (or cache) as the core's.
