//
// KernelRevCoProc.h
//
// The part of a kernel's Rev coprocessor that does not depend on the tool that made the kernel: the core's commands
// and the order of a START after the core's stores. BambuKernelRevCoProc and ArrayKernelRevCoProc (Calyx's
// and CIRCT's) derive from it,
// make their KernelEngine and give it here.
//
// The commands are custom-0 instructions of Rev's Xcoproc extension (docs/Extension.md): funct7 the
// command, funct3 = { xd, xs1, xs2 }. The core reads the operands and writes rd itself; this class
// gets them in Command(). Needs `machine` to include Xcoproc, and a Rev with that extension and
// with init/setup/finish/complete forwarded to its coprocessor (branch coproc-ext).
//
//   0  SETARG   xs1 xs2   rs1 = argument number, rs2 = value (a pointer, for gemm)
//   1  START    -         when everything the core has queued is done, reset the kernel and
//                         start it with the arguments set
//   2  STATUS   xd        rd = 0 not started, 1 running, 2 finished (every request answered)
//   3  CYCLES   xd        rd = the cycles the last run took
//

#ifndef _KERNELREVCOPROC_H_
#define _KERNELREVCOPROC_H_

#include <deque>
#include <vector>

// Rev's SST.h must come first: verilator-sst has one of the same name and include guard, and Rev's
// headers need the `using namespace SST::Interfaces` it contains.
#include "RevMemCoProc.h"

#include "KernelEngine.h"

namespace SST::SodaSystem {

class KernelRevCoProc : public SST::RevCPU::RevMemCoProc {
public:
  bool Command(const SST::RevCPU::RevCoProcCmd &cmd, uint64_t &result) override;
  /// the instructions come through the Xcoproc extension, not as unknown instructions
  bool IssueInst(const SST::RevCPU::RevFeature *, SST::RevCPU::RevRegFile *, SST::RevCPU::RevMem *, uint32_t) override {
    return false;
  }
  bool Reset() override { return true; }
  bool Teardown() override { return true; }
  bool ClockTick(SST::Cycle_t cycle) override;
  /// the core may finish while a kernel is still running only if the program lets it
  bool IsDone() override { return starts.empty() && !syncing && !kernel->running(); }

protected:
  /// params' clockFreq is the kernel's; the coprocessor's clock runs at twice that (BambuKernelEngine.h, Clocking)
  KernelRevCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent);
  /// The derived constructor calls it once, with the engine it made and keeps.
  void setKernel(KernelEngine *k);

private:
  struct Start {
    std::vector<uint64_t> args; ///< the arguments as they were set when START executed
    SST::RevCPU::RevMem *mem;
    unsigned hart;
  };

  bool MemClock(SST::Cycle_t cycle) override;

  KernelEngine *kernel = nullptr;
  std::deque<Start> starts; ///< START commands not begun yet
  std::vector<uint64_t> args;

  // a START waits for what the core has queued: a fence and a read through the core's controller
  bool syncing = false;
  uint64_t syncBuf = 0;
  bool everStarted = false, reported = false;
};

} // namespace SST::SodaSystem

#endif
