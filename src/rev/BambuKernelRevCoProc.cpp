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

bool BambuKernelRevCoProc::IssueInst(const RevFeature *F, RevRegFile *R, RevMem *M, uint32_t Inst) {
  if ((Inst & 0x7f) != 0x0b) // custom-0
    return false;
  Cmd c;
  c.funct7 = Inst >> 25;
  c.rd = (Inst >> 7) & 0x1f;
  c.rs1 = (Inst >> 15) & 0x1f;
  c.rs2 = (Inst >> 20) & 0x1f;
  c.hart = F->GetHartToExecID();
  c.regs = R;
  c.mem = M;
  // Hold the hart until this instruction has taken its operands or written its answer; the stall
  // is applied in ClockTick, which Rev calls right after the core has executed the NOP.
  c.holdsHart = (c.funct7 == 0) || c.rd != 0;
  queue.push_back(c);
  return true;
}

// The core does not hazard-check the sources of an instruction it has turned into a NOP, so a load
// that is still outstanding may not have written them yet.
bool BambuKernelRevCoProc::ready(const Cmd &c, bool needRs2) {
  if (c.rs1 && parent->ExternalDepCheck(CreatePasskey(), uint16_t(c.hart), uint16_t(c.rs1), RevRegClass::RegGPR))
    return false;
  if (needRs2 && c.rs2 && parent->ExternalDepCheck(CreatePasskey(), uint16_t(c.hart), uint16_t(c.rs2), RevRegClass::RegGPR))
    return false;
  return true;
}

void BambuKernelRevCoProc::answer(const Cmd &c, uint64_t value) {
  if (c.rd)
    c.regs->SetX(c.rd, value);
  if (c.holdsHart)
    parent->ExternalReleaseHart(CreatePasskey(), uint16_t(c.hart));
}

bool BambuKernelRevCoProc::ClockTick(SST::Cycle_t) {
  for (auto &q : queue)
    if (q.holdsHart && !q.stallApplied) {
      parent->ExternalStallHart(CreatePasskey(), uint16_t(q.hart));
      q.stallApplied = true;
    }
  // take the operands of SETARG as soon as they are valid, wherever the command is in the queue
  for (auto &q : queue)
    if (q.funct7 == 0 && !q.captured && ready(q, true)) {
      q.v1 = q.regs->GetX<uint64_t>(q.rs1);
      q.v2 = q.regs->GetX<uint64_t>(q.rs2);
      q.captured = true;
    }
  if (syncing || queue.empty())
    return true;
  const Cmd c = queue.front();
  switch (c.funct7) {
  case 0: // SETARG
    if (!c.captured)
      return true;
    if (c.v1 >= args.size())
      output->fatal(CALL_INFO, -1, "SETARG %" PRIu64 ": the kernel has %zu arguments\n", c.v1, args.size());
    args[c.v1] = c.v2;
    output->verbose(CALL_INFO, 1, 0, "SETARG P%" PRIu64 " = 0x%" PRIx64 "\n", c.v1, c.v2);
    answer(c, 0);
    break;
  case 1: { // START
    if (engine->running())
      output->fatal(CALL_INFO, -1, "START while the kernel is running\n");
    syncing = true;
    c.mem->FenceMem(c.hart);
    MemReq req(0, 0, RevRegClass::RegGPR, c.hart, MemOp::MemOpREAD, false, [this, c](const MemReq &) {
      syncing = false;
      output->verbose(CALL_INFO, 1, 0, "starting the kernel\n");
      engine->start(args);
      everStarted = true;
      reported = false;
      answer(c, 0);
    });
    c.mem->ReadMem(c.hart, 0, 8, &syncBuf, req);
    break;
  }
  case 2: // STATUS
    answer(c, !everStarted ? 0 : engine->finished() ? 2 : 1);
    break;
  case 3: // CYCLES
    answer(c, engine->cycles());
    break;
  default:
    output->fatal(CALL_INFO, -1, "unknown kernel instruction, funct7 = %u\n", c.funct7);
  }
  queue.pop_front();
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
