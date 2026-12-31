//
// CalyxKernelEngine.cpp
//

#include "CalyxKernelEngine.h"

#include <algorithm>
#include <cstring>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

namespace {
const char *const SUFFIX = "_content_en";
}

CalyxKernelEngine::CalyxKernelEngine(SST::Output &out, const SST::Params &params, VerilatorSSTBase *model,
                                     StdMem *memory, const std::vector<std::string> &order, const StatReg &stat)
    : out(out), model(model), memory(memory) {
  resetCycles = params.find<unsigned>("resetCycles", resetCycles);
  maxCycles = params.find<uint64_t>("maxCycles", maxCycles);
  validStart = params.find<uint64_t>("validStart", validStart);
  validEnd = params.find<uint64_t>("validEnd", validEnd);

  for (const char *p : {"go", "done", "reset"})
    if (!model->isNamedPort(p))
      out.fatal(CALL_INFO, -1, "the kernel has no port %s (is it Calyx's main?)\n", p);

  // the memories are the ports named <m>_content_en
  for (const std::string &p : model->getPortsNames()) {
    if (p.size() <= strlen(SUFFIX) || p.compare(p.size() - strlen(SUFFIX), std::string::npos, SUFFIX))
      continue;
    Mem m;
    m.name = p.substr(0, p.size() - strlen(SUFFIX));
    for (const char *s : {"_addr0", "_write_en", "_write_data", "_read_data", "_done"})
      if (!model->isNamedPort(m.name + s))
        out.fatal(CALL_INFO, -1, "memory %s has no port %s%s\n", m.name.c_str(), m.name.c_str(), s);
    if (model->isNamedPort(m.name + "_addr1"))
      out.fatal(CALL_INFO, -1, "memory %s has more than one dimension, which is not handled yet\n", m.name.c_str());
    unsigned w = 0;
    model->getPortWidth(m.name + "_write_data", w);
    m.elemBytes = (w + 7) / 8;
    model->getPortWidth(m.name + "_addr0", m.addrBits);
    if (m.elemBytes > 64 || m.addrBits > 64)
      out.fatal(CALL_INFO, -1, "memory %s: elements wider than 512 bits are not handled\n", m.name.c_str());
    const auto at = std::find(order.begin(), order.end(), m.name);
    if (at == order.end())
      out.fatal(CALL_INFO, -1, "memory %s is not in the memories parameter\n", m.name.c_str());
    m.arg = at - order.begin();
    mems.push_back(std::move(m));
  }
  if (mems.size() != order.size())
    out.fatal(CALL_INFO, -1, "the memories parameter names %zu memories, the kernel has %zu\n", order.size(), mems.size());

  statCycles = stat("kernel_cycles");
  statReads = stat("kernel_reads");
  statWrites = stat("kernel_writes");
}

void CalyxKernelEngine::start(const std::vector<uint64_t> &args) {
  for (Mem &m : mems) {
    m.base = args.at(m.arg);
    m.busy = m.answered = m.doneHigh = false;
    out.verbose(CALL_INFO, 1, 0, "memory %s: %u-byte elements at 0x%" PRIx64 "\n", m.name.c_str(), m.elemBytes, m.base);
  }
  state = State::Reset;
  c = startCycle = doneCycle = reads = writes = 0;
  doneSeen = false;
}

void CalyxKernelEngine::writeVal(const std::string &port, uint64_t v) {
  unsigned w = 0;
  model->getPortWidth(port, w);
  std::vector<uint8_t> bytes((w + 7) / 8, 0);
  for (unsigned i = 0; i < bytes.size() && i < 8; i++)
    bytes[i] = (v >> (8 * i)) & 0xff;
  model->writePort(port, bytes);
}

uint64_t CalyxKernelEngine::readVal(const std::string &port) {
  const auto bytes = model->readPort(port);
  uint64_t v = 0;
  for (unsigned i = 0; i < bytes.size() && i < 8; i++)
    v |= uint64_t(bytes[i]) << (8 * i);
  return v;
}

void CalyxKernelEngine::step() {
  if (!running())
    return;
  const uint64_t n = c++;

  // reset high for resetCycles, then go, held until done (Calyx's go/done interface)
  if (n == 0) {
    writeVal("reset", 1);
    writeVal("go", 0);
    for (const Mem &m : mems) {
      writeVal(m.name + "_done", 0);
      writeVal(m.name + "_read_data", 0);
    }
    return;
  }
  if (n == resetCycles) {
    writeVal("reset", 0);
    return;
  }
  if (n == resetCycles + 1) {
    writeVal("go", 1);
    startCycle = n;
    state = State::Run;
    return;
  }
  if (state != State::Run)
    return;
  if (n - startCycle > maxCycles)
    out.fatal(CALL_INFO, -1, "kernel did not finish in %" PRIu64 " cycles\n", maxCycles);

  serve();

  if (!doneSeen && readBit("done")) {
    doneSeen = true;
    doneCycle = n;
    writeVal("go", 0);
  }
  if (doneSeen && std::none_of(mems.begin(), mems.end(), [](const Mem &m) { return m.busy || m.answered; })) {
    state = State::Finished;
    if (statCycles) statCycles->addData(cycles());
    if (statReads) statReads->addData(reads);
    if (statWrites) statWrites->addData(writes);
  }
}

// Per memory: raise done for one step when an answer is in, otherwise take a new request.
void CalyxKernelEngine::serve() {
  for (unsigned i = 0; i < mems.size(); i++) {
    Mem &m = mems[i];
    if (m.answered) {
      // the writes come before the reads: with useVPI each write re-evaluates the model
      std::vector<uint8_t> rd;
      unsigned w = 0;
      model->getPortWidth(m.name + "_read_data", w);
      rd.assign((w + 7) / 8, 0);
      std::copy_n(m.data.begin(), std::min(m.data.size(), rd.size()), rd.begin());
      model->writePort(m.name + "_read_data", rd);
      writeVal(m.name + "_done", 1);
      m.answered = m.busy = false;
      m.doneHigh = true;
      continue;   // content_en is still the request just answered
    }
    if (m.doneHigh) {
      writeVal(m.name + "_done", 0);
      m.doneHigh = false;
    }
    if (m.busy || !readBit(m.name + SUFFIX))
      continue;
    const uint64_t index = readVal(m.name + "_addr0");
    const bool write = readBit(m.name + "_write_en");
    std::vector<uint8_t> data;
    if (write) {
      data = model->readPort(m.name + "_write_data");
      data.resize(m.elemBytes, 0);
      writes++;
    } else {
      reads++;
    }
    out.verbose(CALL_INFO, 3, 0, "%s %s [%" PRIu64 "]\n", m.name.c_str(), write ? "W" : "R", index);
    m.busy = true;
    issue(i, m.base + index * m.elemBytes, write, data);
  }
}

void CalyxKernelEngine::issue(unsigned mi, uint64_t addr, bool write, const std::vector<uint8_t> &data) {
  Mem &m = mems[mi];
  if (addr < validStart || addr + m.elemBytes - 1 > validEnd)
    out.fatal(CALL_INFO, -1, "the kernel %s %u bytes at 0x%" PRIx64 ", outside the memory that is served (0x%" PRIx64
              " to 0x%" PRIx64 "): memory %s, argument %u, is at 0x%" PRIx64 "\n",
              write ? "wrote" : "read", m.elemBytes, addr, validStart, validEnd, m.name.c_str(), m.arg, m.base);
  if (!write)
    m.data.assign(m.elemBytes, 0);
  unsigned off = 0;
  while (off < m.elemBytes) {
    const uint64_t a = addr + off;
    const unsigned n = std::min<uint64_t>(m.elemBytes - off, lineSize - (a % lineSize));
    StdMem::Request *req;
    if (write)
      req = new StdMem::Write(a, n, std::vector<uint8_t>(data.begin() + off, data.begin() + off + n));
    else
      req = new StdMem::Read(a, n);
    inflight[req->getID()] = Part{mi, off, nullptr};
    m.partsLeft++;
    memory->send(req);
    off += n;
  }
}

void CalyxKernelEngine::read(uint64_t addr, unsigned size, std::function<void(const std::vector<uint8_t> &)> done) {
  auto own = std::make_shared<OwnRequest>();
  own->data.assign(size, 0);
  own->done = std::move(done);
  for (unsigned off = 0; off < size;) {
    const uint64_t a = addr + off;
    const unsigned n = std::min<uint64_t>(size - off, lineSize - (a % lineSize));
    auto *req = new StdMem::Read(a, n);
    inflight[req->getID()] = Part{0, off, own};
    own->partsLeft++;
    memory->send(req);
    off += n;
  }
}

void CalyxKernelEngine::write(uint64_t addr, const std::vector<uint8_t> &data) {
  auto own = std::make_shared<OwnRequest>();
  for (unsigned off = 0; off < data.size();) {
    const uint64_t a = addr + off;
    const unsigned n = std::min<uint64_t>(data.size() - off, lineSize - (a % lineSize));
    auto *req = new StdMem::Write(a, n, std::vector<uint8_t>(data.begin() + off, data.begin() + off + n));
    inflight[req->getID()] = Part{0, off, own};
    own->partsLeft++;
    memory->send(req);
    off += n;
  }
}

void CalyxKernelEngine::handleMem(StdMem::Request *req) {
  auto it = inflight.find(req->getID());
  if (it == inflight.end())
    out.fatal(CALL_INFO, -1, "response to a request that was not sent\n");
  const Part part = it->second;
  inflight.erase(it);
  std::vector<uint8_t> &data = part.own ? part.own->data : mems[part.mem].data;
  if (auto *rr = dynamic_cast<StdMem::ReadResp *>(req))
    std::copy_n(rr->data.begin(), std::min(rr->data.size(), data.size() - part.offset), data.begin() + part.offset);
  delete req;
  if (part.own) {
    if (--part.own->partsLeft == 0 && part.own->done)
      part.own->done(data);
  } else if (--mems[part.mem].partsLeft == 0) {
    mems[part.mem].answered = true;
  }
}

} // namespace SST::SodaSystem
