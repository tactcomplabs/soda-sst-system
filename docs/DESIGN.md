# Design

## Goal

Run a SODA-generated kernel inside a system with cores, caches and memory, instead of inside its
own pure-Verilog testbench, and check that the result is still right.

## The system

```text
 core(s) ── L1 ──┐
                 ├── bus / L2 ── memory controller ── DRAM model
 kernel RTL ─────┘                   (memHierarchy)
 (verilator-sst, behind an adapter)
```

* **Cores.** Start with Miranda (a traffic generator) so the memory system can be built and
  measured without a binary. Move to Vanadis (RISC-V) once a cross-compiler and a driver program
  are in place, so a real program configures and starts the kernel.
* **Memory.** `memHierarchy`: private L1 per core, shared L2 if needed, `MemController` with a
  simple backend first and a timing DRAM backend later.
* **Kernel.** The Verilog from soda-benchmarks, wrapped by verilator-sst. An adapter
  subcomponent (the pattern in `verilator-sst/examples/accum-offload`) turns the RTL's ports into
  memory requests on the memHierarchy.

## The interface to settle first

The bambu kernel does not have a bus interface by default: it has a handful of memory ports
(`M_Rdata_ram`, `M_DataRdy`, `Mout_addr_ram`, and so on) and `start_port`/`done_port`, and the
bambu testbench plays the memory. That port set decides the adapter, so it is the first thing to
pin down. Options:

1. **Adapter over bambu's native ports** (the testbench's memory protocol, moved into an SST
   subcomponent that issues memHierarchy reads and writes). No change to the generated RTL.
   Recommended start.
2. **Generate an AXI4 or AXI-Lite top** with bambu (it has AXI interface options) and attach a
   standard AXI-to-memHierarchy bridge. Closer to real integration, but a larger step.

Either way the control side is memory-mapped: a core writes the buffer addresses and a start
register, then polls or waits for an interrupt.

## Milestones

1. Baseline memory system (done: `configs/baseline.py`).
2. One kernel (gemm, MINI) in a verilator-sst Direct build, driven by a stub core through the
   adapter against flat memory. Its result must match the cycle-count-free gold output that the
   bambu testbench already checks.
3. Same kernel behind the cache hierarchy; compare cycles with the pure testbench.
4. Vanadis core runs a driver program that sets up the data, starts the kernel and verifies it.
5. More kernels (the 13 PolyBench ones), then multiple cores and kernels sharing memory.

## Open questions

* Which interface (option 1 or 2 above).
* How `kernels/` is populated: copied Verilog, or a make target that calls soda-benchmarks.
* Where kernel data lives: the testbench loads memory images (`tb_init.mem`); the system needs the
  same images loaded into the memory controller at start.
