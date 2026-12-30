//
// KernelRevCoProc.cpp
//

#include "KernelRevCoProc.h"

#include "RevCore.h"
#include "RevFeature.h"
#include "RevMem.h"
#include "RevRegFile.h"

#include "BambuKernelDevice.h"   // doubledClock

namespace SST::SodaSystem {

using namespace SST::RevCPU;

KernelRevCoProc::KernelRevCoProc(SST::ComponentId_t id, SST::Params &params, RevCore *parent)
    : RevMemCoProc(id, params, parent, BambuKernelDevice::doubledClock(params)) {}

void KernelRevCoProc::setKernel(KernelEngine *k) {
  kernel = k;
  args.assign(kernel->numArgs(), 0);
}

// Commands arrive from the core's Xcoproc instructions, at execute, with the operands read and the
// answer taken by the core itself. SETARG, STATUS and CYCLES are answered at once; START is queued,
// since it has to wait for the core's stores.
bool KernelRevCoProc::Command(const RevCoProcCmd &c, uint64_t &result) {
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
    if (kernel->running() || syncing || !starts.empty())
      output->fatal(CALL_INFO, -1, "START while the kernel is running\n");
    starts.push_back({args, c.mem, c.hart});
    break;
  case 2: // STATUS: a START not yet begun counts as running
    result = !starts.empty() || syncing ? 1 : !everStarted ? 0 : kernel->finished() ? 2 : 1;
    break;
  case 3: // CYCLES
    result = kernel->cycles();
    break;
  default:
    output->fatal(CALL_INFO, -1, "unknown kernel command, funct7 = %u\n", c.funct7);
  }
  return true;
}

bool KernelRevCoProc::ClockTick(SST::Cycle_t) {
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
    kernel->start(s.args);
    everStarted = true;
    reported = false;
  });
  s.mem->ReadMem(s.hart, 0, 8, &syncBuf, req);
  return true;
}

bool KernelRevCoProc::MemClock(SST::Cycle_t cycle) {
  if (!(cycle & 1))
    return false;
  kernel->step();
  if (kernel->finished() && !reported) {
    reported = true;
    output->verbose(CALL_INFO, 1, 0, "kernel finished after %" PRIu64 " cycles, %" PRIu64 " reads, %" PRIu64
                   " writes\n",
                   kernel->cycles(), kernel->reads, kernel->writes);
  }
  return false;
}

} // namespace SST::SodaSystem
