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
    : RevMemCoProc(id, params, parent, BambuKernelDevice::doubledClock(params)) {
  // the memory interface and the clock, at twice the model's, are the base class's (see
  // BambuKernelEngine for why the clock acts on the odd edges)
  auto *model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    output->fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  // parameters of the device that are wrong on a Rev core (docs/Maintaining.md, "The owner contract")
  if (params.find<int>("idealLatency", -1) >= 0)
    output->fatal(CALL_INFO, -1, "idealLatency is for the no-core path: on a core the program's data is in the "
                                 "system's memory\n");
  if (params.contains("relocateTo") && !params.contains("relocateSize"))
    output->fatal(CALL_INFO, -1, "relocateTo needs relocateSize (bambu_check.relocation_params gives both)\n");
  dev = std::make_unique<BambuKernelDevice>(*output, params, 0, model, memory,
                                            [this](const char *n) { return registerStatistic<uint64_t>(n); },
                                            false);
  engine = dev->engine();
  args.assign(engine->numArgs(), 0);
}

// the base class passes the lifecycle calls to the memory interface; the device does the model's
void BambuKernelRevCoProc::init(unsigned int phase) {
  RevMemCoProc::init(phase);
  dev->init(phase);
}

void BambuKernelRevCoProc::setup() {
  RevMemCoProc::setup();
  dev->setup();
}

void BambuKernelRevCoProc::complete(unsigned int phase) {
  if (phase == 0)
    output->verbose(CALL_INFO, 1, 0, "complete phase\n");
  RevMemCoProc::complete(phase);
}

void BambuKernelRevCoProc::finish() {
  RevMemCoProc::finish();
  dev->finish();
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

bool BambuKernelRevCoProc::MemClock(SST::Cycle_t cycle) {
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

void BambuKernelRevCoProc::HandleMemory(StdMem::Request *req) { dev->handleMem(req); }

} // namespace SST::SodaSystem
