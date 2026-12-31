//
// ArrayKernelEngine.cpp
//

#include "ArrayKernelEngine.h"

#include <algorithm>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

ArrayKernelEngine::ArrayKernelEngine(SST::Output &out, const SST::Params &params, VerilatorSSTBase *model,
                                     StdMem *memory, const StatReg &stat)
    : out(out), model(model), memory(memory) {
  resetCycles = params.find<unsigned>("resetCycles", resetCycles);
  maxCycles = params.find<uint64_t>("maxCycles", maxCycles);
  validStart = params.find<uint64_t>("validStart", validStart);
  validEnd = params.find<uint64_t>("validEnd", validEnd);
  statCycles = stat("kernel_cycles");
  statReads = stat("kernel_reads");
  statWrites = stat("kernel_writes");
}

void ArrayKernelEngine::start(const std::vector<uint64_t> &args) {
  setArgs(args);
  state = State::Reset;
  c = startCycle = doneCycle = reads = writes = 0;
  doneSeen = false;
}

void ArrayKernelEngine::step() {
  if (!running())
    return;
  const uint64_t n = c++;
  if (n == 0) {
    setReset(true);
    return;
  }
  if (n == resetCycles) {
    setReset(false);
    return;
  }
  if (n == resetCycles + 1) {
    go();
    startCycle = n;
    state = State::Run;
    return;
  }
  if (state != State::Run)
    return;
  if (n - startCycle > maxCycles)
    out.fatal(CALL_INFO, -1, "kernel did not finish in %" PRIu64 " cycles\n", maxCycles);

  serve();
  if (!doneSeen && done()) {
    doneSeen = true;
    doneCycle = n;
  }
  if (doneSeen && idle()) {
    state = State::Finished;
    if (statCycles) statCycles->addData(cycles());
    if (statReads) statReads->addData(reads);
    if (statWrites) statWrites->addData(writes);
  }
}

unsigned ArrayKernelEngine::width(const std::string &port) {
  unsigned w = 0;
  if (!model->isNamedPort(port))
    out.fatal(CALL_INFO, -1, "the kernel has no port %s\n", port.c_str());
  model->getPortWidth(port, w);
  return w;
}

void ArrayKernelEngine::writeVal(const std::string &port, uint64_t v) {
  unsigned w = 0;
  model->getPortWidth(port, w);
  Bytes bytes((w + 7) / 8, 0);
  for (unsigned i = 0; i < bytes.size() && i < 8; i++)
    bytes[i] = (v >> (8 * i)) & 0xff;
  model->writePort(port, bytes);
}

uint64_t ArrayKernelEngine::readVal(const std::string &port) {
  const auto bytes = model->readPort(port);
  uint64_t v = 0;
  for (unsigned i = 0; i < bytes.size() && i < 8; i++)
    v |= uint64_t(bytes[i]) << (8 * i);
  return v;
}

void ArrayKernelEngine::issue(const std::string &array, unsigned arg, uint64_t base, uint64_t index, unsigned bytes,
                              const Bytes *writeData, std::function<void(const Bytes &)> answered) {
  const uint64_t addr = base + index * bytes;
  out.verbose(CALL_INFO, 3, 0, "%s %s [%" PRIu64 "]\n", array.c_str(), writeData ? "W" : "R", index);
  if (addr < validStart || addr + bytes - 1 > validEnd)
    out.fatal(CALL_INFO, -1, "the kernel %s %u bytes at 0x%" PRIx64 ", outside the memory that is served (0x%" PRIx64
              " to 0x%" PRIx64 "): %s, argument %u, is at 0x%" PRIx64 "\n",
              writeData ? "wrote" : "read", bytes, addr, validStart, validEnd, array.c_str(), arg, base);
  (writeData ? writes : reads)++;
  send(addr, bytes, writeData, std::move(answered));
}

void ArrayKernelEngine::read(uint64_t addr, unsigned size, std::function<void(const Bytes &)> done) {
  send(addr, size, nullptr, std::move(done));
}

void ArrayKernelEngine::write(uint64_t addr, const Bytes &data) { send(addr, data.size(), &data, nullptr); }

void ArrayKernelEngine::send(uint64_t addr, unsigned size, const Bytes *writeData,
                             std::function<void(const Bytes &)> answered) {
  auto r = std::make_shared<Request>();
  if (!writeData)
    r->data.assign(size, 0);
  r->answered = std::move(answered);
  for (unsigned off = 0; off < size;) {
    const uint64_t a = addr + off;
    const unsigned n = std::min<uint64_t>(size - off, lineSize - (a % lineSize));
    StdMem::Request *req;
    if (writeData)
      req = new StdMem::Write(a, n, Bytes(writeData->begin() + off, writeData->begin() + off + n));
    else
      req = new StdMem::Read(a, n);
    inflight[req->getID()] = Part{r, off};
    r->partsLeft++;
    memory->send(req);
    off += n;
  }
}

void ArrayKernelEngine::handleMem(StdMem::Request *req) {
  auto it = inflight.find(req->getID());
  if (it == inflight.end())
    out.fatal(CALL_INFO, -1, "response to a request that was not sent\n");
  const Part part = it->second;
  inflight.erase(it);
  Request &r = *part.request;
  if (auto *rr = dynamic_cast<StdMem::ReadResp *>(req))
    std::copy_n(rr->data.begin(), std::min(rr->data.size(), r.data.size() - part.offset), r.data.begin() + part.offset);
  delete req;
  if (--r.partsLeft == 0 && r.answered)
    r.answered(r.data);
}

} // namespace SST::SodaSystem
