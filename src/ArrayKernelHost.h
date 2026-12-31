//
// ArrayKernelHost.h
//
// A stand-alone component that runs a kernel whose arguments are arrays against a memHierarchy, with no core: it loads
// the initial memory, starts the kernel and checks the memory it leaves. CalyxKernelHost and CirctKernelHost are this
// with their tool's engine; what they add is SST's description of the component.
//

#ifndef _ARRAYKERNELHOST_H_
#define _ARRAYKERNELHOST_H_

#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "ArrayKernelEngine.h"
#include "BambuImage.h"
#include "BambuKernelDevice.h"   // doubledClock

namespace SST::SodaSystem {

/// For the hosts' SST_ELI_DOCUMENT_PARAMS
#define ARRAY_KERNEL_HOST_ELI_PARAMS \
    {"verbose",      "Sets the verbosity",                                              "0"}, \
    {"arguments",    "Where each array lives, or an integer's value: name:address pairs in the kernel's order, comma separated (configs/array_kernel.py works them out)", ""}, \
    {"imageFile",    "Initial memory, in the format of bambu's tb_init.mem (m lines only)", ""}, \
    {"expectedFile", "Memory to check after the kernel is done, same format",           ""}, \
    ARRAY_KERNEL_ELI_PARAMS

template <class Engine> class ArrayKernelHost : public SST::Component {
public:
  /// name: the component's, for its messages
  ArrayKernelHost(SST::ComponentId_t id, const SST::Params &params, const char *name);
  ~ArrayKernelHost() override = default;

  void init(unsigned int phase) override;
  void setup() override;
  void finish() override;

private:
  using StdMem = SST::Interfaces::StandardMem;

  bool tick(SST::Cycle_t cycle);
  void handleMem(StdMem::Request *req) { engine->handleMem(req); }
  void startChecks();

  const std::string name;
  SST::Output out;
  VerilatorSST::VerilatorSSTBase *model = nullptr;
  StdMem *memory = nullptr;
  std::unique_ptr<Engine> engine;
  std::vector<uint64_t> args;
  std::vector<BambuImage::Region> image, expected;

  bool checking = false;
  size_t checksLeft = 0;
  uint64_t mismatches = 0, checkedBytes = 0;
};

template <class Engine>
ArrayKernelHost<Engine>::ArrayKernelHost(SST::ComponentId_t id, const SST::Params &params, const char *name)
    : SST::Component(id), name(name) {
  out.init(this->name + "[@p:@l]: ", params.find<int>("verbose", 0), 0, Output::STDOUT);

  // a clock at twice the kernel's, stepping on its odd edges (BambuKernelEngine.h, Clocking)
  auto tc = registerClock(BambuKernelDevice::doubledClock(params),
                          new Clock::Handler<ArrayKernelHost, &ArrayKernelHost::tick>(this));

  registerAsPrimaryComponent();
  primaryComponentDoNotEndSim();

  model = loadUserSubComponent<VerilatorSST::VerilatorSSTBase>("model");
  if (!model)
    out.fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  memory = loadUserSubComponent<StdMem>("memory", ComponentInfo::SHARE_NONE, tc,
                                        new StdMem::Handler<ArrayKernelHost, &ArrayKernelHost::handleMem>(this));
  if (!memory)
    out.fatal(CALL_INFO, -1, "no subcomponent in the memory slot\n");

  // where each array lives, or an integer's value: "name:address,name:address"
  std::vector<std::string> names;
  std::istringstream list(params.find<std::string>("arguments", ""));
  for (std::string item; std::getline(list, item, ',');) {
    const auto colon = item.find(':');
    if (colon == std::string::npos)
      out.fatal(CALL_INFO, -1, "arguments: '%s' is not name:address\n", item.c_str());
    names.push_back(item.substr(0, colon));
    args.push_back(std::stoull(item.substr(colon + 1), nullptr, 0));
  }
  engine = std::make_unique<Engine>(out, params, model, memory, names, [this](const char *n) { return registerStatistic<uint64_t>(n); });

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

template <class Engine> void ArrayKernelHost<Engine>::init(unsigned int phase) {
  model->init(phase);
  memory->init(phase);
  if (phase == 0)
    for (const auto &r : image)
      memory->sendUntimedData(new StdMem::Write(r.addr, r.bytes.size(), r.bytes));
}

template <class Engine> void ArrayKernelHost<Engine>::setup() {
  model->setup();
  memory->setup();
  engine->setLineSize(memory->getLineSize());
  engine->start(args);
}

template <class Engine> void ArrayKernelHost<Engine>::finish() {
  model->finish();
  memory->finish();
  const bool pass = checking && checksLeft == 0 && mismatches == 0;
  out.output("%s: %s: %" PRIu64 " kernel cycles, %" PRIu64 " reads, %" PRIu64 " writes, %" PRIu64
             " of %" PRIu64 " expected bytes wrong\n",
             name.c_str(), pass ? "PASSED" : "FAILED", engine->cycles(), engine->reads, engine->writes, mismatches, checkedBytes);
}

template <class Engine> bool ArrayKernelHost<Engine>::tick(SST::Cycle_t cycle) {
  if (!(cycle & 1) || checking)
    return false;
  engine->step();
  if (engine->finished())
    startChecks();
  return false;
}

// Read the expected regions back through the memory system, so what sits dirty in a cache counts.
template <class Engine> void ArrayKernelHost<Engine>::startChecks() {
  checking = true;
  checksLeft = expected.size();
  if (!checksLeft)
    primaryComponentOKToEndSim();
  for (const auto &reg : expected)
    engine->read(reg.addr, reg.bytes.size(), [this, &reg](const std::vector<uint8_t> &d) {
      for (size_t j = 0; j < reg.bytes.size(); j++) {
        checkedBytes++;
        if (d[j] != reg.bytes[j] && mismatches++ < 8)
          out.output("%s: byte 0x%" PRIx64 ": expected %02x, got %02x\n", name.c_str(), reg.addr + j, reg.bytes[j], d[j]);
      }
      if (--checksLeft == 0)
        primaryComponentOKToEndSim();
    });
}

} // namespace SST::SodaSystem

#endif
