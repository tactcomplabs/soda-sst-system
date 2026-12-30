//
// CalyxKernelHost.h
//
// A stand-alone component that runs a Calyx kernel (a verilator-sst Direct model of Calyx's `main`)
// against a memHierarchy, with no core: it loads the initial memory, starts the kernel and checks the memory it
// leaves. It is BambuKernelHost for Calyx's interface instead of bambu's; the kernel side is CalyxKernelEngine.
//

#ifndef _CALYXKERNELHOST_H_
#define _CALYXKERNELHOST_H_

#include <memory>
#include <string>
#include <vector>

#include "BambuImage.h"
#include "CalyxKernelEngine.h"

namespace SST::SodaSystem {

class CalyxKernelHost : public SST::Component {
public:
  CalyxKernelHost(SST::ComponentId_t id, const SST::Params &params);
  ~CalyxKernelHost() override = default;

  void init(unsigned int phase) override;
  void setup() override;
  void finish() override;

  // clang-format off
  SST_ELI_REGISTER_COMPONENT(
    CalyxKernelHost,
    "sodakernel",
    "CalyxKernelHost",
    SST_ELI_ELEMENT_VERSION(0, 1, 0),
    "Runs a Calyx kernel, its external memories as ports, against a memHierarchy",
    COMPONENT_CATEGORY_PROCESSOR
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"verbose",      "Sets the verbosity",                                              "0"},
    {"clockFreq",    "Kernel clock; must equal the model's clockFreq",                  BAMBU_KERNEL_DEFAULT_CLOCK},
    {"memories",     "Where each external memory lives: name:address pairs, comma separated (configs/calyx_kernel.py works them out)", ""},
    {"imageFile",    "Initial memory, in the format of bambu's tb_init.mem (m lines only)", ""},
    {"expectedFile", "Memory to check after the kernel is done, same format",           ""},
    {"resetCycles",  "Cycles reset is held",                                            BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_RESET_CYCLES)},
    {"maxCycles",    "Give up after this many kernel cycles",                           BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_MAX_CYCLES)},
    {"validStart",   "The first address the memory serves; a request outside [validStart, validEnd] stops the simulation", "0"},
    {"validEnd",     "The last address the memory serves (inclusive)",                  "unset"},
  )

  SST_ELI_DOCUMENT_PORTS()

  SST_ELI_DOCUMENT_STATISTICS(
    CALYX_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",  "The verilated kernel (Direct build, clockPort=clk, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface",                                             "SST::Interfaces::StandardMem"},
  )
  // clang-format on

private:
  using StdMem = SST::Interfaces::StandardMem;

  bool tick(SST::Cycle_t cycle);
  void handleMem(StdMem::Request *req) { engine->handleMem(req); }
  void startChecks();

  SST::Output out;
  VerilatorSST::VerilatorSSTBase *model = nullptr;
  StdMem *memory = nullptr;
  std::unique_ptr<CalyxKernelEngine> engine;
  std::vector<uint64_t> args; ///< the memories' addresses
  std::vector<BambuImage::Region> image, expected;

  bool checking = false;
  size_t checksLeft = 0;
  uint64_t mismatches = 0, checkedBytes = 0;
};

} // namespace SST::SodaSystem

#endif
