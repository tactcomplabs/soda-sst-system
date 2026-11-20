//
// BambuKernelHost.cpp
//

#include "BambuKernelHost.h"

#include <algorithm>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

BambuKernelHost::BambuKernelHost(SST::ComponentId_t id, const SST::Params &params)
    : SST::Component(id) {
  out.init("BambuKernelHost[@p:@l]: ", params.find<int>("verbose", 0), 0, Output::STDOUT);

  runs = std::max(1u, params.find<unsigned>("runs", 1));

  tc = registerClock(BambuKernelDevice::doubledClock(params),
                     new Clock::Handler<BambuKernelHost, &BambuKernelHost::tick>(this));

  registerAsPrimaryComponent();
  primaryComponentDoNotEndSim();

  auto *model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    out.fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  memory = loadUserSubComponent<StdMem>("memory", ComponentInfo::SHARE_NONE, tc,
                                        new StdMem::Handler<BambuKernelHost, &BambuKernelHost::handleMem>(this));
  if (!memory)
    out.fatal(CALL_INFO, -1, "no subcomponent in the memory slot\n");
  // the kernel's constants come with bambu's image (imageFile), so globalsFile is for the core paths
  if (!params.find<std::string>("globalsFile", "").empty())
    out.fatal(CALL_INFO, -1, "globalsFile is for a core's coprocessor: without a core the constants are in bambu's image "
                             "(imageFile)\n");
  dev = std::make_unique<BambuKernelDevice>(out, params, 0x40000000, model, memory,
                                            [this](const char *n) { return registerStatistic<uint64_t>(n); });
  engine = dev->engine();

  std::string err;
  const std::string imageFile = params.find<std::string>("imageFile", "");
  BambuImage img;
  if (imageFile.empty() || !img.load(imageFile, err))
    out.fatal(CALL_INFO, -1, "image: %s\n", err.empty() ? "imageFile not set" : err.c_str());
  image = std::move(img.regions);
  paramVals = std::move(img.params);
  const std::string expectedFile = params.find<std::string>("expectedFile", "");
  BambuImage exp;
  if (!expectedFile.empty() && !exp.load(expectedFile, err))
    out.fatal(CALL_INFO, -1, "expected: %s\n", err.c_str());
  expected = std::move(exp.regions);

  // relocation: the window is all of bambu's image (the heap and the argument data above it), which
  // bambu_check.relocation_params(..., host=True) works out from kernel_memory.json, the same window the static
  // check uses; so relocateTo comes with relocateSize, as on the other owners
  if (params.contains("relocateTo") && !params.contains("relocateSize"))
    out.fatal(CALL_INFO, -1, "relocateTo needs relocateSize (bambu_check.relocation_params(..., host=True) gives both)\n");

  out.verbose(CALL_INFO, 1, 0, "%u argument ports, %zu image regions, %zu to check\n", engine->numArgs(),
              image.size(), expected.size());
}

void BambuKernelHost::init(unsigned int phase) {
  dev->init(phase);
  if (phase == 0) {
    // the image goes straight into the memory behind the hierarchy, or into the ideal memory
    for (const Region &r : image)
      engine->preload(r.addr, r.bytes);
  }
}

void BambuKernelHost::setup() { dev->setup(); }

void BambuKernelHost::finish() {
  dev->finish();
  const bool pass = engine->finished() && checking && checksLeft == 0 && mismatches == 0 && checkedBytes;
  out.output("BambuKernelHost: %s: %" PRIu64 " kernel cycles, %" PRIu64 " reads, %" PRIu64
             " writes (%" PRIu64 " requests below the base address ignored), %" PRIu64 " of %" PRIu64
             " expected bytes wrong\n",
             pass ? "PASSED" : "FAILED", engine->cycles(), engine->reads, engine->writes, engine->ignored,
             mismatches, checkedBytes);
  if (runCycles.size() > 1) {
    out.output("BambuKernelHost: kernel cycles per run:");
    for (uint64_t c : runCycles)
      out.output(" %" PRIu64, c);
    out.output("\n");
  }
}

bool BambuKernelHost::tick(SST::Cycle_t cycle) {
  if (!(cycle & 1))
    return false;
  if (!started) {
    started = true;
    engine->start(paramVals);
  }
  engine->step();
  if (engine->finished() && !checking) {
    runCycles.push_back(engine->cycles());
    if (runCycles.size() < runs) {
      out.verbose(CALL_INFO, 1, 0, "run %zu took %" PRIu64 " cycles; starting the next\n", runCycles.size(), engine->cycles());
      engine->start(paramVals);
    } else {
      startChecks();
    }
  }
  return false;
}

void BambuKernelHost::handleMem(StdMem::Request *req) { dev->handleMem(req); }

void BambuKernelHost::startChecks() {
  checking = true;
  checksLeft = expected.size();
  if (!checksLeft) {
    primaryComponentOKToEndSim();
    return;
  }
  // read the expected regions back through the memory system, so what sits dirty in a cache counts
  for (size_t i = 0; i < expected.size(); i++) {
    engine->read(expected[i].addr, expected[i].bytes.size(), [this, i](const std::vector<uint8_t> &d) {
      const Region &r = expected[i];
      for (size_t j = 0; j < r.bytes.size(); j++) {
        checkedBytes++;
        if (j >= d.size() || d[j] != r.bytes[j]) {
          if (mismatches++ < 8)
            out.output("BambuKernelHost: byte 0x%" PRIx64 ": expected %02x, got %02x\n", r.addr + j,
                       r.bytes[j], j < d.size() ? d[j] : 0);
        }
      }
      if (--checksLeft == 0)
        primaryComponentOKToEndSim();
    });
  }
}

} // namespace SST::SodaSystem
