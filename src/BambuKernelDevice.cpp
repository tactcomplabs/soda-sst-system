//
// BambuKernelDevice.cpp
//

#include "BambuKernelDevice.h"

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

BambuKernelDevice::BambuKernelDevice(SST::Output &out, const SST::Params &params, uint64_t defaultBaseAddr,
                                     VerilatorSSTBase *model, StdMem *memory, const StatReg &stat,
                                     bool forwardMemory)
    : out(out), model(model), memory(memory), forwardMemory(forwardMemory) {
  BambuKernelEngine::Config cfg;   // its members start at the defaults (BambuKernelEngine.h)
  cfg.queueSize = params.find<unsigned>("queueSize", cfg.queueSize);
  cfg.resetCycles = params.find<unsigned>("resetCycles", cfg.resetCycles);
  cfg.readSizeFromPort = params.find<int>("readSize", 0) != 0;
  cfg.baseAddr = params.find<uint64_t>("baseAddr", defaultBaseAddr);
  cfg.maxCycles = params.find<uint64_t>("maxCycles", cfg.maxCycles);
  cfg.idealLatency = params.find<int>("idealLatency", -1);
  cfg.relocSize = params.find<uint64_t>("relocateSize", 0);
  cfg.relocFrom = params.find<uint64_t>("relocateFrom", cfg.baseAddr);
  cfg.relocTo = params.find<uint64_t>("relocateTo", cfg.relocFrom);
  if (params.contains("validStart") || params.contains("validEnd")) {
    cfg.validRange = true;
    cfg.validStart = params.find<uint64_t>("validStart", 0);
    cfg.validEnd = params.find<uint64_t>("validEnd", ~uint64_t(0));
  }

  eng = std::make_unique<BambuKernelEngine>(out, model, memory, cfg);
  eng->setStats(BambuKernelEngine::makeStats(stat));

  const std::string globalsFile = params.find<std::string>("globalsFile", "");
  if (!globalsFile.empty()) {
    BambuImage img;
    std::string err;
    if (!img.load(globalsFile, err))
      out.fatal(CALL_INFO, -1, "globalsFile: %s\n", err.c_str());
    globals = std::move(img.regions);
  }
}

std::string BambuKernelDevice::doubledClock(const SST::Params &params) {
  UnitAlgebra twice(params.find<std::string>("clockFreq", BAMBU_KERNEL_DEFAULT_CLOCK));
  twice *= 2;
  return twice.toStringBestSI();
}

void BambuKernelDevice::init(unsigned int phase) {
  model->init(phase);
  if (forwardMemory)
    memory->init(phase);
  // the constants go straight into the memory behind the cache, as the standalone host loads its
  // image: the core cannot write to the kernel's own region
  if (phase == 0)
    for (const auto &r : globals)
      eng->preload(r.addr, r.bytes);
}

void BambuKernelDevice::setup() {
  model->setup();
  if (forwardMemory)
    memory->setup();
  eng->setLineSize(memory->getLineSize());
}

void BambuKernelDevice::finish() {
  model->finish();
  if (forwardMemory)
    memory->finish();
}

void BambuKernelDevice::handleMem(StdMem::Request *req) {
  if (!eng->handleMem(req))
    out.fatal(CALL_INFO, -1, "response to a request that was not sent\n");
}

} // namespace SST::SodaSystem
