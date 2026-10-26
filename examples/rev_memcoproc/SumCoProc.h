//
// SumCoProc.h
//
// An example of a Rev coprocessor built on RevMemCoProc (Rev repository, include/RevMemCoProc.h,
// documentation/CoProcessors.md): it sums an array of 32-bit words that sit in the program's
// memory, reading them through a memory port of its own, while the core goes on with other work.
// It is as small as such a coprocessor gets, and has nothing to do with bambu: use it as a
// template for your own.
//
// Commands (Rev's Xcoproc extension, custom-0; funct7, with funct3 = { xd, xs1, xs2 }):
//
//   0  SETARRAY  xs1 xs2   rs1 = address (8-byte aligned), rs2 = number of words (even)
//   1  START     -         when everything the core has queued is done, begin summing
//   2  STATUS    xd        rd = 0 idle (never started), 1 running, 2 done
//   3  RESULT    xd        rd = the sum of the last run (64 bit)
//
// What it shows of RevMemCoProc: the memory interface, its clock and the lifecycle forwarding come
// from the base class; this class implements Command (the instructions), MemClock (issues the
// reads, one per cycle of its own clock) and HandleMemory (adds up what comes back).
//

#ifndef _SUMCOPROC_H_
#define _SUMCOPROC_H_

#include "RevMemCoProc.h"

namespace SST::SodaExample {

class SumCoProc final : public SST::RevCPU::RevMemCoProc {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    SumCoProc,
    "sodaexample",
    "SumCoProc",
    SST_ELI_ELEMENT_VERSION(1, 0, 0),
    "Sums an array of words in the program's memory (an example of RevMemCoProc)",
    SST::RevCPU::RevCoProc
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"verbose",        "Verbosity",                                  "0"},
    {"clock",          "The coprocessor's own clock",                 "1GHz"},
    {"maxOutstanding", "Reads in flight at once",                     "4"},
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"memory", "Memory interface", "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  SumCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent);

  bool Command(const SST::RevCPU::RevCoProcCmd &cmd, uint64_t &result) override;
  bool IssueInst(const SST::RevCPU::RevFeature *, SST::RevCPU::RevRegFile *, SST::RevCPU::RevMem *, uint32_t) override {
    return false; // the instructions come through the Xcoproc extension
  }
  bool Reset() override { return true; }
  bool Teardown() override { return true; }
  bool ClockTick(SST::Cycle_t cycle) override; ///< once per core cycle: begins a START
  bool IsDone() override { return !pending && !syncing && !running; }

protected:
  void HandleMemory(StdMem::Request *req) override;
  bool MemClock(SST::Cycle_t cycle) override;

private:
  struct StartReq {
    SST::RevCPU::RevMem *mem;
    unsigned hart;
  };

  unsigned maxOutstanding;
  uint64_t base = 0, words = 0;

  bool pending = false, syncing = false, running = false, everStarted = false;
  StartReq start{};
  uint64_t syncBuf = 0;

  uint64_t nextAddr = 0, endAddr = 0, outstanding = 0, sum = 0;
};

} // namespace SST::SodaExample

#endif
