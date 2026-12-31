//
// CalyxKernelHost.h
//
// A Calyx kernel with no core: ArrayKernelHost with CalyxKernelEngine.
//

#ifndef _CALYXKERNELHOST_H_
#define _CALYXKERNELHOST_H_

#include "ArrayKernelHost.h"
#include "CalyxKernelEngine.h"

namespace SST::SodaSystem {

class CalyxKernelHost final : public ArrayKernelHost<CalyxKernelEngine> {
public:
  // clang-format off
  SST_ELI_REGISTER_COMPONENT(
    CalyxKernelHost,
    "sodakernel",
    "CalyxKernelHost",
    SST_ELI_ELEMENT_VERSION(0, 1, 0),
    "Runs a Calyx kernel, its external memories as ports, against a memHierarchy",
    COMPONENT_CATEGORY_PROCESSOR
  )

  SST_ELI_DOCUMENT_PARAMS(
    ARRAY_KERNEL_HOST_ELI_PARAMS,
  )

  SST_ELI_DOCUMENT_PORTS()

  SST_ELI_DOCUMENT_STATISTICS(
    ARRAY_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model", "The verilated kernel (Direct build, clockPort=clk, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface", "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  CalyxKernelHost(SST::ComponentId_t id, const SST::Params &params)
      : ArrayKernelHost(id, params, "CalyxKernelHost") {}
};

} // namespace SST::SodaSystem

#endif
