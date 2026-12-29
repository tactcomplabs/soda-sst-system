//
// BambuKernelRoCC.h
//
// A bambu kernel as a RoCC accelerator of a Vanadis core. The core starts and polls it with
// custom-0 instructions; the kernel reads and writes memory through the memory_interface slot,
// which the config connects to the core's data side (behind its TLB), so it uses the program's
// own pointers and sees the same caches.
//
// Instructions (funct7; rs1 and rs2 as given):
//
//   0  SETARG     rs1 = argument number, rs2 = value (a pointer, for gemm)
//   1  START      reset the kernel and start it with the arguments set
//   2  SETSTATUS  rs1 = address of a 16-byte status record the program polls
//
// The status record is {u32 state; u32 reserved; u64 cycles}: state is 1 once the kernel has
// started and 2 when it has finished and every memory request is answered, with cycles then
// the kernel's cycle count. The accelerator writes it through its memory interface.
//
// Every instruction must use rd = x0 and the accelerator answers 0: Vanadis writes a RoCC result
// into the physical register with the ISA register's number, which after register renaming is
// some other register's, so results cannot be returned in rd.
//

#ifndef _BAMBUKERNELROCC_H_
#define _BAMBUKERNELROCC_H_

#include <deque>
#include <memory>
#include <vector>

#include <sst/elements/vanadis/rocc/vroccinterface.h>

#include "BambuKernelDevice.h"
#include "BambuKernelEngine.h"

namespace SST::SodaSystem {

class BambuKernelRoCC : public SST::Vanadis::VanadisRoCCInterface {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    BambuKernelRoCC,
    "sodakernel",
    "BambuKernelRoCC",
    SST_ELI_ELEMENT_VERSION(1, 0, 0),
    "A bambu kernel as a RoCC accelerator of a Vanadis core",
    SST::Vanadis::VanadisRoCCInterface
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"clockFreq",       "Kernel clock; must equal the model's clockFreq",                BAMBU_KERNEL_DEFAULT_CLOCK},
    {"max_instructions", "Most RoCC instructions queued",                                "8"},
    {"queueSize",       "Requests a channel may have waiting; back pressure once queueSize - 1 are (models bambu's testbench QUEUE_SIZE)",    BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_QUEUE_SIZE)},
    {"resetCycles",     "Cycles reset is held",                                          BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_RESET_CYCLES)},
    {"readSize",        "Read size: 0 the channel width, 1 the size the kernel gives",   "0"},
    {"baseAddr",        "Requests below this address are ignored (the testbench ignores those below 0x40000000)", "0"},
    {"maxCycles",       "Give up after this many kernel cycles",                         BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_MAX_CYCLES)},
    {"relocateFrom", "Start of the window of the kernel's own addresses that is moved (relocation), default baseAddr", "baseAddr"},
    {"relocateSize", "Size of that window; 0 is no relocation. Required with relocateTo (bambu_check.relocation_params sets both from kernel_memory.json)", "0"},
    {"relocateTo",   "Where the window lands in the system; its offset from relocateFrom must be a multiple of the cache line size", "relocateFrom"},
    {"validStart",   "If set (with or without validEnd): the first address the memory serves; a request outside [validStart, validEnd] stops the simulation with the address and the kernel's arguments", "unset"},
    {"validEnd",     "The last address the memory serves (inclusive)", "unset"},
  )

  SST_ELI_DOCUMENT_STATISTICS(
    BAMBU_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",            "The verilated kernel (Direct build, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory_interface", "Memory interface",                              "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  BambuKernelRoCC(SST::ComponentId_t id, SST::Params &params);
  ~BambuKernelRoCC() override;

  bool RoCCFull() override { return queue.size() >= maxInstructions; }
  bool isBusy() override { return false; }
  size_t roccQueueSize() override { return queue.size(); }
  void push(Vanadis::RoCCCommand *cmd) override;
  Vanadis::RoCCResponse *respond() override;
  void tick(uint64_t cycle) override;
  void init(unsigned int phase) override;

private:
  using StdMem = SST::Interfaces::StandardMem;

  bool kernelClock(SST::Cycle_t cycle);
  void handleMem(StdMem::Request *req);
  void execute(const Vanadis::RoCCCommand &cmd);

  std::unique_ptr<BambuKernelDevice> dev;
  BambuKernelEngine *engine = nullptr; ///< dev's
  SST::TimeConverter tc;

  size_t maxInstructions;
  std::deque<Vanadis::RoCCCommand *> queue;
  Vanadis::RoCCResponse *response = nullptr;

  std::vector<uint64_t> args;
  uint64_t statusAddr = 0;
  uint64_t startNs = 0; ///< simulated time of the last START
  bool setUp = false, reported = false;
};

} // namespace SST::SodaSystem

#endif
