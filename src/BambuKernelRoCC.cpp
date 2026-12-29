//
// BambuKernelRoCC.cpp
//

#include "BambuKernelRoCC.h"

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

BambuKernelRoCC::BambuKernelRoCC(SST::ComponentId_t id, SST::Params &params)
    : Vanadis::VanadisRoCCInterface(id, params),
      maxInstructions(params.find<size_t>("max_instructions", 8)) {
  tc = registerClock(BambuKernelDevice::doubledClock(params),
                     new Clock::Handler<BambuKernelRoCC, &BambuKernelRoCC::kernelClock>(this));

  auto *model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    output->fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  auto *memory = loadUserSubComponent<StdMem>("memory_interface", ComponentInfo::SHARE_PORTS | ComponentInfo::INSERT_STATS, tc,
                                        new StdMem::Handler<BambuKernelRoCC, &BambuKernelRoCC::handleMem>(this));
  if (!memory)
    output->fatal(CALL_INFO, -1, "no subcomponent in the memory_interface slot\n");
  // parameters of the device that are wrong on a Vanadis core (docs/Maintaining.md, "The owner contract")
  if (params.find<int>("idealLatency", -1) >= 0)
    output->fatal(CALL_INFO, -1, "idealLatency is for the no-core path: on a core the program's data is in the system's "
                                 "memory, and the status record would go to the engine's own\n");
  if (!params.find<std::string>("globalsFile", "").empty())
    output->fatal(CALL_INFO, -1, "globalsFile does not work on Vanadis: it writes physical memory at the kernel's "
                                 "addresses, which are virtual here; the program writes the constants (<kernel>_start)\n");
  if (params.contains("relocateTo") && !params.contains("relocateSize"))
    output->fatal(CALL_INFO, -1, "relocateTo needs relocateSize (bambu_check.relocation_params gives both)\n");
  dev = std::make_unique<BambuKernelDevice>(*output, params, 0, model, memory,
                                            [this](const char *n) { return registerStatistic<uint64_t>(n); });
  engine = dev->engine();
  args.assign(engine->numArgs(), 0);
}

BambuKernelRoCC::~BambuKernelRoCC() {
  for (auto *c : queue) {
    delete c->inst;
    delete c;
  }
  delete response;
}

void BambuKernelRoCC::init(unsigned int phase) { dev->init(phase); }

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
    startNs = getCurrentSimTimeNano();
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
    dev->setup();
  }
  engine->step();
  if (engine->finished() && !reported) {
    reported = true;
    // the simulated times say when each kernel ran, against the other cores' work
    output->output("BambuKernelRoCC %s: kernel finished after %" PRIu64 " cycles, %" PRIu64 " reads, %" PRIu64
                   " writes, from %" PRIu64 " ns to %" PRIu64 " ns\n",
                   getName().c_str(), engine->cycles(), engine->reads, engine->writes, startNs,
                   uint64_t(getCurrentSimTimeNano()));
    if (statusAddr)
      engine->write(statusAddr, statusRecord(2, engine->cycles()));
  }
  return false;
}

void BambuKernelRoCC::handleMem(StdMem::Request *req) { dev->handleMem(req); }

} // namespace SST::SodaSystem
