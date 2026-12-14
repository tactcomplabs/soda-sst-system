//
// CalyxKernelHost.cpp
//

#include "CalyxKernelHost.h"

#include <algorithm>
#include <cstring>
#include <sstream>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

namespace {
const char *const SUFFIX = "_content_en";
}

CalyxKernelHost::CalyxKernelHost(SST::ComponentId_t id, const SST::Params &params) : SST::Component(id) {
  out.init("CalyxKernelHost[@p:@l]: ", params.find<int>("verbose", 0), 0, Output::STDOUT);
  resetCycles = params.find<unsigned>("resetCycles", resetCycles);
  maxCycles = params.find<uint64_t>("maxCycles", maxCycles);

  // a clock at twice the kernel's, stepping on its odd edges (BambuKernelEngine.h, Clocking)
  UnitAlgebra twice(params.find<std::string>("clockFreq", BAMBU_KERNEL_DEFAULT_CLOCK));
  twice *= 2;
  tc = registerClock(twice.toStringBestSI(), new Clock::Handler<CalyxKernelHost, &CalyxKernelHost::tick>(this));

  registerAsPrimaryComponent();
  primaryComponentDoNotEndSim();

  model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    out.fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  memory = loadUserSubComponent<StdMem>("memory", ComponentInfo::SHARE_NONE, tc,
                                        new StdMem::Handler<CalyxKernelHost, &CalyxKernelHost::handleMem>(this));
  if (!memory)
    out.fatal(CALL_INFO, -1, "no subcomponent in the memory slot\n");

  for (const char *p : {"go", "done", "reset"})
    if (!model->isNamedPort(p))
      out.fatal(CALL_INFO, -1, "the kernel has no port %s (is it Calyx's main?)\n", p);

  // where each memory lives: "name:address,name:address"
  std::unordered_map<std::string, uint64_t> bases;
  std::istringstream list(params.find<std::string>("memories", ""));
  for (std::string item; std::getline(list, item, ',');) {
    const auto colon = item.find(':');
    if (colon == std::string::npos)
      out.fatal(CALL_INFO, -1, "memories: '%s' is not name:address\n", item.c_str());
    bases[item.substr(0, colon)] = std::stoull(item.substr(colon + 1), nullptr, 0);
  }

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
    if (m.elemBytes > 8 || m.addrBits > 64)
      out.fatal(CALL_INFO, -1, "memory %s: elements wider than 64 bits are not handled\n", m.name.c_str());
    auto b = bases.find(m.name);
    if (b == bases.end())
      out.fatal(CALL_INFO, -1, "memory %s has no address in the memories parameter\n", m.name.c_str());
    m.base = b->second;
    out.verbose(CALL_INFO, 1, 0, "memory %s: %u-byte elements at 0x%" PRIx64 "\n", m.name.c_str(), m.elemBytes, m.base);
    mems.push_back(std::move(m));
  }
  if (mems.size() != bases.size())
    out.fatal(CALL_INFO, -1, "the memories parameter names %zu memories, the kernel has %zu\n", bases.size(), mems.size());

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

  statCycles = registerStatistic<uint64_t>("kernel_cycles");
  statReads = registerStatistic<uint64_t>("kernel_reads");
  statWrites = registerStatistic<uint64_t>("kernel_writes");
}

void CalyxKernelHost::init(unsigned int phase) {
  model->init(phase);
  memory->init(phase);
  if (phase == 0)
    for (const auto &r : image)
      memory->sendUntimedData(new StdMem::Write(r.addr, r.bytes.size(), r.bytes));
}

void CalyxKernelHost::setup() {
  model->setup();
  memory->setup();
  lineSize = memory->getLineSize() ? memory->getLineSize() : 64;
}

void CalyxKernelHost::finish() {
  model->finish();
  memory->finish();
  const bool pass = state == State::Finished && checking && checksLeft == 0 && mismatches == 0;
  out.output("CalyxKernelHost: %s: %" PRIu64 " kernel cycles, %" PRIu64 " reads, %" PRIu64 " writes, %" PRIu64
             " of %" PRIu64 " expected bytes wrong\n",
             pass ? "PASSED" : "FAILED", doneCycle - startCycle, reads, writes, mismatches, checkedBytes);
}

void CalyxKernelHost::writeVal(const std::string &port, uint64_t v) {
  unsigned w = 0;
  model->getPortWidth(port, w);
  std::vector<uint8_t> bytes((w + 7) / 8, 0);
  for (unsigned i = 0; i < bytes.size() && i < 8; i++)
    bytes[i] = (v >> (8 * i)) & 0xff;
  model->writePort(port, bytes);
}

uint64_t CalyxKernelHost::readVal(const std::string &port) {
  const auto bytes = model->readPort(port);
  uint64_t v = 0;
  for (unsigned i = 0; i < bytes.size() && i < 8; i++)
    v |= uint64_t(bytes[i]) << (8 * i);
  return v;
}

bool CalyxKernelHost::readBit(const std::string &port) { return readVal(port) & 1; }

bool CalyxKernelHost::tick(SST::Cycle_t cycle) {
  if (cycle & 1)
    step();
  return false;
}

void CalyxKernelHost::step() {
  if (state == State::Finished)
    return;
  const uint64_t n = c++;

  // reset high for resetCycles, then go, held until done (Calyx's go/done interface)
  if (n == 0) {
    state = State::Reset;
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
  if (doneSeen && inflight.empty() &&
      std::none_of(mems.begin(), mems.end(), [](const Mem &m) { return m.busy || m.answered; })) {
    state = State::Finished;
    if (statCycles) statCycles->addData(doneCycle - startCycle);
    if (statReads) statReads->addData(reads);
    if (statWrites) statWrites->addData(writes);
    startChecks();
  }
}

// Per memory: raise done for one step when an answer is in, otherwise take a new request.
void CalyxKernelHost::serve() {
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

void CalyxKernelHost::issue(unsigned mi, uint64_t addr, bool write, const std::vector<uint8_t> &data) {
  Mem &m = mems[mi];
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
    inflight[req->getID()] = Part{mi, off};
    m.partsLeft++;
    memory->send(req);
    off += n;
  }
}

void CalyxKernelHost::handleMem(StdMem::Request *req) {
  auto it = inflight.find(req->getID());
  if (it == inflight.end())
    out.fatal(CALL_INFO, -1, "response to a request that was not sent\n");
  const Part part = it->second;
  inflight.erase(it);
  if (part.region >= 0) {
    if (auto *rr = dynamic_cast<StdMem::ReadResp *>(req))
      checkAnswer(part, rr);
    delete req;
    return;
  }
  Mem &m = mems[part.mem];
  if (auto *rr = dynamic_cast<StdMem::ReadResp *>(req))
    std::copy_n(rr->data.begin(), std::min(rr->data.size(), m.data.size() - part.offset), m.data.begin() + part.offset);
  delete req;
  if (--m.partsLeft == 0)
    m.answered = true;
}

// Read the expected regions back through the memory system, so what sits dirty in a cache counts.
void CalyxKernelHost::startChecks() {
  checking = true;
  checksLeft = expected.size();
  if (!checksLeft) {
    primaryComponentOKToEndSim();
    return;
  }
  checkData.assign(expected.size(), {});
  checkParts.assign(expected.size(), 0);
  for (size_t r = 0; r < expected.size(); r++) {
    const auto &reg = expected[r];
    checkData[r].assign(reg.bytes.size(), 0);
    for (unsigned off = 0; off < reg.bytes.size();) {
      const uint64_t a = reg.addr + off;
      const unsigned n = std::min<uint64_t>(reg.bytes.size() - off, lineSize - (a % lineSize));
      auto *req = new StdMem::Read(a, n);
      inflight[req->getID()] = Part{0, off, int(r)};
      checkParts[r]++;
      memory->send(req);
      off += n;
    }
  }
}

void CalyxKernelHost::checkAnswer(const Part &part, StdMem::ReadResp *rr) {
  auto &d = checkData[part.region];
  std::copy_n(rr->data.begin(), std::min(rr->data.size(), d.size() - part.offset), d.begin() + part.offset);
  if (--checkParts[part.region])
    return;
  const auto &reg = expected[part.region];
  for (size_t j = 0; j < reg.bytes.size(); j++) {
    checkedBytes++;
    if (d[j] != reg.bytes[j] && mismatches++ < 8)
      out.output("CalyxKernelHost: byte 0x%" PRIx64 ": expected %02x, got %02x\n", reg.addr + j, reg.bytes[j], d[j]);
  }
  if (--checksLeft == 0)
    primaryComponentOKToEndSim();
}

} // namespace SST::SodaSystem
