//
// BambuKernelEngine.cpp
//

#include "BambuKernelEngine.h"

#include <algorithm>
#include <cstdio>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

uint64_t BambuKernelEngine::field(const std::vector<uint8_t> &v, unsigned bit, unsigned n) {
  uint64_t r = 0;
  for (unsigned i = 0; i < n && i < 64; i++) {
    const unsigned b = bit + i;
    if (b / 8 < v.size() && ((v[b / 8] >> (b % 8)) & 1))
      r |= uint64_t(1) << i;
  }
  return r;
}

void BambuKernelEngine::writeVal(const std::string &p, uint64_t v) {
  unsigned w = 0;
  model->getPortWidth(p, w);
  std::vector<uint8_t> bytes((w + 7) / 8, 0);
  for (unsigned i = 0; i < bytes.size() && i < 8; i++)
    bytes[i] = (v >> (8 * i)) & 0xff;
  model->writePort(p, bytes);
}

BambuKernelEngine::BambuKernelEngine(SST::Output &o, VerilatorSSTBase *m, StdMem *mem, const Config &c)
    : out(o), model(m), memory(mem), cfg(c) {
  for (const char *p : {"Mout_oe_ram", "Mout_we_ram", "Mout_addr_ram", "Mout_Wdata_ram",
                        "Mout_data_ram_size", "M_Rdata_ram", "M_DataRdy", "Mout_back_pressure",
                        "start_port", "done_port", "reset"})
    if (!model->isNamedPort(p))
      out.fatal(CALL_INFO, -1, "the kernel has no port %s (is it a bambu kernel with memory ports?)\n", p);

  unsigned w = 0;
  model->getPortWidth("Mout_oe_ram", w);
  nch = w;
  model->getPortWidth("Mout_addr_ram", w);
  addrBits = w / nch;
  model->getPortWidth("Mout_Wdata_ram", w);
  wdataBits = w / nch;
  model->getPortWidth("Mout_data_ram_size", w);
  sizeBits = w / nch;
  model->getPortWidth("M_Rdata_ram", w);
  rdataBits = w / nch;
  if (wdataBits > 64 || rdataBits > 64 || addrBits > 64)
    out.fatal(CALL_INFO, -1, "channels wider than 64 bits are not supported\n");
  while (model->isNamedPort("P" + std::to_string(nParams)))
    nParams++;

  // an input nothing drives keeps its random start value, and the kernel then fails far from the cause (an
  // argument named after its C variable, say, gives a read from a random address): refuse the kernel instead
  std::string undriven;
  for (const std::string &p : model->getPortsNames()) {
    VPortType type = VPortType::V_OUTPUT;
    model->getPortType(p, type);
    bool driven = type == VPortType::V_OUTPUT;
    for (const char *k : {"clock", "reset", "start_port", "M_Rdata_ram", "M_DataRdy", "Mout_back_pressure"})
      driven = driven || p == k;
    for (unsigned i = 0; i < nParams && !driven; i++)
      driven = p == "P" + std::to_string(i);
    if (!driven)
      undriven += (undriven.empty() ? "" : ", ") + p;
  }
  if (!undriven.empty())
    out.fatal(CALL_INFO, -1,
              "the kernel has inputs that nothing drives: %s. Its arguments must be the ports P0, P1, ... without a gap, "
              "the names bambu gives the unnamed parameters of LLVM IR (clang -fdiscard-value-names)\n",
              undriven.c_str());

  chq.resize(nch);
  lastStall.assign(nch, false);
}

void BambuKernelEngine::start(const std::vector<uint64_t> &a) {
  if (running())
    out.fatal(CALL_INFO, -1, "start() while the kernel is running\n");
  args = a;
  for (auto &q : chq)
    q.clear();
  state = State::Reset;
  done = false;
  c = 0;
  startCycle = doneCycle = 0; // a second run must not see the first one's
  reads = writes = ignored = stalls = stallCycles = 0; // counted per run
  lastStall.assign(nch, false);          // and so is the stall state: a run must not inherit the last one's
}

void BambuKernelEngine::setLineSize(uint64_t n) {
  lineSize = n ? n : 64;
  if (cfg.relocSize && (cfg.relocTo - cfg.relocFrom) % lineSize)
    out.fatal(CALL_INFO, -1, "relocateTo - relocateFrom (0x%" PRIx64 ") is not a multiple of the cache line size, %" PRIu64 "\n",
              cfg.relocTo - cfg.relocFrom, lineSize);
}

void BambuKernelEngine::preload(uint64_t addr, const std::vector<uint8_t> &bytes) {
  addr = translate(addr);
  if (ideal()) {
    for (size_t i = 0; i < bytes.size(); i++)
      idealMem[addr + i] = bytes[i];
  } else {
    memory->sendUntimedData(new StdMem::Write(addr, bytes.size(), bytes));
  }
}

void BambuKernelEngine::checkRange(uint64_t kernelAddr, uint64_t addr, unsigned size, bool write) const {
  if (!cfg.validRange || (addr >= cfg.validStart && size && addr + size - 1 <= cfg.validEnd))
    return;
  std::string argList;
  for (size_t i = 0; i < args.size(); i++) {
    char b[48];
    snprintf(b, sizeof b, "%sP%zu=0x%" PRIx64, i ? ", " : "", i, args[i]);
    argList += b;
  }
  char moved[96] = "";
  if (addr != kernelAddr)
    snprintf(moved, sizeof moved, " (the kernel's own address 0x%" PRIx64 ", relocated)", kernelAddr);
  out.fatal(CALL_INFO, -1,
            "the kernel %s %u bytes at 0x%" PRIx64 "%s, outside the memory that is served, 0x%" PRIx64
            "-0x%" PRIx64 ". Its arguments: %s. A pointer that is not in that memory, or a kernel memory (its heap) the "
            "system does not provide: docs/Addressing.md\n",
            write ? "wrote" : "read", size, addr, moved, cfg.validStart, cfg.validEnd, argList.c_str());
}

void BambuKernelEngine::issue(uint64_t addr, unsigned size, bool write, const std::vector<uint8_t> &data,
                              const std::shared_ptr<Entry> &entry) {
  const uint64_t kernelAddr = addr;
  addr = translate(addr);
  checkRange(kernelAddr, addr, size, write);
  if (ideal()) {
    if (write) {
      for (unsigned i = 0; i < size; i++)
        idealMem[addr + i] = data[i];
    } else {
      entry->data.assign(size, 0);
      for (unsigned i = 0; i < size; i++) {
        auto it = idealMem.find(addr + i);
        if (it != idealMem.end())
          entry->data[i] = it->second;
      }
    }
    // issued in step c - 1 (c counts the steps taken, this one included); the earliest answer is
    // in step c
    entry->ready = true;
    entry->readyAt = c + cfg.idealLatency;
    return;
  }
  unsigned off = 0;
  while (off < size) {
    const uint64_t a = addr + off;
    const unsigned n = std::min<uint64_t>(size - off, lineSize - (a % lineSize));
    StdMem::Request *req;
    if (write)
      req = new StdMem::Write(a, n, std::vector<uint8_t>(data.begin() + off, data.begin() + off + n));
    else
      req = new StdMem::Read(a, n);
    inflight[req->getID()] = Part{entry, off};
    entry->partsLeft++;
    memory->send(req);
    off += n;
  }
}

void BambuKernelEngine::read(uint64_t addr, unsigned size,
                             std::function<void(const std::vector<uint8_t> &)> done) {
  if (ideal()) {
    addr = translate(addr);
    std::vector<uint8_t> d(size, 0);
    for (unsigned i = 0; i < size; i++) {
      auto it = idealMem.find(addr + i);
      if (it != idealMem.end())
        d[i] = it->second;
    }
    done(d);
    return;
  }
  auto e = std::make_shared<Entry>();
  e->data.assign(size, 0);
  e->onData = std::move(done);
  rawReads.push_back(e);
  issue(addr, size, false, {}, e);
}

void BambuKernelEngine::write(uint64_t addr, const std::vector<uint8_t> &data) {
  auto e = std::make_shared<Entry>();
  e->write = true;
  issue(addr, data.size(), true, data, e);
}

bool BambuKernelEngine::handleMem(StdMem::Request *req) {
  auto it = inflight.find(req->getID());
  if (it == inflight.end())
    return false;
  Part part = it->second;
  inflight.erase(it);

  if (auto *rr = dynamic_cast<StdMem::ReadResp *>(req)) {
    auto &d = part.entry->data;
    if (d.size() < part.offset + rr->data.size())
      d.resize(part.offset + rr->data.size(), 0);
    std::copy(rr->data.begin(), rr->data.end(), d.begin() + part.offset);
  }
  delete req;

  if (--part.entry->partsLeft)
    return true;
  part.entry->ready = true;
  if (part.entry->onData) {
    part.entry->onData(part.entry->data);
    rawReads.erase(std::remove(rawReads.begin(), rawReads.end(), part.entry), rawReads.end());
  }
  return true;
}

void BambuKernelEngine::step() {
  if (state == State::Idle || state == State::Finished)
    return;
  const uint64_t n = c++;

  // reset and start, the way the testbench's FSM does it
  if (n == 0) {
    writeVal("reset", 0);
    writeVal("start_port", 0);
    for (unsigned i = 0; i < nParams && i < args.size(); i++)
      writeVal("P" + std::to_string(i), args[i]);
  } else if (n == cfg.resetCycles) {
    writeVal("reset", 1);
  } else if (n == cfg.resetCycles + 2) {
    writeVal("start_port", 1);
  } else if (n == cfg.resetCycles + 3) {
    writeVal("start_port", 0);
    startCycle = n;
    state = State::Run;
  }
  // The kernel raises its first request in the cycle start_port is high.
  if (n < cfg.resetCycles + 2)
    return;

  if (state == State::Run && n - startCycle > cfg.maxCycles)
    out.fatal(CALL_INFO, -1, "kernel did not finish in %" PRIu64 " cycles\n", cfg.maxCycles);
  if (state == State::Run && (n - startCycle) % 10000 == 0)
    out.verbose(CALL_INFO, 1, 0, "cycle %" PRIu64 ": %" PRIu64 " reads, %" PRIu64 " writes, %zu in flight, done=%d\n",
                n - startCycle, reads, writes, inflight.size(), int(done));

  answerRequests();
  if (!done)
    takeRequests();

  if (state == State::Run && !done && field(model->readPort("done_port"), 0, 1)) {
    done = true;
    doneCycle = n;
  }
  if (done) {
    bool idle = inflight.empty();
    for (auto &q : chq)
      idle = idle && q.empty();
    if (idle) {
      state = State::Finished;
      if (stats.cycles) stats.cycles->addData(cycles());
      if (stats.reads) stats.reads->addData(reads);
      if (stats.writes) stats.writes->addData(writes);
      if (stats.stalls) stats.stalls->addData(stalls);
      if (stats.stallCycles) stats.stallCycles->addData(stallCycles);
      if (stats.ignored) stats.ignored->addData(ignored);
    }
  }
}

// Answer the oldest request of each channel whose data is in, and set back pressure as bambu's
// testbench does: held when one more request would fill the queue.
void BambuKernelEngine::answerRequests() {
  uint64_t rdy = 0, bp = 0;
  unsigned rdataWidth = 0;
  model->getPortWidth("M_Rdata_ram", rdataWidth);
  std::vector<uint8_t> rdata((rdataWidth + 7) / 8, 0);
  for (unsigned i = 0; i < nch; i++) {
    auto &q = chq[i];
    if (!q.empty() && q.front()->ready && c - 1 >= q.front()->readyAt) {
      const auto &e = q.front();
      if (!e->write) {
        // each channel owns rdataBits of the port, little-endian
        for (unsigned b = 0; b < rdataBits / 8 && b < e->data.size(); b++)
          rdata[i * rdataBits / 8 + b] = e->data[b];
      }
      rdy |= uint64_t(1) << i;
      q.pop_front();
    }
    if (cfg.queueSize > 1 ? q.size() >= cfg.queueSize - 1 : q.size() >= 1)
      bp |= uint64_t(1) << i;
  }
  // The writes come before the reads: with useVPI each write re-evaluates the model, so what is
  // read next already reflects them.
  model->writePort("M_Rdata_ram", rdata);
  writeVal("M_DataRdy", rdy);
  writeVal("Mout_back_pressure", bp);
  lastBp = bp;
}

void BambuKernelEngine::takeRequests() {
  const auto oe = model->readPort("Mout_oe_ram"), we = model->readPort("Mout_we_ram");
  const auto addr = model->readPort("Mout_addr_ram"), wd = model->readPort("Mout_Wdata_ram");
  const auto sz = model->readPort("Mout_data_ram_size");
  for (unsigned i = 0; i < nch; i++) {
    const bool isRead = field(oe, i, 1), isWrite = field(we, i, 1);
    if (!isRead && !isWrite)
      continue;
    if ((lastBp >> i) & 1) {
      stallCycles++;
      if (!lastStall[i])
        stalls++;
      lastStall[i] = true;
      continue;
    }
    lastStall[i] = false;
    const uint64_t a = field(addr, i * addrBits, addrBits);
    // like the testbench's memory, ignore what lies below the base address
    if (a < cfg.baseAddr) {
      if (ignored++ < 4)
        out.output("BambuKernelEngine: %s of 0x%" PRIx64 " is below the base address, ignored\n",
                   isWrite ? "write" : "read", a);
      continue;
    }
    auto e = std::make_shared<Entry>();
    e->write = isWrite;
    const unsigned bits = field(sz, i * sizeBits, sizeBits);
    out.verbose(CALL_INFO, 3, 0, "ch%u %s addr=0x%" PRIx64 " bits=%u\n", i, isWrite ? "W" : "R", a, bits);
    chq[i].push_back(e);
    if (isWrite) {
      const unsigned nb = std::max(1u, (bits + 7) / 8);
      const uint64_t v = field(wd, i * wdataBits, wdataBits);
      std::vector<uint8_t> data(nb);
      for (unsigned b = 0; b < nb; b++)
        data[b] = b < 8 ? (v >> (8 * b)) & 0xff : 0;
      writes++;
      issue(a, nb, true, data, e);
    } else {
      // the testbench always reads the channel's width; the kernel only uses what it asked for
      unsigned nb = rdataBits / 8;
      if (cfg.readSizeFromPort && bits)
        nb = std::min(nb, (bits + 7) / 8);
      reads++;
      issue(a, nb, false, {}, e);
    }
  }
}

} // namespace SST::SodaSystem
