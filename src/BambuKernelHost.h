//
// BambuKernelHost.h
//
// A stand-alone component that runs a bambu kernel against a memHierarchy and plays the roles of
// bambu's pure-Verilog testbench around it: reset, argument pointers, start, waiting for done,
// loading the memory image (tb_init.mem) and checking the expected one (tb_expected.mem). The
// kernel side is BambuKernelEngine. BambuKernelRoCC and BambuKernelRevCoProc are the same kernel driven by
// a Vanadis or a Rev core instead.
//

#ifndef _BAMBUKERNELHOST_H_
#define _BAMBUKERNELHOST_H_

#include <memory>
#include <string>
#include <vector>

#include "BambuImage.h"
#include "BambuKernelDevice.h"
#include "BambuKernelEngine.h"

namespace SST::SodaSystem {

class BambuKernelHost : public SST::Component {
public:
  BambuKernelHost(SST::ComponentId_t id, const SST::Params &params);
  ~BambuKernelHost() override = default;

  void init(unsigned int phase) override;
  void setup() override;
  void finish() override;

  // clang-format off
  SST_ELI_REGISTER_COMPONENT(
    BambuKernelHost,
    "sodakernel",
    "BambuKernelHost",
    SST_ELI_ELEMENT_VERSION(1, 0, 0),
    "Runs a bambu kernel over its native memory ports against a memHierarchy",
    COMPONENT_CATEGORY_PROCESSOR
  )

  SST_ELI_DOCUMENT_PARAMS(
    {"verbose",      "Sets the verbosity",                                          "0"},
    {"clockFreq",    "Kernel clock; must equal the model's clockFreq",              BAMBU_KERNEL_DEFAULT_CLOCK},
    {"imageFile",    "bambu tb_init.mem: argument pointers and the memory image",   ""},
    {"expectedFile", "bambu tb_expected.mem: memory to check after the kernel is done", ""},
    {"queueSize",    "Requests a channel may have waiting; back pressure once queueSize - 1 are (models bambu's testbench QUEUE_SIZE)",  BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_QUEUE_SIZE)},
    {"resetCycles",  "Cycles reset is held",                                        BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_RESET_CYCLES)},
    {"readSize",     "Read size: 0 always the channel width (as the testbench), 1 the size the kernel gives", "0"},
    {"baseAddr",     "Requests below this address are ignored, as in bambu's testbench", "0x40000000"},
    {"maxCycles",    "Give up after this many kernel cycles",                       BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_MAX_CYCLES)},
    {"relocateFrom", "Start of the window of the kernel's own addresses that is moved (relocation), default baseAddr", "baseAddr"},
    {"relocateSize", "Size of that window; 0 is no relocation. Required with relocateTo (bambu_check.relocation_params(..., host=True) gives all of bambu's image)", "0"},
    {"relocateTo",   "Where the window lands in the system; its offset from relocateFrom must be a multiple of the cache line size", "relocateFrom"},
    {"validStart",   "If set (with or without validEnd): the first address the memory serves; a request outside [validStart, validEnd] stops the simulation with the address and the kernel's arguments", "unset"},
    {"validEnd",     "The last address the memory serves (inclusive)", "unset"},
    {"runs",         "Run the kernel this many times back to back (the first run has cold caches); the memory is checked after the last", "1"},
    {"idealLatency", "If >= 0, serve memory from the host itself (no memory system), answering this many cycles after the earliest possible; 0 matches bambu's testbench timing", "-1"},
  )

  SST_ELI_DOCUMENT_PORTS()

  SST_ELI_DOCUMENT_STATISTICS(
    BAMBU_KERNEL_ELI_STATISTICS
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",  "The verilated kernel (Direct build, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface",                              "SST::Interfaces::StandardMem"},
  )
  // clang-format on

private:
  using StdMem = SST::Interfaces::StandardMem;

  using Region = BambuImage::Region;

  bool tick(SST::Cycle_t cycle);
  void handleMem(StdMem::Request *req);
  void startChecks();


  SST::Output out;
  StdMem *memory = nullptr;
  SST::TimeConverter tc;
  std::unique_ptr<BambuKernelDevice> dev;
  BambuKernelEngine *engine = nullptr; ///< dev's

  std::vector<Region> image, expected;
  std::vector<uint64_t> paramVals;

  unsigned runs = 1;
  std::vector<uint64_t> runCycles;
  bool started = false, checking = false;
  unsigned checksLeft = 0;
  uint64_t mismatches = 0, checkedBytes = 0;
};

} // namespace SST::SodaSystem

#endif
