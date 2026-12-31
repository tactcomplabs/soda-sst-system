//
// ArrayKernelRoCC.h
//
// A kernel whose arguments are arrays as a RoCC accelerator of a Vanadis core, as BambuKernelRoCC is for a bambu
// kernel: the same instructions (KernelRoCC), so the same C API (sw/vanadis/bambu_kernel.h). CalyxKernelRoCC and
// CirctKernelRoCC are this with their tool's engine.
//

#ifndef _ARRAYKERNELROCC_H_
#define _ARRAYKERNELROCC_H_

#include <memory>
#include <sstream>

#include "ArrayKernelEngine.h"
#include "KernelRoCC.h"

namespace SST::SodaSystem {

template <class Engine> class ArrayKernelRoCC : public KernelRoCC {
public:
  ArrayKernelRoCC(SST::ComponentId_t id, SST::Params &params, const char *name) : KernelRoCC(id, params, name) {
    std::vector<std::string> names;
    std::istringstream list(params.find<std::string>("arguments", ""));
    for (std::string a; std::getline(list, a, ',');)
      names.push_back(a);
    engine = std::make_unique<Engine>(*output, params, model, memory, names,
                                      [this](const char *n) { return registerStatistic<uint64_t>(n); });
    setKernel(engine.get());
  }

  void init(unsigned int phase) override {
    model->init(phase);
    memory->init(phase);
  }

private:
  void setupKernel() override {
    model->setup();
    memory->setup();
    engine->setLineSize(memory->getLineSize());
  }
  void handleMem(StdMem::Request *req) override { engine->handleMem(req); }

  std::unique_ptr<Engine> engine;
};

} // namespace SST::SodaSystem

#endif
