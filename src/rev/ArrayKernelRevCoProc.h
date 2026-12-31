//
// ArrayKernelRevCoProc.h
//
// A kernel whose arguments are arrays as a coprocessor of a Rev core, as BambuKernelRevCoProc is for a bambu kernel: the
// same commands (KernelRevCoProc), so the same C API (sw/rev/bambu_kernel.h). CalyxKernelRevCoProc and
// CirctKernelRevCoProc are this with their tool's engine.
//

#ifndef _ARRAYKERNELREVCOPROC_H_
#define _ARRAYKERNELREVCOPROC_H_

#include <memory>
#include <sstream>

#include "KernelRevCoProc.h"   // first: it has Rev's SST.h

#include "ArrayKernelEngine.h"

namespace SST::SodaSystem {

template <class Engine> class ArrayKernelRevCoProc : public KernelRevCoProc {
public:
  ArrayKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent)
      : KernelRevCoProc(id, params, parent) {
    model = loadUserSubComponent<VerilatorSST::VerilatorSSTBase>("model");
    if (!model)
      output->fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
    std::vector<std::string> names;
    std::istringstream list(params.find<std::string>("arguments", ""));
    for (std::string a; std::getline(list, a, ',');)
      names.push_back(a);
    engine = std::make_unique<Engine>(*output, params, model, memory, names,
                                      [this](const char *n) { return registerStatistic<uint64_t>(n); });
    setKernel(engine.get());
  }

  // the base class passes the lifecycle calls to the memory interface; the model's are passed here
  void init(unsigned int phase) override {
    RevMemCoProc::init(phase);
    model->init(phase);
  }
  void setup() override {
    RevMemCoProc::setup();
    model->setup();
    engine->setLineSize(memory->getLineSize());
  }
  void finish() override {
    RevMemCoProc::finish();
    model->finish();
  }

private:
  void HandleMemory(StdMem::Request *req) override { engine->handleMem(req); }

  SST::VerilatorSST::VerilatorSSTBase *model = nullptr;
  std::unique_ptr<Engine> engine;
};

} // namespace SST::SodaSystem

#endif
