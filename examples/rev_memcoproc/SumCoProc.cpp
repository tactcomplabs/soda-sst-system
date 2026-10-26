//
// SumCoProc.cpp
//

#include "SumCoProc.h"

#include "RevCore.h"
#include "RevMem.h"

namespace SST::SodaExample {

using namespace SST::RevCPU;

SumCoProc::SumCoProc(SST::ComponentId_t id, SST::Params &params, RevCore *parent)
    : RevMemCoProc(id, params, parent, params.find<std::string>("clock", "1GHz")),
      maxOutstanding(params.find<unsigned>("maxOutstanding", 4)) {}

// The instructions arrive here when the core executes them, with the source registers read. All
// but START are answered at once.
bool SumCoProc::Command(const RevCoProcCmd &c, uint64_t &result) {
  if (c.custom != 0)
    return false;
  switch (c.funct7) {
  case 0: // SETARRAY
    if ((c.rs1 & 7) || (c.rs2 & 1))
      output->fatal(CALL_INFO, -1, "SETARRAY: the address must be 8-byte aligned and the count even\n");
    base = c.rs1;
    words = c.rs2;
    break;
  case 1: // START: begun in ClockTick, after the core's stores are in the memory system
    if (pending || syncing || running)
      output->fatal(CALL_INFO, -1, "START while the coprocessor is running\n");
    pending = true;
    start = {c.mem, c.hart};
    break;
  case 2: // STATUS
    result = pending || syncing || running ? 1 : everStarted ? 2 : 0;
    break;
  case 3: // RESULT
    result = sum;
    break;
  default:
    output->fatal(CALL_INFO, -1, "unknown command, funct7 = %u\n", c.funct7);
  }
  return true;
}

// The core's stores may still be queued in its own memory controller, and this coprocessor reads
// through a different port: a fence in the controller, then a read through it, which comes back
// only after everything queued before has gone out. Then the sum can begin.
bool SumCoProc::ClockTick(SST::Cycle_t) {
  if (!pending || syncing)
    return true;
  pending = false;
  syncing = true;
  start.mem->FenceMem(start.hart);
  MemReq req(0, 0, RevRegClass::RegGPR, start.hart, MemOp::MemOpREAD, false, [this](const MemReq &) {
    syncing = false;
    running = everStarted = true;
    sum = 0;
    nextAddr = base;
    endAddr = base + words * 4;
    outstanding = 0;
  });
  start.mem->ReadMem(start.hart, 0, 8, &syncBuf, req);
  return true;
}

// The coprocessor's own clock: one read (two words) per cycle, up to maxOutstanding in flight.
bool SumCoProc::MemClock(SST::Cycle_t) {
  if (!running)
    return false;
  if (nextAddr < endAddr && outstanding < maxOutstanding) {
    memory->send(new StdMem::Read(nextAddr, 8));
    nextAddr += 8;
    outstanding++;
  } else if (nextAddr >= endAddr && outstanding == 0) {
    running = false;
    output->verbose(CALL_INFO, 1, 0, "sum of %" PRIu64 " words: %" PRIu64 "\n", words, sum);
  }
  return false;
}

void SumCoProc::HandleMemory(StdMem::Request *req) {
  auto *resp = dynamic_cast<StdMem::ReadResp *>(req);
  if (!resp)
    output->fatal(CALL_INFO, -1, "unexpected response from memory\n");
  for (size_t i = 0; i + 3 < resp->data.size(); i += 4) {
    uint32_t w;
    memcpy(&w, &resp->data[i], 4);
    sum += w;
  }
  outstanding--;
  delete req;
}

} // namespace SST::SodaExample
