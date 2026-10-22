//
// BambuKernelHost.cpp
//

#include "BambuKernelHost.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

uint64_t BambuKernelHost::field(const std::vector<uint8_t> &v, unsigned bit, unsigned n) {
  uint64_t r = 0;
  for (unsigned i = 0; i < n && i < 64; i++) {
    const unsigned b = bit + i;
    if (b / 8 < v.size() && ((v[b / 8] >> (b % 8)) & 1))
      r |= uint64_t(1) << i;
  }
  return r;
}

void BambuKernelHost::writeVal(const std::string &p, uint64_t v) {
  unsigned w = 0;
  model->getPortWidth(p, w);
  std::vector<uint8_t> bytes((w + 7) / 8, 0);
  for (unsigned i = 0; i < bytes.size() && i < 8; i++)
    bytes[i] = (v >> (8 * i)) & 0xff;
  model->writePort(p, bytes);
}

// Lines (as in bambu's tb_shim_pkg.sv): "w <run> <id> <element> <value>" sets argument P<id>;
// "m <run> <id> <addr> <bytes> <hex>" is a memory region, the hex string most significant byte
// first. Run, id and <bytes> are decimal, the rest hex.
bool BambuKernelHost::loadFile(const std::string &path, std::vector<Region> &regions,
                               std::vector<uint64_t> &params, std::string &err) {
  std::ifstream f(path);
  if (!f) {
    err = "cannot open " + path;
    return false;
  }
  std::string line;
  while (std::getline(f, line)) {
    std::istringstream is(line);
    std::string kind, zero;
    is >> kind >> zero;
    if (kind == "w") {
      unsigned idx;
      uint64_t elem, val;
      is >> std::dec >> idx >> std::hex >> elem >> val;
      if (params.size() <= idx)
        params.resize(idx + 1, 0);
      params[idx] = val;
    } else if (kind == "m") {
      unsigned id;
      uint64_t addr;
      unsigned size;
      std::string hex;
      is >> std::dec >> id >> std::hex >> addr >> std::dec >> size >> hex;
      if (hex.size() != 2 * size) {
        err = "bad region in " + path + ": " + line.substr(0, 40);
        return false;
      }
      Region r;
      r.addr = addr;
      r.bytes.resize(size);
      for (unsigned j = 0; j < size; j++)
        r.bytes[j] = uint8_t(std::stoul(hex.substr(hex.size() - 2 * (j + 1), 2), nullptr, 16));
      regions.push_back(std::move(r));
    }
  }
  return true;
}

BambuKernelHost::BambuKernelHost(SST::ComponentId_t id, const SST::Params &params)
    : SST::Component(id) {
  out.init("BambuKernelHost[@p:@l]: ", params.find<int>("verbose", 0), 0, Output::STDOUT);

  const std::string freq = params.find<std::string>("clockFreq", "1GHz");
  queueSize = params.find<unsigned>("queueSize", 4);
  resetCycles = params.find<unsigned>("resetCycles", 4);
  readSizeFromPort = params.find<int>("readSize", 0) != 0;
  maxCycles = params.find<uint64_t>("maxCycles", 200000000);
  lockstep = params.find<int>("lockstep", 1) != 0;
  fixedLatency = params.find<unsigned>("fixedLatency", 0);
  baseAddr = params.find<uint64_t>("baseAddr", 0x40000000);

  // The model clocks itself at clockFreq. This clock runs at twice that and acts on every other
  // edge, which lands halfway between two edges of the model: the kernel's outputs have settled
  // from the previous edge, and what is written now is what it samples at the next one.
  UnitAlgebra twice(freq);
  twice *= 2;
  tc = registerClock(twice.toStringBestSI(),
                     new Clock::Handler<BambuKernelHost, &BambuKernelHost::tick>(this));

  registerAsPrimaryComponent();
  primaryComponentDoNotEndSim();

  model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    out.fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  memory = loadUserSubComponent<StdMem>("memory", ComponentInfo::SHARE_NONE, tc,
                                        new StdMem::Handler<BambuKernelHost, &BambuKernelHost::handleMem>(this));
  if (!memory)
    out.fatal(CALL_INFO, -1, "no subcomponent in the memory slot\n");

  statReads = registerStatistic<uint64_t>("reads");
  statWrites = registerStatistic<uint64_t>("writes");
  statStalls = registerStatistic<uint64_t>("stalls");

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

  chq.resize(nch);
  lastStall.assign(nch, false);

  std::string err;
  const std::string imageFile = params.find<std::string>("imageFile", "");
  if (imageFile.empty() || !loadFile(imageFile, image, paramVals, err))
    out.fatal(CALL_INFO, -1, "image: %s\n", err.empty() ? "imageFile not set" : err.c_str());
  std::vector<uint64_t> unused;
  const std::string expectedFile = params.find<std::string>("expectedFile", "");
  if (!expectedFile.empty() && !loadFile(expectedFile, expected, unused, err))
    out.fatal(CALL_INFO, -1, "expected: %s\n", err.c_str());
  checkData.resize(expected.size());

  out.verbose(CALL_INFO, 1, 0, "%u channels, %u argument ports, %zu image regions, %zu to check\n",
              nch, nParams, image.size(), expected.size());
}

void BambuKernelHost::init(unsigned int phase) {
  model->init(phase);
  memory->init(phase);
  if (phase == 0) {
    // the image goes straight into the memory behind the hierarchy
    for (const Region &r : image) {
      if (fixedLatency)
        for (size_t i = 0; i < r.bytes.size(); i++)
          local[r.addr + i] = r.bytes[i];
      else
        memory->sendUntimedData(new StdMem::Write(r.addr, r.bytes.size(), r.bytes));
    }
  }
}

void BambuKernelHost::setup() {
  model->setup();
  memory->setup();
  if (memory->getLineSize())
    lineSize = memory->getLineSize();
}

void BambuKernelHost::finish() {
  model->finish();
  memory->finish();
  out.output("BambuKernelHost: %s: %" PRIu64 " kernel cycles, %" PRIu64 " reads, %" PRIu64
             " writes (%" PRIu64 " requests below the base address ignored), %" PRIu64 " of %" PRIu64 " expected bytes wrong\n",
             (done && mismatches == 0 && checkedBytes) ? "PASSED" : "FAILED",
             doneCycle - startCycle, reads, writes, ignored, mismatches, checkedBytes);
  if (out.getVerboseLevel() > 0) {
    std::map<std::string, uint64_t> sorted(latencies.begin(), latencies.end());
    for (auto &kv : sorted)
      out.output("  latency %s cycles: %" PRIu64 "\n", kv.first.c_str(), kv.second);
  }
  if (readSizeFromPort || out.getVerboseLevel() > 0)
    for (auto &kv : readSizes)
      out.output("  read of %u bits: %" PRIu64 "\n", kv.first, kv.second);
}

bool BambuKernelHost::tick(SST::Cycle_t) {
  // act on the first of every pair of ticks
  if (halfTicks++ & 1)
    return false;
  step();
  return false;
}

void BambuKernelHost::issue(uint64_t addr, unsigned size, bool write, const std::vector<uint8_t> &data,
                            const std::shared_ptr<Entry> &entry, int check) {
  if (fixedLatency) {
    if (write) {
      for (unsigned i = 0; i < size; i++)
        local[addr + i] = data[i];
    } else {
      entry->data.assign(size, 0);
      for (unsigned i = 0; i < size; i++) {
        auto it = local.find(addr + i);
        if (it != local.end())
          entry->data[i] = it->second;
      }
    }
    entry->ready = true;
    entry->readyAt = cycle + fixedLatency;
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
    inflight[req->getID()] = Part{entry, off, check, a - off};
    entry->partsLeft++;
    memory->send(req);
    off += n;
  }
}

void BambuKernelHost::handleMem(StdMem::Request *req) {
  auto it = inflight.find(req->getID());
  if (it == inflight.end())
    out.fatal(CALL_INFO, -1, "response to a request that was not sent\n");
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
    return;
  part.entry->ready = true;
  if (!part.entry->write && part.check < 0 && out.getVerboseLevel() >= 3) {
    uint64_t v = 0;
    for (unsigned b = 0; b < 8 && b < part.entry->data.size(); b++)
      v |= uint64_t(part.entry->data[b]) << (8 * b);
    out.verbose(CALL_INFO, 3, 0, "RESP read addr=0x%" PRIx64 " data=0x%" PRIx64 "\n", part.addr, v);
  }

  if (part.check >= 0) {
    const Region &r = expected[part.check];
    const auto &d = part.entry->data;
    for (size_t i = 0; i < r.bytes.size(); i++) {
      checkedBytes++;
      if (i >= d.size() || d[i] != r.bytes[i]) {
        if (mismatches++ < 8)
          out.output("BambuKernelHost: byte 0x%" PRIx64 ": expected %02x, got %02x\n", r.addr + i,
                     r.bytes[i], i < d.size() ? d[i] : 0);
      }
    }
    if (--checksLeft == 0)
      finishRun();
  }
}

void BambuKernelHost::startChecks() {
  checking = true;
  checksLeft = expected.size();
  if (fixedLatency) {
    for (const Region &r : expected)
      for (size_t i = 0; i < r.bytes.size(); i++) {
        auto it = local.find(r.addr + i);
        checkedBytes++;
        if ((it == local.end() ? 0 : it->second) != r.bytes[i])
          mismatches++;
      }
    finishRun();
    return;
  }
  if (!checksLeft) {
    finishRun();
    return;
  }
  for (size_t i = 0; i < expected.size(); i++) {
    auto e = std::make_shared<Entry>();
    e->data.assign(expected[i].bytes.size(), 0);
    issue(expected[i].addr, expected[i].bytes.size(), false, {}, e, int(i));
  }
}

void BambuKernelHost::finishRun() {
  primaryComponentOKToEndSim();
}

void BambuKernelHost::step() {
  const uint64_t c = cycle++;

  // reset and start, the way the testbench's FSM does it
  if (c == 0) {
    writeVal("reset", 0);
    writeVal("start_port", 0);
    for (unsigned i = 0; i < nParams && i < paramVals.size(); i++)
      writeVal("P" + std::to_string(i), paramVals[i]);
  } else if (c == resetCycles) {
    writeVal("reset", 1);
  } else if (c == resetCycles + 2) {
    writeVal("start_port", 1);
  } else if (c == resetCycles + 3) {
    writeVal("start_port", 0);
    started = true;
    startCycle = c;
  }
  if (started && (c - startCycle) % 10000 == 0)
    out.verbose(CALL_INFO, 1, 0, "cycle %" PRIu64 ": %" PRIu64 " reads, %" PRIu64 " writes, %zu in flight, done=%d\n",
                c - startCycle, reads, writes, inflight.size(), int(done));

  if (c - startCycle > maxCycles)
    out.fatal(CALL_INFO, -1, "kernel did not finish in %" PRIu64 " cycles\n", maxCycles);

  // 1. answer the oldest request of each channel, if its data is in
  uint64_t rdy = 0, bp = 0;
  unsigned rdataWidth = 0;
  model->getPortWidth("M_Rdata_ram", rdataWidth);
  std::vector<uint8_t> rdata((rdataWidth + 7) / 8, 0);
  std::vector<unsigned> pending(nch);
  // A channel's oldest request is answered once its data is in. With lockstep the requests the
  // kernel made in the same cycle on other channels must be in as well, and answered together.
  std::vector<bool> answer(nch, false);
  for (unsigned i = 0; i < nch; i++) {
    auto &q = chq[i];
    if (q.empty() || !q.front()->ready || q.front()->readyAt > c)
      continue;
    answer[i] = true;
    if (!lockstep)
      continue;
    for (unsigned j = 0; j < nch && answer[i]; j++) {
      if (j == i)
        continue;
      for (size_t k = 0; k < chq[j].size(); k++) {
        if (chq[j][k]->issued != q.front()->issued)
          continue;
        if (k != 0 || !chq[j][0]->ready || chq[j][0]->readyAt > c)
          answer[i] = false;
        break;
      }
    }
  }
  for (unsigned i = 0; i < nch; i++) {
    auto &q = chq[i];
    if (answer[i]) {
      const auto &e = q.front();
      if (!e->write) {
        // each channel owns rdataBits of the port, little-endian
        for (unsigned b = 0; b < rdataBits / 8 && b < e->data.size(); b++)
          rdata[i * rdataBits / 8 + b] = e->data[b];
      }
      rdy |= uint64_t(1) << i;
      latencies[(e->write ? "W " : "R ") + std::to_string(c - e->issued)]++;
      q.pop_front();
    }
    pending[i] = q.size();
    // back pressure as bambu's testbench computes it: held when one more request would fill the queue
    if (queueSize > 1 ? pending[i] >= queueSize - 1 : pending[i] >= 1)
      bp |= uint64_t(1) << i;
  }

  // The writes come before the reads: with useVPI each write re-evaluates the model, so what is
  // read next already reflects them.
  model->writePort("M_Rdata_ram", rdata);
  writeVal("M_DataRdy", rdy);
  writeVal("Mout_back_pressure", bp);

  if (!checking) {
    // 2. take what the kernel asks for
    const auto oe = readPort("Mout_oe_ram"), we = readPort("Mout_we_ram");
    const auto addr = readPort("Mout_addr_ram"), wd = readPort("Mout_Wdata_ram");
    const auto sz = readPort("Mout_data_ram_size");
    for (unsigned i = 0; i < nch; i++) {
      const bool isRead = field(oe, i, 1), isWrite = field(we, i, 1);
      if (!isRead && !isWrite)
        continue;
      if ((bp >> i) & 1) {
        if (!lastStall[i])
          statStalls->addData(1);
        lastStall[i] = true;
        continue;
      }
      lastStall[i] = false;
      // like the testbench's memory, ignore what lies below the base address
      if (field(addr, i * addrBits, addrBits) < baseAddr) {
        if (ignored++ < 4)
          out.output("BambuKernelHost: cycle %" PRIu64 ": %s of 0x%" PRIx64 " is below the base address, ignored\n",
                     c, isWrite ? "write" : "read", field(addr, i * addrBits, addrBits));
        continue;
      }
      auto e = std::make_shared<Entry>();
      e->write = isWrite;
      e->issued = c;
      out.verbose(CALL_INFO, 3, 0, "cycle %" PRIu64 " ch%u %s addr=0x%" PRIx64 " bits=%" PRIu64 " wdata=0x%" PRIx64 "\n", c, i,
                  isWrite ? "W" : "R", field(addr, i * addrBits, addrBits), field(sz, i * sizeBits, sizeBits),
                  field(wd, i * wdataBits, wdataBits));
      const uint64_t a = field(addr, i * addrBits, addrBits);
      const unsigned bits = field(sz, i * sizeBits, sizeBits);
      if (isWrite) {
        const unsigned n = std::max(1u, (bits + 7) / 8);
        const uint64_t v = field(wd, i * wdataBits, wdataBits);
        std::vector<uint8_t> data(n);
        for (unsigned b = 0; b < n; b++)
          data[b] = b < 8 ? (v >> (8 * b)) & 0xff : 0;
        writes++;
        statWrites->addData(1);
        chq[i].push_back(e);
        issue(a, n, true, data, e, -1);
      } else {
        unsigned n = rdataBits / 8;
        readSizes[bits]++;
        if (readSizeFromPort && bits)
          n = std::min(n, (bits + 7) / 8);
        reads++;
        statReads->addData(1);
        chq[i].push_back(e);
        issue(a, n, false, {}, e, -1);
      }
    }

    // 3. done: wait for the memory system to drain, then check
    if (started && !done && field(readPort("done_port"), 0, 1)) {
      done = true;
      doneCycle = c;
    }
  }
  if (done && !checking) {
    bool idle = inflight.empty();
    for (auto &q : chq)
      idle = idle && q.empty();
    if (idle)
      startChecks();
  }
}

} // namespace SST::SodaSystem
