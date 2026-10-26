//
// BambuKernelRevCoProc.h
//
// A bambu kernel as a coprocessor of a Rev core. The core starts and polls it with custom-0
// instructions and gets the answers in rd; the kernel reads and writes memory through a StandardMem
// interface of its own, joined in the config to the same cache as the Rev core's, so it uses the
// program's pointers and sees what the core has written. The kernel side is BambuKernelEngine.
//
// Instructions (funct7; rs1, rs2 as given, the answer is written to rd).
//
// The core turns the instruction into a NOP and runs on, so it could change the registers the
// instruction reads before the coprocessor looks at them, or write rd itself before the answer
// arrives. The coprocessor therefore stalls the hart (ExternalStallHart) from the cycle after the
// decode of an instruction that has sources or a result until it has taken the operands (SETARG)
// or written the answer, and releases it then. (Stalling in IssueInst itself would keep the core
// from executing the NOP: it would decode the same instruction again after the release.)
//
//   0  SETARG   rs1 = argument number, rs2 = value (a pointer, for gemm)             rd = 0
//   1  START    when everything the core has queued is done, reset the kernel and
//               start it with the arguments set                                      rd = 0
//   2  STATUS   rd = 0 not started, 1 running, 2 finished (every request answered)
//   3  CYCLES   rd = the cycles the last run took
//
// Needs a Rev that forwards init/setup/finish to its coprocessor (branch coproc-init).
//

#ifndef _BAMBUKERNELREVCOPROC_H_
#define _BAMBUKERNELREVCOPROC_H_

#include <deque>
#include <memory>
#include <vector>

// Rev's SST.h must come first: verilator-sst has one of the same name and include guard, and Rev's
// headers need the `using namespace SST::Interfaces` it contains.
#include "RevCoProc.h"

#include "BambuImage.h"
#include "BambuKernelEngine.h"

namespace SST::SodaSystem {

class BambuKernelRevCoProc final : public SST::RevCPU::RevCoProc {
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
    {"clockFreq",   "Kernel clock; must equal the model's clockFreq",                  "1GHz"},
    {"queueSize",   "Requests a channel may have in flight (bambu's QUEUE_SIZE)",      "4"},
    {"resetCycles", "Cycles reset is held",                                            "4"},
    {"readSize",    "Read size: 0 the channel width, 1 the size the kernel gives",     "0"},
    {"baseAddr",    "Requests below this address are ignored",                         "0"},
    {"maxCycles",   "Give up after this many kernel cycles",                           "200000000"},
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

  bool IssueInst(const SST::RevCPU::RevFeature *F, SST::RevCPU::RevRegFile *R, SST::RevCPU::RevMem *M,
                 uint32_t Inst) override;
  bool Reset() override { return true; }
  bool Teardown() override { return true; }
  bool ClockTick(SST::Cycle_t cycle) override;
  /// the core may finish while a kernel is still running only if the program lets it
  bool IsDone() override { return queue.empty() && !syncing && !engine->running(); }

private:
  using StdMem = SST::Interfaces::StandardMem;

  struct Cmd {
    unsigned funct7 = 0, rd = 0, rs1 = 0, rs2 = 0, hart = 0;
    bool holdsHart = false;      ///< the hart is to be stalled until this command is answered
    bool stallApplied = false;
    bool captured = false;       ///< SETARG: the source registers have been read
    uint64_t v1 = 0, v2 = 0;
    SST::RevCPU::RevRegFile *regs = nullptr;
    SST::RevCPU::RevMem *mem = nullptr;
  };

  bool kernelClock(SST::Cycle_t cycle);
  void handleMem(StdMem::Request *req);
  bool ready(const Cmd &c, bool needRs2);
  void answer(const Cmd &c, uint64_t value);

  VerilatorSST::VerilatorSSTBase *model = nullptr;
  StdMem *memory = nullptr;
  std::unique_ptr<BambuKernelEngine> engine;
  BambuKernelEngine::Config cfg;

  std::deque<Cmd> queue;
  std::vector<uint64_t> args;

  // START waits for what the core has queued: a fence and a read through the core's controller
  bool syncing = false;
  uint64_t syncBuf = 0;
  std::vector<BambuImage::Region> globals; ///< loaded in the init phase
  bool everStarted = false, reported = false;
};

} // namespace SST::SodaSystem

#endif
