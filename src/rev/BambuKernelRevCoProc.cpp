//
// BambuKernelRevCoProc.cpp
//

#include "BambuKernelRevCoProc.h"

#include "RevCore.h"
#include "RevFeature.h"
#include "RevMem.h"
#include "RevRegFile.h"

namespace SST::SodaSystem {

using namespace SST::RevCPU;
using namespace SST::VerilatorSST;

BambuKernelRevCoProc::BambuKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, RevCore *parent)
    : RevCoProc(id, params, parent) {
  cfg.queueSize = params.find<unsigned>("queueSize", 4);
  cfg.resetCycles = params.find<unsigned>("resetCycles", 4);
  cfg.readSizeFromPort = params.find<int>("readSize", 0) != 0;
  cfg.baseAddr = params.find<uint64_t>("baseAddr", 0);
  cfg.maxCycles = params.find<uint64_t>("maxCycles", 200000000);

  // The model clocks itself at clockFreq. This clock runs at twice that and acts on the odd edges,
  // halfway between two edges of the model (see BambuKernelEngine); Rev's own call of ClockTick,
  // once per core cycle, only works the instruction queue.
  UnitAlgebra twice(params.find<std::string>("clockFreq", "1GHz"));
  twice *= 2;
  auto tc = registerClock(twice.toStringBestSI(),
                          new Clock::Handler<BambuKernelRevCoProc, &BambuKernelRevCoProc::kernelClock>(this));

  model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    output->fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  memory = loadUserSubComponent<StdMem>("memory", ComponentInfo::SHARE_NONE, tc,
                                        new StdMem::Handler<BambuKernelRevCoProc, &BambuKernelRevCoProc::handleMem>(this));
  if (!memory)
    output->fatal(CALL_INFO, -1, "no subcomponent in the memory slot\n");
  engine = std::make_unique<BambuKernelEngine>(*output, model, memory, cfg);
  engine->setStats(BambuKernelEngine::makeStats(
      [this](const char *n) { return registerStatistic<uint64_t>(n); }));

  const std::string globalsFile = params.find<std::string>("globalsFile", "");
  if (!globalsFile.empty()) {
    BambuImage img;
    std::string err;
    if (!img.load(globalsFile, err))
      output->fatal(CALL_INFO, -1, "globalsFile: %s\n", err.c_str());
    globals = std::move(img.regions);
  }
  args.assign(engine->numArgs(), 0);
}

void BambuKernelRevCoProc::init(unsigned int phase) {
  model->init(phase);
  memory->init(phase);
  // the kernel's constants go straight into the memory behind the cache, as the standalone host
  // loads its image: the core cannot write to the kernel's own region
  if (phase == 0)
    for (const auto &r : globals)
      memory->sendUntimedData(new StdMem::Write(r.addr, r.bytes.size(), r.bytes));
}

void BambuKernelRevCoProc::setup() {
  model->setup();
  memory->setup();
  engine->setLineSize(memory->getLineSize());
}

void BambuKernelRevCoProc::complete(unsigned int phase) {
  if (phase == 0)
    output->verbose(CALL_INFO, 1, 0, "complete phase\n");
  memory->complete(phase);
}

void BambuKernelRevCoProc::finish() {
  model->finish();
  memory->finish();
}

// Commands arrive from the core's Xcoproc instructions, at execute, with the operands read and the
// answer taken by the core itself. SETARG, STATUS and CYCLES are answered at once; START is queued,
// since it has to wait for the core's stores.
bool BambuKernelRevCoProc::Command(const RevCoProcCmd &c, uint64_t &result) {
  if (c.custom != 0)
    return false;
  switch (c.funct7) {
  case 0: // SETARG
    if (c.rs1 >= args.size())
      output->fatal(CALL_INFO, -1, "SETARG %" PRIu64 ": the kernel has %zu arguments\n", c.rs1, args.size());
    args[c.rs1] = c.rs2;
    output->verbose(CALL_INFO, 1, 0, "SETARG P%" PRIu64 " = 0x%" PRIx64 "\n", c.rs1, c.rs2);
    break;
  case 1: // START
    if (engine->running() || syncing || !starts.empty())
      output->fatal(CALL_INFO, -1, "START while the kernel is running\n");
    starts.push_back({args, c.mem, c.hart});
    break;
  case 2: // STATUS: a START not yet begun counts as running
    result = !starts.empty() || syncing ? 1 : !everStarted ? 0 : engine->finished() ? 2 : 1;
    break;
  case 3: // CYCLES
    result = engine->cycles();
    break;
  default:
    output->fatal(CALL_INFO, -1, "unknown kernel command, funct7 = %u\n", c.funct7);
  }
  return true;
}

bool BambuKernelRevCoProc::ClockTick(SST::Cycle_t) {
  if (syncing || starts.empty())
    return true;
  // everything the core has queued must be in the memory system before the kernel starts: a fence,
  // then a read through the core's controller, which comes back after them
  const Start s = starts.front();
  starts.pop_front();
  syncing = true;
  s.mem->FenceMem(s.hart);
  MemReq req(0, 0, RevRegClass::RegGPR, s.hart, MemOp::MemOpREAD, false, [this, s](const MemReq &) {
    syncing = false;
    output->verbose(CALL_INFO, 1, 0, "starting the kernel\n");
    engine->start(s.args);
    everStarted = true;
    reported = false;
  });
  s.mem->ReadMem(s.hart, 0, 8, &syncBuf, req);
  return true;
}

bool BambuKernelRevCoProc::kernelClock(SST::Cycle_t cycle) {
  if (!(cycle & 1))
    return false;
  engine->step();
  if (engine->finished() && !reported) {
    reported = true;
    output->verbose(CALL_INFO, 1, 0, "kernel finished after %" PRIu64 " cycles, %" PRIu64 " reads, %" PRIu64
                   " writes\n",
                   engine->cycles(), engine->reads, engine->writes);
  }
  return false;
}

void BambuKernelRevCoProc::handleMem(StdMem::Request *req) {
  if (!engine->handleMem(req))
    output->fatal(CALL_INFO, -1, "response to a request that was not sent\n");
}

} // namespace SST::SodaSystem
