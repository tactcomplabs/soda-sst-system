//
// CalyxKernelRevCoProc.h
//
// A Calyx kernel as a coprocessor of a Rev core: ArrayKernelRevCoProc with CalyxKernelEngine.
//

#ifndef _CALYXKERNELREVCOPROC_H_
#define _CALYXKERNELREVCOPROC_H_

#include "ArrayKernelRevCoProc.h"   // first: it has Rev's SST.h

#include "CalyxKernelEngine.h"

namespace SST::SodaSystem {

class CalyxKernelRevCoProc final : public ArrayKernelRevCoProc<CalyxKernelEngine> {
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
    {"verbose",     "Verbosity", "0"},
    {"arguments",   "The kernel's arguments, comma separated, in its order (kernel_arguments.json has them)", ""},
    ARRAY_KERNEL_ELI_PARAMS,
  )

  SST_ELI_DOCUMENT_STATISTICS(
    ARRAY_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model", "The verilated kernel (Direct build, clockPort=clk, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface", "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  CalyxKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent)
      : ArrayKernelRevCoProc(id, params, parent) {}
};

} // namespace SST::SodaSystem

#endif
