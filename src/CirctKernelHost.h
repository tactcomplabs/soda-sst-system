//
// CirctKernelHost.h
//
// A kernel from CIRCT's hlstool with no core: ArrayKernelHost with CirctKernelEngine.
//

#ifndef _CIRCTKERNELHOST_H_
#define _CIRCTKERNELHOST_H_

#include "ArrayKernelHost.h"
#include "CirctKernelEngine.h"

namespace SST::SodaSystem {

class CirctKernelHost final : public ArrayKernelHost<CirctKernelEngine> {
public:
  // clang-format off
  SST_ELI_REGISTER_COMPONENT(
    CirctKernelHost,
    "sodakernel",
    "CirctKernelHost",
    SST_ELI_ELEMENT_VERSION(0, 1, 0),
    "Runs a kernel from CIRCT's hlstool, its arrays as handshaked ports, against a memHierarchy",
    COMPONENT_CATEGORY_PROCESSOR
  )

  SST_ELI_DOCUMENT_PARAMS(
    ARRAY_KERNEL_HOST_ELI_PARAMS,
    {"queueSize",   "Requests each load or store of the function may have waiting", BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_QUEUE_SIZE)},
  )

  SST_ELI_DOCUMENT_PORTS()

  SST_ELI_DOCUMENT_STATISTICS(
    ARRAY_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model", "The verilated kernel (Direct build, clockPort=clock, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface", "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  CirctKernelHost(SST::ComponentId_t id, const SST::Params &params)
      : ArrayKernelHost(id, params, "CirctKernelHost") {}
};

} // namespace SST::SodaSystem

#endif
