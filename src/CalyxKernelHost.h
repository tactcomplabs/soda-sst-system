//
// CalyxKernelHost.h
//
// A stand-alone component that runs a Calyx kernel (a verilator-sst Direct model of Calyx's `main`)
// against a memHierarchy: reset, go held until done, the kernel's external memories served through
// StandardMem, the initial memory loaded and the expected one checked. It is BambuKernelHost for
// Calyx's interface instead of bambu's.
//
// The kernel is compiled so that each @external memory becomes ports on main
// (calyx -p external-to-ref -x external-to-ref:activate=true -p all -b verilog --synthesis;
// scripts/build_calyx_kernel.sh). For a memory m the ports are, as Calyx's seq_mem_d1 has them:
//
//   kernel → host   m_addr0, m_content_en, m_write_en, m_write_data
//   host → kernel   m_read_data, m_done
//
// A request is content_en high (a write if write_en is high too). The kernel keeps content_en high
// until it sees done, so the host takes a request only when the memory is idle, answers it with done
// for one cycle (read_data with it for a read), and ignores content_en in that cycle. read_data is
// held until the next answer, as seq_mem's register holds it. Element i of m lives at
// base(m) + i * (width of m_write_data in bytes); the bases come from the memories parameter.
//
// Clocking is the engine's (BambuKernelEngine.h): a clock at twice clockFreq, step() on its odd edges,
// halfway between two of the model's own edges; useVPI=1 on the model.
//
// Only one-dimensional memories are handled (m_addr0 and no m_addr1).
//

#ifndef _CALYXKERNELHOST_H_
#define _CALYXKERNELHOST_H_

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "BambuImage.h"
#include "BambuKernelEngine.h"   // the shared defaults and BAMBU_KERNEL_STR
#include "verilatorSSTAPI.h"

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
  )

  SST_ELI_DOCUMENT_PORTS()

  SST_ELI_DOCUMENT_STATISTICS(
    {"kernel_cycles", "Cycles from go to done",       "cycles",   1},
    {"kernel_reads",  "Memory reads the kernel made",  "requests", 1},
    {"kernel_writes", "Memory writes the kernel made", "requests", 1},
  )

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",  "The verilated kernel (Direct build, clockPort=clk, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface",                                             "SST::Interfaces::StandardMem"},
  )
  // clang-format on

private:
  using StdMem = SST::Interfaces::StandardMem;
  enum class State { Idle, Reset, Run, Finished };

  /// One external memory of the kernel and the request it has in flight, if any.
  struct Mem {
    std::string name;
    uint64_t base = 0;
    unsigned elemBytes = 0, addrBits = 0;
    bool busy = false;        ///< a request is in the memory system
    bool answered = false;    ///< its answer is in; done goes high in the next step
    bool doneHigh = false;    ///< done is high in this step: content_en is still the old request
    unsigned partsLeft = 0;
    std::vector<uint8_t> data; ///< read data of the request in flight, then held on read_data
  };
  struct Part {
    unsigned mem = 0, offset = 0;
    int region = -1;   ///< >= 0: a read-back of expected[region] for the check, not the kernel's
  };

  bool tick(SST::Cycle_t cycle);
  void step();
  void serve();
  void issue(unsigned m, uint64_t addr, bool write, const std::vector<uint8_t> &data);
  void handleMem(StdMem::Request *req);
  void startChecks();
  void checkAnswer(const Part &part, StdMem::ReadResp *rr);
  void writeVal(const std::string &port, uint64_t v);
  bool readBit(const std::string &port);
  uint64_t readVal(const std::string &port);

  SST::Output out;
  SST::TimeConverter tc;
  VerilatorSST::VerilatorSSTBase *model = nullptr;
  StdMem *memory = nullptr;
  uint64_t lineSize = 64;
  unsigned resetCycles = BAMBU_KERNEL_DEFAULT_RESET_CYCLES;
  uint64_t maxCycles = BAMBU_KERNEL_DEFAULT_MAX_CYCLES;

  std::vector<Mem> mems;
  std::unordered_map<StdMem::Request::id_t, Part> inflight;
  std::vector<BambuImage::Region> image, expected;

  State state = State::Idle;
  uint64_t c = 0, startCycle = 0, doneCycle = 0, reads = 0, writes = 0;
  bool doneSeen = false, checking = false;
  unsigned checksLeft = 0;
  uint64_t mismatches = 0, checkedBytes = 0;
  std::vector<std::vector<uint8_t>> checkData; ///< read-back of each expected region
  std::vector<unsigned> checkParts;            ///< read-back requests of each region still out
  SST::Statistics::Statistic<uint64_t> *statCycles = nullptr, *statReads = nullptr, *statWrites = nullptr;
};

} // namespace SST::SodaSystem

#endif
