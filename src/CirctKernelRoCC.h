//
// CirctKernelRoCC.h
//
// A kernel from CIRCT's hlstool as a RoCC accelerator of a Vanadis core: ArrayKernelRoCC with CirctKernelEngine.
//

#ifndef _CIRCTKERNELROCC_H_
#define _CIRCTKERNELROCC_H_

#include "ArrayKernelRoCC.h"
#include "CirctKernelEngine.h"

namespace SST::SodaSystem {

class CirctKernelRoCC final : public ArrayKernelRoCC<CirctKernelEngine> {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    CirctKernelRoCC,
    "sodakernel",
    "CirctKernelRoCC",
    SST_ELI_ELEMENT_VERSION(0, 1, 0),
    "A kernel from CIRCT's hlstool as a RoCC accelerator of a Vanadis core",
    SST::Vanadis::VanadisRoCCInterface
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"max_instructions", "Most RoCC instructions queued", "8"},
    {"arguments",   "The kernel's arguments, comma separated, in its order (kernel_arguments.json has them)", ""},
    {"queueSize",   "Requests each load or store of the function may have waiting", BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_QUEUE_SIZE)},
    ARRAY_KERNEL_ELI_PARAMS,
  )

  SST_ELI_DOCUMENT_STATISTICS(
    ARRAY_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model", "The verilated kernel (Direct build, clockPort=clock, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory_interface", "Memory interface", "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  CirctKernelRoCC(SST::ComponentId_t id, SST::Params &params)
      : ArrayKernelRoCC(id, params, "CirctKernelRoCC") {}
};

} // namespace SST::SodaSystem

#endif
