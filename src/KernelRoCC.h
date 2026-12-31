//
// KernelRoCC.h
//
// The part of a kernel's RoCC accelerator on a Vanadis core that does not depend on the tool that made the kernel:
// the core's instructions, the status record the program polls, the clock and the late set-up. BambuKernelRoCC and
// ArrayKernelRoCC (Calyx's and CIRCT's) derive from it, make their KernelEngine and give it here.
//
// The core starts and polls the kernel with custom-0 instructions; the kernel reads and writes memory through the
// memory_interface slot, which the config connects to the core's data side (behind its TLB), so it uses the
// program's own pointers and sees the same caches.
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

#ifndef _KERNELROCC_H_
#define _KERNELROCC_H_

#include <deque>
#include <string>
#include <vector>

#include <sst/elements/vanadis/rocc/vroccinterface.h>

#include "KernelEngine.h"
#include "verilatorSSTAPI.h"

namespace SST::SodaSystem {

class KernelRoCC : public SST::Vanadis::VanadisRoCCInterface {
public:
  ~KernelRoCC() override;

  bool RoCCFull() override { return queue.size() >= maxInstructions; }
  bool isBusy() override { return false; }
  size_t roccQueueSize() override { return queue.size(); }
  void push(Vanadis::RoCCCommand *cmd) override;
  Vanadis::RoCCResponse *respond() override;
  void tick(uint64_t cycle) override;

protected:
  using StdMem = SST::Interfaces::StandardMem;

  /// Registers the clock at twice params' clockFreq (BambuKernelEngine.h, Clocking) and loads the model and
  /// memory_interface slots. name: the component's, for its messages.
  KernelRoCC(SST::ComponentId_t id, SST::Params &params, const char *name);
  /// The derived constructor calls it once, with the engine it made and keeps.
  void setKernel(KernelEngine *k);

  /// The model's, the memory interface's and the engine's set-up. Called on the first kernel tick, since Vanadis
  /// passes only init to its RoCC units (docs/Maintaining.md).
  virtual void setupKernel() = 0;
  /// A response from the memory interface.
  virtual void handleMem(StdMem::Request *req) = 0;

  SST::VerilatorSST::VerilatorSSTBase *model = nullptr;
  StdMem *memory = nullptr;

private:
  bool kernelClock(SST::Cycle_t cycle);
  void execute(const Vanadis::RoCCCommand &cmd);

  const std::string name;
  KernelEngine *kernel = nullptr;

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
