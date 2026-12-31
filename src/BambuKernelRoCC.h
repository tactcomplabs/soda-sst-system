//
// BambuKernelRoCC.h
//
// A bambu kernel as a RoCC accelerator of a Vanadis core. The instructions, the status record and the clock are
// KernelRoCC's; the kernel side is BambuKernelEngine, through a BambuKernelDevice.
//

#ifndef _BAMBUKERNELROCC_H_
#define _BAMBUKERNELROCC_H_

#include <memory>

#include "BambuKernelDevice.h"
#include "BambuKernelEngine.h"
#include "KernelRoCC.h"

namespace SST::SodaSystem {

class BambuKernelRoCC final : public KernelRoCC {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    BambuKernelRoCC,
    "sodakernel",
    "BambuKernelRoCC",
    SST_ELI_ELEMENT_VERSION(1, 0, 0),
    "A bambu kernel as a RoCC accelerator of a Vanadis core",
    SST::Vanadis::VanadisRoCCInterface
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"clockFreq",       "Kernel clock; must equal the model's clockFreq",                BAMBU_KERNEL_DEFAULT_CLOCK},
    {"max_instructions", "Most RoCC instructions queued",                                "8"},
    {"queueSize",       "Requests a channel may have waiting; back pressure once queueSize - 1 are (models bambu's testbench QUEUE_SIZE)",    BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_QUEUE_SIZE)},
    {"resetCycles",     "Cycles reset is held",                                          BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_RESET_CYCLES)},
    {"readSize",        "Read size: 0 the channel width, 1 the size the kernel gives",   "0"},
    {"baseAddr",        "Requests below this address are ignored (the testbench ignores those below 0x40000000)", "0"},
    {"maxCycles",       "Give up after this many kernel cycles",                         BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_MAX_CYCLES)},
    {"relocateFrom", "Start of the window of the kernel's own addresses that is moved (relocation), default baseAddr", "baseAddr"},
    {"relocateSize", "Size of that window; 0 is no relocation. Required with relocateTo (bambu_check.relocation_params sets both from kernel_memory.json)", "0"},
    {"relocateTo",   "Where the window lands in the system; its offset from relocateFrom must be a multiple of the cache line size", "relocateFrom"},
    {"validStart",   "If set (with or without validEnd): the first address the memory serves; a request outside [validStart, validEnd] stops the simulation with the address and the kernel's arguments", "unset"},
    {"validEnd",     "The last address the memory serves (inclusive)", "unset"},
  )

  SST_ELI_DOCUMENT_STATISTICS(
    BAMBU_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",            "The verilated kernel (Direct build, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory_interface", "Memory interface",                              "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  BambuKernelRoCC(SST::ComponentId_t id, SST::Params &params);
  ~BambuKernelRoCC() override = default;

  void init(unsigned int phase) override { dev->init(phase); }

private:
  void setupKernel() override { dev->setup(); }
  void handleMem(StdMem::Request *req) override { dev->handleMem(req); }

  std::unique_ptr<BambuKernelDevice> dev;
};

} // namespace SST::SodaSystem

#endif
