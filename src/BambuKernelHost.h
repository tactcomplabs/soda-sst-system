//
// BambuKernelHost.h
//
// Hosts a bambu-generated kernel (a verilator-sst Direct model) in an SST system. The kernel's
// native memory ports are turned into StandardMem requests, so its loads and stores go through
// whatever memHierarchy the config puts behind the "memory" slot.
//
// What this replaces is bambu's pure-Verilog testbench (TestbenchMEMMinimal): the Verilog memory
// there answers the kernel from a private image after a fixed delay; here the answer comes from
// the memory system. The protocol is the testbench's, per channel:
//
//   request   Mout_oe_ram (read) or Mout_we_ram (write) with Mout_addr_ram, Mout_data_ram_size
//             (bits) and Mout_Wdata_ram; taken when Mout_back_pressure is 0
//   response  M_DataRdy for one cycle, with M_Rdata_ram for a read; in request order per channel
//
// The host also plays the testbench's other roles for now (reset, argument pointers P0.., start,
// waiting for done_port, loading the memory image and checking the expected one). Those move to
// a core once there is one.
//

#ifndef _BAMBUKERNELHOST_H_
#define _BAMBUKERNELHOST_H_

#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "verilatorSSTAPI.h"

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
    {"clockFreq",    "Kernel clock; must equal the model's clockFreq",              "1GHz"},
    {"imageFile",    "bambu tb_init.mem: argument pointers and the memory image",   ""},
    {"expectedFile", "bambu tb_expected.mem: memory to check after the kernel is done", ""},
    {"queueSize",    "Requests a channel may have in flight (bambu's QUEUE_SIZE)",  "4"},
    {"resetCycles",  "Cycles reset is held",                                        "4"},
    {"readSize",     "Read size: 0 always 8 bytes (as the testbench), 1 the size the kernel gives", "0"},
    {"lockstep",     "Answer requests made in the same cycle in the same cycle, as the testbench's memory does", "1"},
    {"fixedLatency", "If not 0, serve memory from the host itself after this many cycles (the testbench's behaviour) instead of the memory system", "0"},
    {"baseAddr",     "Requests below this address are ignored, as in bambu's testbench", "0x40000000"},
    {"maxCycles",    "Give up after this many kernel cycles",                       "200000000"},
  )

  SST_ELI_DOCUMENT_PORTS()

  SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS(
    {"model",  "The verilated kernel (Direct build, useVPI=1)", "SST::VerilatorSST::VerilatorSSTBase"},
    {"memory", "Memory interface",                              "SST::Interfaces::StandardMem"},
  )

  SST_ELI_DOCUMENT_STATISTICS(
    {"reads",  "Read requests taken from the kernel",  "requests", 1},
    {"writes", "Write requests taken from the kernel", "requests", 1},
    {"stalls", "Channel-cycles the kernel was held by back pressure", "cycles", 1},
  )
  // clang-format on

private:
  using StdMem = SST::Interfaces::StandardMem;

  // One request from the kernel, waiting for its response.
  struct Entry {
    bool write = false;
    bool ready = false;
    uint64_t readyAt = 0;  ///< not answered before this cycle
    uint64_t issued = 0;  ///< cycle the kernel asked
    unsigned partsLeft = 0;
    std::vector<uint8_t> data;  ///< read data, little-endian
  };

  // One memory request and where its answer goes.
  struct Part {
    std::shared_ptr<Entry> entry;
    unsigned offset = 0;
    int check = -1;  ///< index into expected, for a check read
    uint64_t addr = 0;  ///< address of the whole kernel request
  };

  struct Region {
    uint64_t addr = 0;
    std::vector<uint8_t> bytes;
  };

  bool tick(SST::Cycle_t cycle);
  void step();
  void handleMem(StdMem::Request *req);

  void issue(uint64_t addr, unsigned size, bool write, const std::vector<uint8_t> &data,
             const std::shared_ptr<Entry> &entry, int check);
  void startChecks();
  void finishRun();

  std::vector<uint8_t> readPort(const std::string &p) { return model->readPort(p); }
  void writeVal(const std::string &p, uint64_t v);

  static uint64_t field(const std::vector<uint8_t> &v, unsigned bit, unsigned n);
  static bool loadFile(const std::string &path, std::vector<Region> &regions,
                       std::vector<uint64_t> &params, std::string &err);

  SST::Output out;
  VerilatorSST::VerilatorSSTBase *model = nullptr;
  StdMem *memory = nullptr;
  SST::TimeConverter tc;

  Statistic<uint64_t> *statReads, *statWrites, *statStalls;

  // port geometry
  unsigned nch = 0, addrBits = 0, wdataBits = 0, sizeBits = 0, rdataBits = 0;
  unsigned nParams = 0;
  unsigned queueSize;
  unsigned resetCycles;
  bool readSizeFromPort;
  uint64_t maxCycles;
  uint64_t lineSize = 64;
  bool lockstep;
  unsigned fixedLatency = 0;  ///< 0: memHierarchy; else the host's own memory, answering after this many cycles
  std::unordered_map<uint64_t, uint8_t> local;
  uint64_t baseAddr = 0x40000000;
  uint64_t ignored = 0;

  std::vector<Region> image, expected;
  std::vector<uint64_t> paramVals;

  std::vector<std::deque<std::shared_ptr<Entry>>> chq;
  std::unordered_map<StdMem::Request::id_t, Part> inflight;
  std::vector<bool> lastStall;

  uint64_t halfTicks = 0;
  uint64_t cycle = 0;
  uint64_t startCycle = 0, doneCycle = 0;
  bool started = false, done = false, checking = false;
  unsigned checksLeft = 0;
  uint64_t mismatches = 0, checkedBytes = 0;
  uint64_t reads = 0, writes = 0;
  std::unordered_map<unsigned, uint64_t> readSizes;
  std::unordered_map<std::string, uint64_t> latencies;
  std::vector<std::vector<uint8_t>> checkData;
};

} // namespace SST::SodaSystem

#endif
