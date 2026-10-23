//
// RevSpikeCoProc.cpp
//

#include "RevSpikeCoProc.h"

#include "RevCore.h"
#include "RevFeature.h"
#include "RevMem.h"
#include "RevRegFile.h"

namespace SST::SodaSystem {

using namespace SST::RevCPU;

RevSpikeCoProc::RevSpikeCoProc(SST::ComponentId_t id, SST::Params &params, RevCore *parent)
    : RevCoProc(id, params, parent) {
  memory = loadUserSubComponent<StdMem>("memory", ComponentInfo::SHARE_NONE,
                                        getTimeConverter(params.find<std::string>("clock", "1GHz")),
                                        new StdMem::Handler<RevSpikeCoProc, &RevSpikeCoProc::handleMem>(this));
  if (!memory)
    output->fatal(CALL_INFO, -1, "no subcomponent in the memory slot\n");
}

bool RevSpikeCoProc::IssueInst(const RevFeature *F, RevRegFile *R, RevMem *M, uint32_t Inst) {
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
  // The core executes a NOP in its place and does not look at rd: mark it busy until the value is
  // written, so whatever reads it next waits.
  if (c.funct7 == 1 && c.rd != 0 && c.rd == c.rs1)
    output->fatal(CALL_INFO, -1, "LOAD64 with rd = rs1 = x%u: use an early-clobber output\n", c.rd);
  if (c.funct7 != 0 && c.rd != 0 && regWriters[{c.hart, c.rd}]++ == 0)
    parent->ExternalDepSet(CreatePasskey(), uint16_t(c.hart), uint16_t(c.rd), RevRegClass::RegGPR);
  output->verbose(CALL_INFO, 2, 0, "issue funct7=%u rd=x%u rs1=x%u rs2=x%u hart=%u\n", c.funct7, c.rd, c.rs1, c.rs2, c.hart);
  queue.push_back(c);
  return true;
}

// The core does not hazard-check the sources of an instruction it has turned into a NOP, so a
// load that is still outstanding may not have written them yet.
bool RevSpikeCoProc::ready(const Cmd &c, bool needRs2) {
  if (c.rs1 && parent->ExternalDepCheck(CreatePasskey(), uint16_t(c.hart), uint16_t(c.rs1), RevRegClass::RegGPR))
    return false;
  if (needRs2 && c.rs2 && parent->ExternalDepCheck(CreatePasskey(), uint16_t(c.hart), uint16_t(c.rs2), RevRegClass::RegGPR))
    return false;
  return true;
}

void RevSpikeCoProc::finishLoad(const Load &l, uint64_t value) {
  if (l.rd) {
    l.regs->SetX(l.rd, value);
    if (--regWriters[{l.hart, l.rd}] == 0)
      parent->ExternalDepClear(CreatePasskey(), uint16_t(l.hart), uint16_t(l.rd), RevRegClass::RegGPR);
  }
}

bool RevSpikeCoProc::ClockTick(SST::Cycle_t) {
  if (syncing || queue.empty())
    return true;
  Cmd c = queue.front();
  switch (c.funct7) {
  case 0: { // STORE64
    if (!ready(c, true))
      return true;
    const uint64_t addr = c.regs->GetX<uint64_t>(c.rs1), v = c.regs->GetX<uint64_t>(c.rs2);
    std::vector<uint8_t> b(8);
    for (unsigned i = 0; i < 8; i++)
      b[i] = (v >> (8 * i)) & 0xff;
    auto *req = new StdMem::Write(addr, 8, b);
    inflight[req->getID()] = Load{nullptr, 0, c.hart};
    writesPending++;
    memory->send(req);
    output->verbose(CALL_INFO, 2, 0, "store 0x%" PRIx64 " <- 0x%" PRIx64 "\n", addr, v);
    break;
  }
  case 1: { // LOAD64
    if (!ready(c, false))
      return true;
    const uint64_t addr = c.regs->GetX<uint64_t>(c.rs1);
    auto *req = new StdMem::Read(addr, 8);
    inflight[req->getID()] = Load{c.regs, c.rd, c.hart};
    memory->send(req);
    output->verbose(CALL_INFO, 2, 0, "load 0x%" PRIx64 " -> x%u\n", addr, c.rd);
    break;
  }
  case 2: // PENDING
    finishLoad(Load{c.regs, c.rd, c.hart}, inflight.size());
    break;
  case 3: { // SYNC
    syncing = true;
    syncCmd = c;
    c.mem->FenceMem(c.hart);
    MemReq req(0, 0, RevRegClass::RegGPR, c.hart, MemOp::MemOpREAD, false, [this](const MemReq &) {
      syncing = false;
      output->verbose(CALL_INFO, 2, 0, "sync done\n");
      finishLoad(Load{syncCmd.regs, syncCmd.rd, syncCmd.hart}, 0);
    });
    c.mem->ReadMem(c.hart, 0, 8, &syncBuf, req);
    break;
  }
  default:
    output->fatal(CALL_INFO, -1, "unknown funct7 %u\n", c.funct7);
  }
  queue.pop_front();
  return true;
}

void RevSpikeCoProc::handleMem(StdMem::Request *req) {
  auto it = inflight.find(req->getID());
  if (it == inflight.end())
    output->fatal(CALL_INFO, -1, "response to a request that was not sent\n");
  Load l = it->second;
  inflight.erase(it);
  if (auto *rr = dynamic_cast<StdMem::ReadResp *>(req)) {
    uint64_t v = 0;
    for (unsigned i = 0; i < 8 && i < rr->data.size(); i++)
      v |= uint64_t(rr->data[i]) << (8 * i);
    output->verbose(CALL_INFO, 2, 0, "read answered 0x%" PRIx64 "\n", v);
    finishLoad(l, v);
  } else {
    writesPending--;
  }
  delete req;
}

} // namespace SST::SodaSystem
