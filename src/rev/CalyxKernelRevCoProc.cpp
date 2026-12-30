//
// CalyxKernelRevCoProc.cpp
//

#include "CalyxKernelRevCoProc.h"

#include <sstream>

#include "RevCore.h"

namespace SST::SodaSystem {

using namespace SST::RevCPU;
using namespace SST::VerilatorSST;

CalyxKernelRevCoProc::CalyxKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, RevCore *parent)
    : KernelRevCoProc(id, params, parent) {
  model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    output->fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  std::vector<std::string> names;
  std::istringstream list(params.find<std::string>("memories", ""));
  for (std::string name; std::getline(list, name, ',');)
    names.push_back(name);
  engine = std::make_unique<CalyxKernelEngine>(*output, params, model, memory, names,
                                               [this](const char *n) { return registerStatistic<uint64_t>(n); });
  setKernel(engine.get());
}

// the base class passes the lifecycle calls to the memory interface; the model's are passed here
void CalyxKernelRevCoProc::init(unsigned int phase) {
  RevMemCoProc::init(phase);
  model->init(phase);
}

void CalyxKernelRevCoProc::setup() {
  RevMemCoProc::setup();
  model->setup();
  engine->setLineSize(memory->getLineSize());
}

void CalyxKernelRevCoProc::finish() {
  RevMemCoProc::finish();
  model->finish();
}

} // namespace SST::SodaSystem
