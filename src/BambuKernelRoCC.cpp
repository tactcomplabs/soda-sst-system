//
// BambuKernelRoCC.cpp
//

#include "BambuKernelRoCC.h"

namespace SST::SodaSystem {

BambuKernelRoCC::BambuKernelRoCC(SST::ComponentId_t id, SST::Params &params)
    : KernelRoCC(id, params, "BambuKernelRoCC") {
  // parameters of the device that are wrong on a Vanadis core (docs/Maintaining.md, "The owner contract")
  if (params.find<int>("idealLatency", -1) >= 0)
    output->fatal(CALL_INFO, -1, "idealLatency is for the no-core path: on a core the program's data is in the system's "
                                 "memory, and the status record would go to the engine's own\n");
  if (!params.find<std::string>("globalsFile", "").empty())
    output->fatal(CALL_INFO, -1, "globalsFile does not work on Vanadis: it writes physical memory at the kernel's "
                                 "addresses, which are virtual here; the program writes the constants (<kernel>_start)\n");
  if (params.contains("relocateTo") && !params.contains("relocateSize"))
    output->fatal(CALL_INFO, -1, "relocateTo needs relocateSize (bambu_check.relocation_params gives both)\n");
  dev = std::make_unique<BambuKernelDevice>(*output, params, 0, model, memory,
                                            [this](const char *n) { return registerStatistic<uint64_t>(n); });
  setKernel(dev->engine());
}

} // namespace SST::SodaSystem
