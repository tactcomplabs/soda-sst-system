//
// BambuKernelRevCoProc.h
//
// A bambu kernel as a coprocessor of a Rev core. The core starts and polls it with custom-0
// instructions and gets the answers in rd; the kernel reads and writes memory through a StandardMem
// interface of its own, joined in the config to the same cache as the Rev core's, so it uses the
// program's pointers and sees what the core has written. The kernel side is BambuKernelEngine.
//
// The commands and the START sequence are KernelRevCoProc's.
//

#ifndef _BAMBUKERNELREVCOPROC_H_
#define _BAMBUKERNELREVCOPROC_H_

#include <memory>

#include "KernelRevCoProc.h"   // first: it has Rev's SST.h

#include "BambuKernelDevice.h"
#include "BambuKernelEngine.h"

namespace SST::SodaSystem {

class BambuKernelRevCoProc final : public KernelRevCoProc {
public:
  // clang-format off
  SST_ELI_REGISTER_SUBCOMPONENT(
    BambuKernelRevCoProc,
    "sodarev",
    "BambuKernelRevCoProc",
    SST_ELI_ELEMENT_VERSION(1, 0, 0),
    "A bambu kernel as a coprocessor of a Rev core",
    SST::RevCPU::RevCoProc
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"verbose",     "Verbosity",                                                      "0"},
    {"clockFreq",   "Kernel clock; must equal the model's clockFreq",                  BAMBU_KERNEL_DEFAULT_CLOCK},
    {"queueSize",   "Requests a channel may have waiting; back pressure once queueSize - 1 are (models bambu's testbench QUEUE_SIZE)",      BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_QUEUE_SIZE)},
    {"resetCycles", "Cycles reset is held",                                            BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_RESET_CYCLES)},
    {"readSize",    "Read size: 0 the channel width, 1 the size the kernel gives",     "0"},
    {"baseAddr",    "Requests below this address are ignored",                         "0"},
    {"maxCycles",   "Give up after this many kernel cycles",                           BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_MAX_CYCLES)},
    {"relocateFrom", "Start of the window of the kernel's own addresses that is moved (relocation), default baseAddr", "baseAddr"},
    {"relocateSize", "Size of that window; 0 is no relocation. Required with relocateTo (bambu_check.relocation_params sets both from kernel_memory.json)", "0"},
    {"relocateTo",   "Where the window lands in the system; its offset from relocateFrom must be a multiple of the cache line size", "relocateFrom"},
    {"validStart",   "If set (with or without validEnd): the first address the memory serves; a request outside [validStart, validEnd] stops the simulation with the address and the kernel's arguments", "unset"},
    {"validEnd",     "The last address the memory serves (inclusive)", "unset"},
    {"globalsFile", "Memory regions the kernel needs at its own fixed addresses (its constants), in bambu's testbench image format; loaded into memory before the run", ""},
  )

  SST_ELI_DOCUMENT_STATISTICS(
    BAMBU_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",  "The verilated kernel (Direct build, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface",                              "SST::Interfaces::StandardMem"},
  )
  // clang-format on

  BambuKernelRevCoProc(SST::ComponentId_t id, SST::Params &params, SST::RevCPU::RevCore *parent);
  ~BambuKernelRevCoProc() override = default;

  void init(unsigned int phase) override;
  void setup() override;
  void complete(unsigned int phase) override;
  void finish() override;

private:
  void HandleMemory(StdMem::Request *req) override;

  std::unique_ptr<BambuKernelDevice> dev;
};

} // namespace SST::SodaSystem

#endif
