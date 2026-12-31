//
// CalyxKernelRoCC.h
//
// A Calyx kernel as a RoCC accelerator of a Vanadis core, as BambuKernelRoCC is for a bambu kernel: the same
// instructions (KernelRoCC), so the same C API (sw/vanadis/bambu_kernel.h). An argument is the address of one of the
// kernel's memories, in the order of the memories parameter. The kernel side is CalyxKernelEngine.
//

#ifndef _CALYXKERNELROCC_H_
#define _CALYXKERNELROCC_H_

#include <memory>

#include "CalyxKernelEngine.h"
#include "KernelRoCC.h"

namespace SST::SodaSystem {

class CalyxKernelRoCC final : public KernelRoCC {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    CalyxKernelRoCC,
    "sodakernel",
    "CalyxKernelRoCC",
    SST_ELI_ELEMENT_VERSION(0, 1, 0),
    "A Calyx kernel as a RoCC accelerator of a Vanadis core",
    SST::Vanadis::VanadisRoCCInterface
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"clockFreq",   "Kernel clock; must equal the model's clockFreq",                  BAMBU_KERNEL_DEFAULT_CLOCK},
    {"max_instructions", "Most RoCC instructions queued",                              "8"},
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
    {"model",            "The verilated kernel (Direct build, clockPort=clk, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory_interface", "Memory interface",                                             "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  CalyxKernelRoCC(SST::ComponentId_t id, SST::Params &params);
  ~CalyxKernelRoCC() override = default;

  void init(unsigned int phase) override;

private:
  void setupKernel() override;
  void handleMem(StdMem::Request *req) override { engine->handleMem(req); }

  std::unique_ptr<CalyxKernelEngine> engine;
};

} // namespace SST::SodaSystem

#endif
