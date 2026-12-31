//
// CalyxKernelRoCC.h
//
// A Calyx kernel as a RoCC accelerator of a Vanadis core: ArrayKernelRoCC with CalyxKernelEngine.
//

#ifndef _CALYXKERNELROCC_H_
#define _CALYXKERNELROCC_H_

#include "ArrayKernelRoCC.h"
#include "CalyxKernelEngine.h"

namespace SST::SodaSystem {

class CalyxKernelRoCC final : public ArrayKernelRoCC<CalyxKernelEngine> {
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
    {"max_instructions", "Most RoCC instructions queued", "8"},
    {"arguments",   "The kernel's arguments, comma separated, in its order (kernel_arguments.json has them)", ""},
    ARRAY_KERNEL_ELI_PARAMS,
  )

  SST_ELI_DOCUMENT_STATISTICS(
    ARRAY_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model", "The verilated kernel (Direct build, clockPort=clk, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory_interface", "Memory interface", "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  CalyxKernelRoCC(SST::ComponentId_t id, SST::Params &params)
      : ArrayKernelRoCC(id, params, "CalyxKernelRoCC") {}
};

} // namespace SST::SodaSystem

#endif
