//
// CalyxKernelRoCC.cpp
//

#include "CalyxKernelRoCC.h"

#include <sstream>

namespace SST::SodaSystem {

CalyxKernelRoCC::CalyxKernelRoCC(SST::ComponentId_t id, SST::Params &params)
    : KernelRoCC(id, params, "CalyxKernelRoCC") {
  std::vector<std::string> names;
  std::istringstream list(params.find<std::string>("memories", ""));
  for (std::string m; std::getline(list, m, ',');)
    names.push_back(m);
  engine = std::make_unique<CalyxKernelEngine>(*output, params, model, memory, names,
                                               [this](const char *n) { return registerStatistic<uint64_t>(n); });
  setKernel(engine.get());
}

void CalyxKernelRoCC::init(unsigned int phase) {
  model->init(phase);
  memory->init(phase);
}

void CalyxKernelRoCC::setupKernel() {
  model->setup();
  memory->setup();
  engine->setLineSize(memory->getLineSize());
}

} // namespace SST::SodaSystem
