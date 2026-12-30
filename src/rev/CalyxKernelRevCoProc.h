//
// CalyxKernelRevCoProc.h
//
// A Calyx kernel as a coprocessor of a Rev core, as BambuKernelRevCoProc is for a bambu kernel: the same commands
// (KernelRevCoProc), so the same C API (sw/rev/bambu_kernel.h). An argument is the address of one of the kernel's
// memories, in the order of the memories parameter. The kernel side is CalyxKernelEngine.
//

#ifndef _CALYXKERNELREVCOPROC_H_
#define _CALYXKERNELREVCOPROC_H_

#include <memory>

#include "KernelRevCoProc.h"   // first: it has Rev's SST.h

#include "CalyxKernelEngine.h"

namespace SST::SodaSystem {

class CalyxKernelRevCoProc final : public KernelRevCoProc {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    CalyxKernelRevCoProc,
    "sodarev",
    "CalyxKernelRevCoProc",
    SST_ELI_ELEMENT_VERSION(0, 1, 0),
    "A Calyx kernel as a coprocessor of a Rev core",
    SST::RevCPU::RevCoProc
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"verbose",     "Verbosity",                                                      "0"},
    {"clockFreq",   "Kernel clock; must equal the model's clockFreq",                  BAMBU_KERNEL_DEFAULT_CLOCK},
    {"memories",    "The kernel's external memories, comma separated, in the order of the arguments (kernel_memories.json has it)", ""},
    {"resetCycles", "Cycles reset is held",                                            BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_RESET_CYCLES)},
    {"maxCycles",   "Give up after this many kernel cycles",                           BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_MAX_CYCLES)},
    {"validStart",  "The first address the memory serves; a request outside [validStart, validEnd] stops the simulation", "0"},
    {"validEnd",    "The last address the memory serves (inclusive)",                  "unset"},
  )

  SST_ELI_DOCUMENT_STATISTICS(
    CALYX_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",  "The verilated kernel (Direct build, clockPort=clk, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface",                                             "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  CalyxKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent);
  ~CalyxKernelRevCoProc() override = default;

  void init(unsigned int phase) override;
  void setup() override;
  void finish() override;

private:
  void HandleMemory(StdMem::Request *req) override { engine->handleMem(req); }

  SST::VerilatorSST::VerilatorSSTBase *model = nullptr;
  std::unique_ptr<CalyxKernelEngine> engine;
};

} // namespace SST::SodaSystem

#endif
