//
// BambuKernelHost.cpp
//

#include "BambuKernelHost.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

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
  cfg.queueSize = params.find<unsigned>("queueSize", 4);
  cfg.resetCycles = params.find<unsigned>("resetCycles", 4);
  cfg.readSizeFromPort = params.find<int>("readSize", 0) != 0;
  cfg.baseAddr = params.find<uint64_t>("baseAddr", 0x40000000);
  cfg.maxCycles = params.find<uint64_t>("maxCycles", 200000000);
  cfg.idealLatency = params.find<int>("idealLatency", -1);
  runs = std::max(1u, params.find<unsigned>("runs", 1));

  // The model clocks itself at clockFreq; this clock runs at twice that and acts on the odd edges,
  // halfway between two edges of the model (see BambuKernelEngine).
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
  engine = std::make_unique<BambuKernelEngine>(out, model, memory, cfg);

  std::string err;
  const std::string imageFile = params.find<std::string>("imageFile", "");
  if (imageFile.empty() || !loadFile(imageFile, image, paramVals, err))
    out.fatal(CALL_INFO, -1, "image: %s\n", err.empty() ? "imageFile not set" : err.c_str());
  std::vector<uint64_t> unused;
  const std::string expectedFile = params.find<std::string>("expectedFile", "");
  if (!expectedFile.empty() && !loadFile(expectedFile, expected, unused, err))
    out.fatal(CALL_INFO, -1, "expected: %s\n", err.c_str());

  out.verbose(CALL_INFO, 1, 0, "%u argument ports, %zu image regions, %zu to check\n", engine->numArgs(),
              image.size(), expected.size());
}

void BambuKernelHost::init(unsigned int phase) {
  model->init(phase);
  memory->init(phase);
  if (phase == 0) {
    // the image goes straight into the memory behind the hierarchy, or into the ideal memory
    for (const Region &r : image) {
      if (engine->ideal())
        engine->loadIdeal(r.addr, r.bytes);
      else
        memory->sendUntimedData(new StdMem::Write(r.addr, r.bytes.size(), r.bytes));
    }
  }
}

void BambuKernelHost::setup() {
  model->setup();
  memory->setup();
  engine->setLineSize(memory->getLineSize());
}

void BambuKernelHost::finish() {
  model->finish();
  memory->finish();
  const bool pass = engine->finished() && checking && checksLeft == 0 && mismatches == 0 && checkedBytes;
  out.output("BambuKernelHost: %s: %" PRIu64 " kernel cycles, %" PRIu64 " reads, %" PRIu64
             " writes (%" PRIu64 " requests below the base address ignored), %" PRIu64 " of %" PRIu64
             " expected bytes wrong\n",
             pass ? "PASSED" : "FAILED", engine->cycles(), engine->reads, engine->writes, engine->ignored,
             mismatches, checkedBytes);
  if (runCycles.size() > 1) {
    out.output("BambuKernelHost: kernel cycles per run:");
    for (uint64_t c : runCycles)
      out.output(" %" PRIu64, c);
    out.output("\n");
  }
}

bool BambuKernelHost::tick(SST::Cycle_t cycle) {
  if (!(cycle & 1))
    return false;
  if (!started) {
    started = true;
    engine->start(paramVals);
  }
  engine->step();
  if (engine->finished() && !checking) {
    runCycles.push_back(engine->cycles());
    if (runCycles.size() < runs) {
      out.verbose(CALL_INFO, 1, 0, "run %zu took %" PRIu64 " cycles; starting the next\n", runCycles.size(), engine->cycles());
      engine->start(paramVals);
    } else {
      startChecks();
    }
  }
  return false;
}

void BambuKernelHost::handleMem(StdMem::Request *req) {
  if (!engine->handleMem(req))
    out.fatal(CALL_INFO, -1, "response to a request that was not sent\n");
}

void BambuKernelHost::startChecks() {
  checking = true;
  checksLeft = expected.size();
  if (!checksLeft) {
    primaryComponentOKToEndSim();
    return;
  }
  // read the expected regions back through the memory system, so what sits dirty in a cache counts
  for (size_t i = 0; i < expected.size(); i++) {
    engine->read(expected[i].addr, expected[i].bytes.size(), [this, i](const std::vector<uint8_t> &d) {
      const Region &r = expected[i];
      for (size_t j = 0; j < r.bytes.size(); j++) {
        checkedBytes++;
        if (j >= d.size() || d[j] != r.bytes[j]) {
          if (mismatches++ < 8)
            out.output("BambuKernelHost: byte 0x%" PRIx64 ": expected %02x, got %02x\n", r.addr + j,
                       r.bytes[j], j < d.size() ? d[j] : 0);
        }
      }
      if (--checksLeft == 0)
        primaryComponentOKToEndSim();
    });
  }
}

} // namespace SST::SodaSystem
