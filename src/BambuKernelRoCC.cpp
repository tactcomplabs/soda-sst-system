//
// BambuKernelRoCC.cpp
//

#include "BambuKernelRoCC.h"

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

BambuKernelRoCC::BambuKernelRoCC(SST::ComponentId_t id, SST::Params &params)
    : Vanadis::VanadisRoCCInterface(id, params),
      maxInstructions(params.find<size_t>("max_instructions", 8)) {
  cfg.queueSize = params.find<unsigned>("queueSize", 4);
  cfg.resetCycles = params.find<unsigned>("resetCycles", 4);
  cfg.readSizeFromPort = params.find<int>("readSize", 0) != 0;
  cfg.baseAddr = params.find<uint64_t>("baseAddr", 0);
  cfg.maxCycles = params.find<uint64_t>("maxCycles", 200000000);

  // as in BambuKernelHost: twice the model's clock, acting on the odd edges
  UnitAlgebra twice(params.find<std::string>("clockFreq", "1GHz"));
  twice *= 2;
  tc = registerClock(twice.toStringBestSI(),
                     new Clock::Handler<BambuKernelRoCC, &BambuKernelRoCC::kernelClock>(this));

  model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    output->fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  memory = loadUserSubComponent<StdMem>("memory_interface", ComponentInfo::SHARE_PORTS | ComponentInfo::INSERT_STATS, tc,
                                        new StdMem::Handler<BambuKernelRoCC, &BambuKernelRoCC::handleMem>(this));
  if (!memory)
    output->fatal(CALL_INFO, -1, "no subcomponent in the memory_interface slot\n");
  engine = std::make_unique<BambuKernelEngine>(*output, model, memory, cfg);
  engine->setStats(BambuKernelEngine::makeStats(
      [this](const char *n) { return registerStatistic<uint64_t>(n); }));
  args.assign(engine->numArgs(), 0);
}

BambuKernelRoCC::~BambuKernelRoCC() {
  for (auto *c : queue) {
    delete c->inst;
    delete c;
  }
  delete response;
}

void BambuKernelRoCC::init(unsigned int phase) {
  model->init(phase);
  memory->init(phase);
}

void BambuKernelRoCC::push(Vanadis::RoCCCommand *cmd) {
  stat_rocc_issued->addData(1);
  queue.push_back(cmd);
}

Vanadis::RoCCResponse *BambuKernelRoCC::respond() {
  auto *r = response;
  response = nullptr;
  return r;
}

static std::vector<uint8_t> statusRecord(uint32_t state, uint64_t cycles) {
  std::vector<uint8_t> r(16, 0);
  for (unsigned i = 0; i < 4; i++)
    r[i] = (state >> (8 * i)) & 0xff;
  for (unsigned i = 0; i < 8; i++)
    r[8 + i] = (cycles >> (8 * i)) & 0xff;
  return r;
}

void BambuKernelRoCC::execute(const Vanadis::RoCCCommand &cmd) {
  output->verbose(CALL_INFO, 1, 0, "command %u rs1=0x%" PRIx64 " rs2=0x%" PRIx64 "\n", unsigned(cmd.inst->func7),
                  cmd.rs1, cmd.rs2);
  switch (cmd.inst->func7) {
  case 0: // SETARG
    if (cmd.rs1 >= args.size())
      output->fatal(CALL_INFO, -1, "SETARG %" PRIu64 ": the kernel has %zu arguments\n", cmd.rs1, args.size());
    args[cmd.rs1] = cmd.rs2;
    break;
  case 1: // START
    if (engine->running())
      output->fatal(CALL_INFO, -1, "START while the kernel is running\n");
    engine->start(args);
    reported = false;
    if (statusAddr)
      engine->write(statusAddr, statusRecord(1, 0));
    break;
  case 2: // SETSTATUS
    statusAddr = cmd.rs1;
    break;
  default:
    output->fatal(CALL_INFO, -1, "unknown kernel instruction, funct7 = %u\n", unsigned(cmd.inst->func7));
  }
}

// The core's clock: one instruction at a time, and the next only once the core has taken the
// answer to the last.
void BambuKernelRoCC::tick(uint64_t) {
  if (queue.empty() || response)
    return;
  Vanadis::RoCCCommand *cmd = queue.front();
  queue.pop_front();
  execute(*cmd);
  response = new Vanadis::RoCCResponse(cmd->inst->rd, 0);
  delete cmd->inst;
  delete cmd;
}

bool BambuKernelRoCC::kernelClock(SST::Cycle_t cycle) {
  if (!(cycle & 1))
    return false;
  if (!setUp) {
    setUp = true;
    model->setup();
    memory->setup();
    engine->setLineSize(memory->getLineSize());
  }
  engine->step();
  if (engine->finished() && !reported) {
    reported = true;
    output->output("BambuKernelRoCC: kernel finished after %" PRIu64 " cycles, %" PRIu64 " reads, %" PRIu64
                   " writes\n",
                   engine->cycles(), engine->reads, engine->writes);
    if (statusAddr)
      engine->write(statusAddr, statusRecord(2, engine->cycles()));
  }
  return false;
}

void BambuKernelRoCC::handleMem(StdMem::Request *req) {
  if (!engine->handleMem(req))
    output->fatal(CALL_INFO, -1, "response to a request that was not sent\n");
}

} // namespace SST::SodaSystem
