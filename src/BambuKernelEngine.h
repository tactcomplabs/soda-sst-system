//
// BambuKernelEngine.h
//
// Everything about running one bambu kernel (a verilator-sst Direct model) that does not depend
// on who is in charge of it: the reset and start sequence, and the kernel's native memory ports
// turned into StandardMem requests. Three owners drive it, each through a BambuKernelDevice:
// BambuKernelHost (no core), BambuKernelRoCC (a Vanadis core's accelerator) and BambuKernelRevCoProc
// (a Rev core's coprocessor); docs/Maintaining.md has the contract they follow.
//
// The memory protocol is the one bambu's testbench memory (TestbenchMEMMinimal) speaks, per
// channel:
//
//   request   Mout_oe_ram (read) or Mout_we_ram (write) with Mout_addr_ram, Mout_data_ram_size
//             (bits) and Mout_Wdata_ram; taken when Mout_back_pressure is 0
//   response  M_DataRdy for one cycle, with M_Rdata_ram for a read; in request order per channel
//
// Clocking: the model clocks itself at its clockFreq. step() must be called halfway between two
// of its edges (the owner runs a clock at twice clockFreq and calls it on the odd edges): the
// kernel's outputs have settled from the last edge, and what is written is what it samples at the
// next one. The model must have useVPI=1, so that a write re-evaluates it before the next read.
//

#ifndef _BAMBUKERNELENGINE_H_
#define _BAMBUKERNELENGINE_H_

#include <deque>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include <sst/core/statapi/statbase.h>

#include "verilatorSSTAPI.h"

// The defaults of the kernel parameters, in one place for the C++: the Config below, BambuKernelDevice and the
// components' parameter docs (SST_ELI_DOCUMENT_PARAMS) use these. configs/bambu_model.py holds the same values
// for the Python side (KERNEL_CLOCK, MAX_CYCLES, QUEUE_SIZE); keep the two equal.
#define BAMBU_KERNEL_DEFAULT_CLOCK "1GHz"
#define BAMBU_KERNEL_DEFAULT_QUEUE_SIZE 4
#define BAMBU_KERNEL_DEFAULT_RESET_CYCLES 4
#define BAMBU_KERNEL_DEFAULT_MAX_CYCLES 200000000
#define BAMBU_KERNEL_STR_(x) #x
#define BAMBU_KERNEL_STR(x) BAMBU_KERNEL_STR_(x)

namespace SST::SodaSystem {

class BambuKernelEngine {
public:
  using StdMem = SST::Interfaces::StandardMem;

  struct Config {
    unsigned queueSize = BAMBU_KERNEL_DEFAULT_QUEUE_SIZE;   ///< requests a channel may have in flight (bambu's QUEUE_SIZE)
    unsigned resetCycles = BAMBU_KERNEL_DEFAULT_RESET_CYCLES; ///< cycles reset is held
    bool readSizeFromPort = false; ///< read the size the kernel gives instead of the channel width
    uint64_t baseAddr = 0x40000000; ///< requests below this are ignored, as in the testbench
    uint64_t maxCycles = BAMBU_KERNEL_DEFAULT_MAX_CYCLES;    ///< give up on a kernel that runs longer
    /// >= 0: serve memory from the engine's own byte map (see preload) instead of the memory
    /// interface, answering a request this many cycles after the earliest cycle it can be answered
    /// in. 0 is the timing of bambu's own testbench: the cycle counts match it (gemm: 123,482 against
    /// 123,484). An ideal memory baseline, for a kernel whose data is given by preload.
    int idealLatency = -1;
    /// Relocation: an address of the kernel in [relocFrom, relocFrom + relocSize) goes to the system
    /// at relocTo + (address - relocFrom); other addresses are unchanged. relocSize 0: off. Only
    /// addresses move, never data, and the offset must be a multiple of the cache line size. The
    /// base-address filter above acts on the kernel's own address, before this.
    uint64_t relocFrom = 0, relocSize = 0, relocTo = 0;
    /// If set, a request outside [validStart, validEnd] (inclusive, in the system's addresses, after
    /// relocation) stops the simulation with the address and the kernel's arguments, instead of an
    /// obscure failure in the memory system later. The range the memory actually serves.
    bool validRange = false;
    uint64_t validStart = 0, validEnd = ~uint64_t(0);
  };

  /// Per-run statistics; the owner registers them (any may be null) and the engine adds one value
  /// each when a run ends, so count, sum, min and max over the runs are all available.
  struct Stats {
    SST::Statistics::Statistic<uint64_t> *cycles = nullptr, *reads = nullptr, *writes = nullptr,
                                         *stalls = nullptr, *stallCycles = nullptr, *ignored = nullptr;
  };

  BambuKernelEngine(SST::Output &out, VerilatorSST::VerilatorSSTBase *model, StdMem *memory,
                    const Config &cfg);

  void setStats(const Stats &s) { stats = s; }
  /// Register the statistics below through reg(name) (the owner's registerStatistic<uint64_t>).
  template <class Reg> static Stats makeStats(Reg reg) {
    return {reg("kernel_cycles"), reg("kernel_reads"), reg("kernel_writes"), reg("kernel_stalls"),
            reg("kernel_stall_cycles"), reg("kernel_ignored")};
  }
  /// For the owner's SST_ELI_DOCUMENT_STATISTICS
#define BAMBU_KERNEL_ELI_STATISTICS \
    {"kernel_cycles",  "Cycles of a kernel run (one value per run)",                            "cycles",   1}, \
    {"kernel_reads",   "Memory reads a run issued",                                             "requests", 1}, \
    {"kernel_writes",  "Memory writes a run issued",                                            "requests", 1}, \
    {"kernel_stalls",  "Requests a run held up by back pressure (each counted once)",           "requests", 1}, \
    {"kernel_stall_cycles", "Cycles requests waited on back pressure, summed over the channels", "cycles",   1}, \
    {"kernel_ignored", "Requests of a run below the base address, which were ignored",          "requests", 1}
  void setLineSize(uint64_t n);
  /// The address of the kernel's `a` in the system (see Config::relocFrom).
  uint64_t translate(uint64_t a) const {
    return cfg.relocSize && a - cfg.relocFrom < cfg.relocSize ? a - cfg.relocFrom + cfg.relocTo : a;
  }
  /// Set the relocation after construction (before setup); the host sizes its window from its image.
  void setRelocation(uint64_t from, uint64_t size, uint64_t to) {
    cfg.relocFrom = from; cfg.relocSize = size; cfg.relocTo = to;
  }
  unsigned numArgs() const { return nParams; }

  /// Begin a run: reset, then a start pulse, with the argument ports P0.. set to args.
  void start(const std::vector<uint64_t> &args);
  /// One kernel cycle of work; call it halfway between two edges of the model's clock.
  void step();
  /// Offer a memory response; it is consumed (and true returned) when it answers a request of the
  /// engine's, which it always does when the engine owns the memory interface.
  bool handleMem(StdMem::Request *req);

  /// Put bytes, at the kernel's address, into the memory in the init phase: the engine's own memory
  /// when it is ideal, otherwise untimed data into the memory behind the interface.
  void preload(uint64_t addr, const std::vector<uint8_t> &bytes);
  bool ideal() const { return cfg.idealLatency >= 0; }

  /// Read memory through the same interface, on top of the kernel's traffic.
  void read(uint64_t addr, unsigned size, std::function<void(const std::vector<uint8_t> &)> done);

  /// Write memory through the same interface; nobody waits for the answer.
  void write(uint64_t addr, const std::vector<uint8_t> &data);

  bool running() const { return state == State::Reset || state == State::Run; }
  /// done_port seen and every request answered
  bool finished() const { return state == State::Finished; }
  uint64_t cycles() const { return doneCycle - startCycle; }
  /// requests of the current (or last) run
  uint64_t reads = 0, writes = 0, ignored = 0, stalls = 0;
  /// cycles a request waited on back pressure, summed over the channels (stalls counts the requests)
  uint64_t stallCycles = 0;

private:
  enum class State { Idle, Reset, Run, Finished };

  struct Entry {
    bool write = false;
    bool ready = false;
    uint64_t readyAt = 0; ///< ideal memory: the first step it can be answered in
    unsigned partsLeft = 0;
    std::vector<uint8_t> data; ///< read data, little-endian
    std::function<void(const std::vector<uint8_t> &)> onData; ///< for read()
  };
  struct Part {
    std::shared_ptr<Entry> entry;
    unsigned offset = 0;
  };

  void checkRange(uint64_t kernelAddr, uint64_t addr, unsigned size, bool write) const;
  void issue(uint64_t addr, unsigned size, bool write, const std::vector<uint8_t> &data,
             const std::shared_ptr<Entry> &entry);
  void writeVal(const std::string &p, uint64_t v);
  static uint64_t field(const std::vector<uint8_t> &v, unsigned bit, unsigned n);
  void takeRequests();
  void answerRequests();

  SST::Output &out;
  VerilatorSST::VerilatorSSTBase *model;
  StdMem *memory;
  Config cfg;
  Stats stats;

  unsigned nch = 0, addrBits = 0, wdataBits = 0, sizeBits = 0, rdataBits = 0, nParams = 0;
  uint64_t lineSize = 64;

  State state = State::Idle;
  std::vector<uint64_t> args;
  uint64_t c = 0; ///< cycles since start()
  uint64_t startCycle = 0, doneCycle = 0;
  bool done = false;

  std::vector<std::deque<std::shared_ptr<Entry>>> chq;
  std::unordered_map<StdMem::Request::id_t, Part> inflight;
  std::vector<bool> lastStall;
  uint64_t lastBp = 0; ///< back pressure written this cycle
  std::vector<std::shared_ptr<Entry>> rawReads; ///< keeps read() entries alive
  std::unordered_map<uint64_t, uint8_t> idealMem; ///< ideal memory
};

} // namespace SST::SodaSystem

#endif
