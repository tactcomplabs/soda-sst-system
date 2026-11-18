# Rev coprocessor spike

*Historical: the first spike, since superseded by `BambuKernelRevCoProc` and Rev's `Xcoproc`
extension ([docs/Extension.md](Extension.md), [docs/DESIGN.md](DESIGN.md)). It still runs, with the plain `RV64GC` machine and
the coprocessor claiming the instructions itself (`IssueInst`).*

A spike for running bambu kernels as a Rev coprocessor with their own memory port. It uses no
kernel yet: `src/rev/RevSpikeCoProc.*` is a `RevCoProc` with a few custom-0 instructions (store,
load, count of unanswered requests, sync), `configs/rev_spike.py` joins its memory interface and
the Rev core's to one L1, and `sw/rev/spike.c` checks both directions.

```bash
(cd sw/rev && make)
REV_EXE=sw/rev/spike.exe sst configs/rev_spike.py     # PASSED: 0 wrong
```

Needs a Rev with the `coproc-init` change (below; it is in the `coproc-ext` branch too), built and installed, and Rev's
newlib toolchain (`RVCC`, default `~/git/riscv-tools/...`).

## What it shows

* **A second memory port works.** The coprocessor has its own `StandardMem` interface on a bus
  beside the Rev core's (`RevBasicMemCtrl`), both into one L1 and memory controller. The core's
  writes are seen by the coprocessor's reads and the coprocessor's writes by the core's, at the
  same addresses (Rev passes its virtual addresses straight to memHierarchy).
* **A result can go back in `rd`.** The coprocessor marks `rd` busy when the instruction is
  decoded (`ExternalDepSet`) and writes it and releases it when the data arrives; the core's next
  instruction that reads it waits. No status record in memory is needed, unlike on Vanadis.
* **The coprocessor learns that the core's stores are done with SYNC**: a fence in the core's
  memory controller plus a read through it; the read completes only after everything the core had
  queued has. Rev's controller dispatches in order, so this works without any acknowledgement for
  writes.

## What had to be got right

* **Rev did not forward `init`/`setup`/`finish` to its coprocessor.** SST calls them only on
  top-level components, so a memory interface inside a `RevCoProc` never took part in
  memHierarchy's init phases ("cannot find a destination for address ..."). Fixed in Rev, branch
  `coproc-init` of `~/git/rev` (one commit on `d10816c`, which equals `origin/devel`):
  `RevCPU::init/setup/finish` call the coprocessors', as they already do for the NIC and the
  memory controller. A proxy component that forwards them also works but was dropped for this.
  The rebuilt library is installed in `~/git/rev/src`; the previous one was a build of devel.
* **`rd` must not be a source of the same instruction.** The core turns a coprocessor
  instruction into a NOP, does not hazard-check its sources, and the coprocessor's own pending
  mark on `rd` looks like a dependency on a source that is the same register, so it would wait for
  itself forever. The coprocessor refuses it ("use an early-clobber output"); inline assembly uses
  `"=&r"`. Outstanding writers of a register are counted, so the busy mark is released only when
  the last one is done.
* **No stdio on Rev.** newlib's `printf` calls `brk(0)` to find the current break, which Rev
  treats as out of memory. Programs use Rev's own wrappers (`syscalls.h`: `rev_write`).

## Not shown

* The ordering hazards the SYNC and the unanswered-request count guard against did not occur: the
  program still passes with either removed (`-DNO_SYNC`, `-DNO_WAIT`), so these timings do not
  prove they are needed. They stay as the safe way to order the two ports.
* No kernel: the engine (`BambuKernelEngine`) still talks to `StandardMem` directly, which is
  exactly what a Rev coprocessor with its own port can do, so it should move over as it is; the
  half-cycle clocking the kernel needs would come from the coprocessor registering its own clock.
* Addressing for a kernel: its heap at 0x40000000 has to be a valid segment of the Rev program.
  Rev's `mmap` at a fixed address only succeeds inside the free heap segment, which is
  `maxHeapSize` (default a quarter of `memSize`) above the program's static data, so
  `maxHeapSize` has to grow or the kernel be synthesised with a lower `--base-address`. The
  coprocessor's own port bypasses Rev's segment checks. This corrects the Rev paragraph of
  [Addressing.md](Addressing.md), which blamed `memSize`.

## Superseded

The spike reads the source registers of a command when it runs the command, not when it is
decoded; the core runs on and may have changed them by then (gemm's six SETARGs all saw the loop's
last values). `BambuKernelRevCoProc` first stalled the hart after the decode to take the operands
at once; it now uses Rev's `Xcoproc` extension, where the core reads the operands at execute and
writes `rd` itself ([docs/Extension.md](Extension.md)), and that, with `RevMemCoProc` for the memory port
(examples/rev_memcoproc), is the one to copy from; the spike's stores happen to run promptly.
