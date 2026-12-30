//
// CalyxKernelHost.cpp
//

#include "CalyxKernelHost.h"

#include <sstream>

#include "BambuKernelDevice.h"   // doubledClock

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

CalyxKernelHost::CalyxKernelHost(SST::ComponentId_t id, const SST::Params &params) : SST::Component(id) {
  out.init("CalyxKernelHost[@p:@l]: ", params.find<int>("verbose", 0), 0, Output::STDOUT);

  // a clock at twice the kernel's, stepping on its odd edges (BambuKernelEngine.h, Clocking)
  auto tc = registerClock(BambuKernelDevice::doubledClock(params),
                          new Clock::Handler<CalyxKernelHost, &CalyxKernelHost::tick>(this));

  registerAsPrimaryComponent();
  primaryComponentDoNotEndSim();

  model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    out.fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  memory = loadUserSubComponent<StdMem>("memory", ComponentInfo::SHARE_NONE, tc,
                                        new StdMem::Handler<CalyxKernelHost, &CalyxKernelHost::handleMem>(this));
  if (!memory)
    out.fatal(CALL_INFO, -1, "no subcomponent in the memory slot\n");

  // where each memory lives: "name:address,name:address"
  std::vector<std::string> names;
  std::istringstream list(params.find<std::string>("memories", ""));
  for (std::string item; std::getline(list, item, ',');) {
    const auto colon = item.find(':');
    if (colon == std::string::npos)
      out.fatal(CALL_INFO, -1, "memories: '%s' is not name:address\n", item.c_str());
    names.push_back(item.substr(0, colon));
    args.push_back(std::stoull(item.substr(colon + 1), nullptr, 0));
  }
  engine = std::make_unique<CalyxKernelEngine>(out, params, model, memory, names,
                                               [this](const char *n) { return registerStatistic<uint64_t>(n); });

  std::string err;
  BambuImage img, exp;
  const std::string imageFile = params.find<std::string>("imageFile", "");
  if (!imageFile.empty() && !img.load(imageFile, err))
    out.fatal(CALL_INFO, -1, "image: %s\n", err.c_str());
  image = std::move(img.regions);
  const std::string expectedFile = params.find<std::string>("expectedFile", "");
  if (!expectedFile.empty() && !exp.load(expectedFile, err))
    out.fatal(CALL_INFO, -1, "expected: %s\n", err.c_str());
  expected = std::move(exp.regions);
}

void CalyxKernelHost::init(unsigned int phase) {
  model->init(phase);
  memory->init(phase);
  if (phase == 0)
    for (const auto &r : image)
      memory->sendUntimedData(new StdMem::Write(r.addr, r.bytes.size(), r.bytes));
}

void CalyxKernelHost::setup() {
  model->setup();
  memory->setup();
  engine->setLineSize(memory->getLineSize());
  engine->start(args);
}

void CalyxKernelHost::finish() {
  model->finish();
  memory->finish();
  const bool pass = checking && checksLeft == 0 && mismatches == 0;
  out.output("CalyxKernelHost: %s: %" PRIu64 " kernel cycles, %" PRIu64 " reads, %" PRIu64 " writes, %" PRIu64
             " of %" PRIu64 " expected bytes wrong\n",
             pass ? "PASSED" : "FAILED", engine->cycles(), engine->reads, engine->writes, mismatches, checkedBytes);
}

bool CalyxKernelHost::tick(SST::Cycle_t cycle) {
  if (!(cycle & 1) || checking)
    return false;
  engine->step();
  if (engine->finished())
    startChecks();
  return false;
}

// Read the expected regions back through the memory system, so what sits dirty in a cache counts.
void CalyxKernelHost::startChecks() {
  checking = true;
  checksLeft = expected.size();
  if (!checksLeft)
    primaryComponentOKToEndSim();
  for (const auto &reg : expected)
    engine->read(reg.addr, reg.bytes.size(), [this, &reg](const std::vector<uint8_t> &d) {
      for (size_t j = 0; j < reg.bytes.size(); j++) {
        checkedBytes++;
        if (d[j] != reg.bytes[j] && mismatches++ < 8)
          out.output("CalyxKernelHost: byte 0x%" PRIx64 ": expected %02x, got %02x\n", reg.addr + j, reg.bytes[j], d[j]);
      }
      if (--checksLeft == 0)
        primaryComponentOKToEndSim();
    });
}

} // namespace SST::SodaSystem
