//
// KernelRoCC.cpp
//

#include "KernelRoCC.h"

#include "BambuKernelDevice.h"   // doubledClock

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

KernelRoCC::KernelRoCC(SST::ComponentId_t id, SST::Params &params, const char *name)
    : Vanadis::VanadisRoCCInterface(id, params), name(name),
      maxInstructions(params.find<size_t>("max_instructions", 8)) {
  auto tc = registerClock(BambuKernelDevice::doubledClock(params),
                          new Clock::Handler<KernelRoCC, &KernelRoCC::kernelClock>(this));

  model = loadUserSubComponent<VerilatorSSTBase>("model");
  if (!model)
    output->fatal(CALL_INFO, -1, "no subcomponent in the model slot\n");
  memory = loadUserSubComponent<StdMem>("memory_interface", ComponentInfo::SHARE_PORTS | ComponentInfo::INSERT_STATS, tc,
                                        new StdMem::Handler<KernelRoCC, &KernelRoCC::handleMem>(this));
  if (!memory)
    output->fatal(CALL_INFO, -1, "no subcomponent in the memory_interface slot\n");
}

KernelRoCC::~KernelRoCC() {
  for (auto *c : queue) {
    delete c->inst;
    delete c;
  }
  delete response;
}

void KernelRoCC::setKernel(KernelEngine *k) {
  kernel = k;
  args.assign(kernel->numArgs(), 0);
}

void KernelRoCC::push(Vanadis::RoCCCommand *cmd) {
  stat_rocc_issued->addData(1);
  queue.push_back(cmd);
}

Vanadis::RoCCResponse *KernelRoCC::respond() {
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

void KernelRoCC::execute(const Vanadis::RoCCCommand &cmd) {
  output->verbose(CALL_INFO, 1, 0, "command %u rs1=0x%" PRIx64 " rs2=0x%" PRIx64 "\n", unsigned(cmd.inst->func7),
                  cmd.rs1, cmd.rs2);
  switch (cmd.inst->func7) {
  case 0: // SETARG
    if (cmd.rs1 >= args.size())
      output->fatal(CALL_INFO, -1, "SETARG %" PRIu64 ": the kernel has %zu arguments\n", cmd.rs1, args.size());
    args[cmd.rs1] = cmd.rs2;
    break;
  case 1: // START
    if (kernel->running())
      output->fatal(CALL_INFO, -1, "START while the kernel is running\n");
    kernel->start(args);
    startNs = getCurrentSimTimeNano();
    reported = false;
    if (statusAddr)
      kernel->write(statusAddr, statusRecord(1, 0));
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
void KernelRoCC::tick(uint64_t) {
  if (queue.empty() || response)
    return;
  Vanadis::RoCCCommand *cmd = queue.front();
  queue.pop_front();
  execute(*cmd);
  response = new Vanadis::RoCCResponse(cmd->inst->rd, 0);
  delete cmd->inst;
  delete cmd;
}

bool KernelRoCC::kernelClock(SST::Cycle_t cycle) {
  if (!(cycle & 1))
    return false;
  if (!setUp) {
    setUp = true;
    setupKernel();
  }
  kernel->step();
  if (kernel->finished() && !reported) {
    reported = true;
    // the simulated times say when each kernel ran, against the other cores' work
    output->output("%s %s: kernel finished after %" PRIu64 " cycles, %" PRIu64 " reads, %" PRIu64
                   " writes, from %" PRIu64 " ns to %" PRIu64 " ns\n",
                   name.c_str(), getName().c_str(), kernel->cycles(), kernel->reads, kernel->writes, startNs,
                   uint64_t(getCurrentSimTimeNano()));
    if (statusAddr)
      kernel->write(statusAddr, statusRecord(2, kernel->cycles()));
  }
  return false;
}

} // namespace SST::SodaSystem
