//
// BambuKernelRevCoProc.h
//
// A bambu kernel as a coprocessor of a Rev core. The core starts and polls it with custom-0
// instructions and gets the answers in rd; the kernel reads and writes memory through a StandardMem
// interface of its own, joined in the config to the same cache as the Rev core's, so it uses the
// program's pointers and sees what the core has written. The kernel side is BambuKernelEngine.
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

#ifndef _BAMBUKERNELREVCOPROC_H_
#define _BAMBUKERNELREVCOPROC_H_

#include <deque>
#include <memory>
#include <vector>

// Rev's SST.h must come first: verilator-sst has one of the same name and include guard, and Rev's
// headers need the `using namespace SST::Interfaces` it contains.
#include "RevMemCoProc.h"

#include "BambuKernelDevice.h"
#include "BambuKernelEngine.h"

namespace SST::SodaSystem {

class BambuKernelRevCoProc final : public SST::RevCPU::RevMemCoProc {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    BambuKernelRevCoProc,
    "sodarev",
    "BambuKernelRevCoProc",
    SST_ELI_ELEMENT_VERSION(1, 0, 0),
    "A bambu kernel as a coprocessor of a Rev core",
    SST::RevCPU::RevCoProc
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"verbose",     "Verbosity",                                                      "0"},
    {"clockFreq",   "Kernel clock; must equal the model's clockFreq",                  BAMBU_KERNEL_DEFAULT_CLOCK},
    {"queueSize",   "Requests a channel may have waiting; back pressure once queueSize - 1 are (models bambu's testbench QUEUE_SIZE)",      BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_QUEUE_SIZE)},
    {"resetCycles", "Cycles reset is held",                                            BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_RESET_CYCLES)},
    {"readSize",    "Read size: 0 the channel width, 1 the size the kernel gives",     "0"},
    {"baseAddr",    "Requests below this address are ignored",                         "0"},
    {"maxCycles",   "Give up after this many kernel cycles",                           BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_MAX_CYCLES)},
    {"relocateFrom", "Start of the window of the kernel's own addresses that is moved (relocation), default baseAddr", "baseAddr"},
    {"relocateSize", "Size of that window; 0 is no relocation. Required with relocateTo (bambu_check.relocation_params sets both from kernel_memory.json)", "0"},
    {"relocateTo",   "Where the window lands in the system; its offset from relocateFrom must be a multiple of the cache line size", "relocateFrom"},
    {"validStart",   "If set (with or without validEnd): the first address the memory serves; a request outside [validStart, validEnd] stops the simulation with the address and the kernel's arguments", "unset"},
    {"validEnd",     "The last address the memory serves (inclusive)", "unset"},
    {"globalsFile", "Memory regions the kernel needs at its own fixed addresses (its constants), in bambu's testbench image format; loaded into memory before the run", ""},
  )

  SST_ELI_DOCUMENT_STATISTICS(
    BAMBU_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",  "The verilated kernel (Direct build, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface",                              "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  BambuKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent);
  ~BambuKernelRevCoProc() override = default;

  void init(unsigned int phase) override;
  void setup() override;
  void complete(unsigned int phase) override;
  void finish() override;

  bool Command(const SST::RevCPU::RevCoProcCmd &cmd, uint64_t &result) override;
  /// the instructions come through the Xcoproc extension, not as unknown instructions
  bool IssueInst(const SST::RevCPU::RevFeature *, SST::RevCPU::RevRegFile *, SST::RevCPU::RevMem *, uint32_t) override {
    return false;
  }
  bool Reset() override { return true; }
  bool Teardown() override { return true; }
  bool ClockTick(SST::Cycle_t cycle) override;
  /// the core may finish while a kernel is still running only if the program lets it
  bool IsDone() override { return starts.empty() && !syncing && !engine->running(); }

private:
  struct Start {
    std::vector<uint64_t> args; ///< the arguments as they were set when START executed
    SST::RevCPU::RevMem *mem;
    unsigned hart;
  };

  void HandleMemory(StdMem::Request *req) override;
  bool MemClock(SST::Cycle_t cycle) override;

  std::unique_ptr<BambuKernelDevice> dev;
  BambuKernelEngine *engine = nullptr; ///< dev's

  std::deque<Start> starts; ///< START commands not begun yet
  std::vector<uint64_t> args;

  // a START waits for what the core has queued: a fence and a read through the core's controller
  bool syncing = false;
  uint64_t syncBuf = 0;
  bool everStarted = false, reported = false;
};

} // namespace SST::SodaSystem

#endif
