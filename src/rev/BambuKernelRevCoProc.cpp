//
// BambuKernelRevCoProc.cpp
//

#include "BambuKernelRevCoProc.h"

#include "RevCore.h"

namespace SST::SodaSystem {

using namespace SST::RevCPU;
using namespace SST::VerilatorSST;

BambuKernelRevCoProc::BambuKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, RevCore *parent)
    : KernelRevCoProc(id, params, parent) {
  // the memory interface and the clock are the base class's
  auto *model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    output->fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  // parameters of the device that are wrong on a Rev core (docs/Maintaining.md, "The owner contract")
  if (params.find<int>("idealLatency", -1) >= 0)
    output->fatal(CALL_INFO, -1, "idealLatency is for the no-core path: on a core the program's data is in the "
                                 "system's memory\n");
  if (params.contains("relocateTo") && !params.contains("relocateSize"))
    output->fatal(CALL_INFO, -1, "relocateTo needs relocateSize (bambu_check.relocation_params gives both)\n");
  dev = std::make_unique<BambuKernelDevice>(*output, params, 0, model, memory,
                                            [this](const char *n) { return registerStatistic<uint64_t>(n); },
                                            false);
  setKernel(dev->engine());
}

// the base class passes the lifecycle calls to the memory interface; the device does the model's
void BambuKernelRevCoProc::init(unsigned int phase) {
  RevMemCoProc::init(phase);
  dev->init(phase);
}

void BambuKernelRevCoProc::setup() {
  RevMemCoProc::setup();
  dev->setup();
}

void BambuKernelRevCoProc::complete(unsigned int phase) {
  if (phase == 0)
    output->verbose(CALL_INFO, 1, 0, "complete phase\n");
  RevMemCoProc::complete(phase);
}

void BambuKernelRevCoProc::finish() {
  RevMemCoProc::finish();
  dev->finish();
}

void BambuKernelRevCoProc::HandleMemory(StdMem::Request *req) { dev->handleMem(req); }

} // namespace SST::SodaSystem
