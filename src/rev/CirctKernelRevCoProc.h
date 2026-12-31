//
// CirctKernelRevCoProc.h
//
// A kernel from CIRCT's hlstool as a coprocessor of a Rev core: ArrayKernelRevCoProc with CirctKernelEngine.
//

#ifndef _CIRCTKERNELREVCOPROC_H_
#define _CIRCTKERNELREVCOPROC_H_

#include "ArrayKernelRevCoProc.h"   // first: it has Rev's SST.h

#include "CirctKernelEngine.h"

namespace SST::SodaSystem {

class CirctKernelRevCoProc final : public ArrayKernelRevCoProc<CirctKernelEngine> {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    CirctKernelRevCoProc,
    "sodarev",
    "CirctKernelRevCoProc",
    SST_ELI_ELEMENT_VERSION(0, 1, 0),
    "A kernel from CIRCT's hlstool as a coprocessor of a Rev core",
    SST::RevCPU::RevCoProc
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"verbose",     "Verbosity", "0"},
    {"arguments",   "The kernel's arguments, comma separated, in its order (kernel_arguments.json has them)", ""},
    {"queueSize",   "Requests each load or store of the function may have waiting", BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_QUEUE_SIZE)},
    ARRAY_KERNEL_ELI_PARAMS,
  )

  SST_ELI_DOCUMENT_STATISTICS(
    ARRAY_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model", "The verilated kernel (Direct build, clockPort=clock, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface", "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  CirctKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent)
      : ArrayKernelRevCoProc(id, params, parent) {}
};

} // namespace SST::SodaSystem

#endif
