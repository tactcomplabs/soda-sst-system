//
// RevSpikeCoProc.h
//
// A spike for running bambu kernels as a Rev coprocessor: a RevCoProc that has its own StandardMem
// interface (joined to the same cache as the Rev core's, in the config) and a few custom-0
// instructions that exercise what a kernel will need:
//
//   funct7 0  STORE64   rs1 = address, rs2 = value: write 8 bytes through the coprocessor's port
//   funct7 1  LOAD64    rs1 = address: rd = 8 bytes read through the coprocessor's port
//   funct7 2  PENDING   rd = the memory requests of the coprocessor still unanswered
//   funct7 3  SYNC      wait until every memory operation the core has queued so far is done
//
// rd must not be a source register of the same instruction (the core turns the instruction into a
// NOP and cannot tell this coprocessor's pending write from a dependency); use an early-clobber
// output ("=&r") in inline assembly.
//
// It answers three questions: does a second memory port on Rev's memory system work (init
// phases, addresses, coherence with the core's accesses), can a result go back in rd, and how does
// the coprocessor learn that the core's stores have reached memory.
//

#ifndef _REVSPIKECOPROC_H_
#define _REVSPIKECOPROC_H_

#include <deque>
#include <map>
#include <unordered_map>

#include "RevCoProc.h"

namespace SST::SodaSystem {

class RevSpikeCoProc final : public SST::RevCPU::RevCoProc {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    RevSpikeCoProc,
    "sodarev",
    "RevSpikeCoProc",
    SST_ELI_ELEMENT_VERSION(1, 0, 0),
    "Spike: a Rev coprocessor with its own memory interface",
    SST::RevCPU::RevCoProc
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"verbose", "Verbosity", "0"},
    {"clock",   "Clock of the memory interface", "1GHz"},
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"memory", "Memory interface", "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  RevSpikeCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent);
  ~RevSpikeCoProc() override = default;

  bool IssueInst(const SST::RevCPU::RevFeature *F, SST::RevCPU::RevRegFile *R, SST::RevCPU::RevMem *M,
                 uint32_t Inst) override;
  void init(unsigned int phase) override { memory->init(phase); }
  void setup() override { memory->setup(); }

  bool Reset() override { return true; }
  bool Teardown() override { return true; }
  bool ClockTick(SST::Cycle_t cycle) override;
  bool IsDone() override { return queue.empty() && inflight.empty() && !syncing; }

private:
  using StdMem = SST::Interfaces::StandardMem;

  struct Cmd {
    unsigned funct7, rd, rs1, rs2, hart;
    SST::RevCPU::RevRegFile *regs;
    SST::RevCPU::RevMem *mem;
  };
  struct Load {
    SST::RevCPU::RevRegFile *regs;
    unsigned rd, hart;
  };

  void handleMem(StdMem::Request *req);
  void finishLoad(const Load &l, uint64_t value);
  bool ready(const Cmd &c, bool needRs2);

  StdMem *memory = nullptr;
  std::deque<Cmd> queue;
  std::unordered_map<StdMem::Request::id_t, Load> inflight;
  unsigned writesPending = 0;
  // outstanding writers of a register of a hart: the scoreboard has one bit, so it is released
  // only when the last one is done
  std::map<std::pair<unsigned, unsigned>, unsigned> regWriters;

  // SYNC: a fence and a read through the core's own memory controller; the read's completion
  // means everything the core had queued before has finished
  bool syncing = false;
  Cmd syncCmd{};
  uint64_t syncBuf = 0;
};

} // namespace SST::SodaSystem

#endif
