//
// ArrayKernelEngine.h
//
// What the engines of kernels whose arguments are arrays in memory have in common: CalyxKernelEngine and
// CirctKernelEngine derive from it and add their tool's ports. It has the steps of a run (reset, go, serve until
// done), the requests to memory, the range check, the owner's own reads and writes, and the statistics.
//
// Argument n is the address of the n-th array, in the order the kernel declares them, and element i of an array at
// address b lives at b + i * (the element's bytes). Such a kernel has no memory of its own in the system, so there is
// nothing to relocate or reserve.
//
// Clocking is BambuKernelEngine's: a clock at twice clockFreq, step() on its odd edges, halfway between two of the
// model's own edges; useVPI=1 on the model.
//

#ifndef _ARRAYKERNELENGINE_H_
#define _ARRAYKERNELENGINE_H_

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <sst/core/output.h>
#include <sst/core/params.h>
#include <sst/core/statapi/statbase.h>

#include "BambuKernelEngine.h"   // the shared defaults and BAMBU_KERNEL_STR
#include "KernelEngine.h"
#include "verilatorSSTAPI.h"

namespace SST::SodaSystem {

class ArrayKernelEngine : public KernelEngine {
public:
  using StdMem = SST::Interfaces::StandardMem;
  using StatReg = std::function<SST::Statistics::Statistic<uint64_t> *(const char *)>;
  using Bytes = std::vector<uint8_t>;

  /// For the owners' SST_ELI_DOCUMENT_STATISTICS and SST_ELI_DOCUMENT_PARAMS
#define ARRAY_KERNEL_ELI_STATISTICS \
    {"kernel_cycles", "Cycles from go to done (one value per run)", "cycles",   1}, \
    {"kernel_reads",  "Memory reads a run issued",                  "requests", 1}, \
    {"kernel_writes", "Memory writes a run issued",                 "requests", 1}
#define ARRAY_KERNEL_ELI_PARAMS \
    {"clockFreq",   "Kernel clock; must equal the model's clockFreq",   BAMBU_KERNEL_DEFAULT_CLOCK}, \
    {"resetCycles", "Cycles reset is held",                             BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_RESET_CYCLES)}, \
    {"maxCycles",   "Give up after this many kernel cycles",            BAMBU_KERNEL_STR(BAMBU_KERNEL_DEFAULT_MAX_CYCLES)}, \
    {"validStart",  "The first address the memory serves; a request outside [validStart, validEnd] stops the simulation", "0"}, \
    {"validEnd",    "The last address the memory serves (inclusive)",   "unset"}

  void setLineSize(uint64_t n) { lineSize = n ? n : 64; }
  void start(const std::vector<uint64_t> &args) final;
  void step() final;
  bool running() const final { return state == State::Reset || state == State::Run; }
  bool finished() const final { return state == State::Finished; }
  uint64_t cycles() const final { return doneCycle - startCycle; }

  /// A memory response; fatal if it answers no request of the engine.
  void handleMem(StdMem::Request *req);
  /// Read memory through the same interface, so that what sits dirty in a cache counts.
  void read(uint64_t addr, unsigned size, std::function<void(const Bytes &)> done);
  void write(uint64_t addr, const Bytes &data) final;

protected:
  /// Parameters (all optional): resetCycles, maxCycles, and validStart and validEnd (the memory the system serves,
  /// inclusive: a request outside it is a fatal error that names the array and its address).
  ArrayKernelEngine(SST::Output &out, const SST::Params &params, SST::VerilatorSST::VerilatorSSTBase *model,
                    StdMem *memory, const StatReg &stat);

  // ---- a tool's part of a run
  virtual void setArgs(const std::vector<uint64_t> &args) = 0; ///< a run begins with these; forget the last one
  virtual void setReset(bool on) = 0;                          ///< on: every other input goes to its idle value too
  virtual void go() = 0;                                       ///< one step, the first after the reset
  virtual void serve() = 0;                                    ///< a step's work on the memory ports
  virtual bool done() = 0;                                     ///< called after serve() until it is true
  virtual bool idle() const = 0;                               ///< no request is waiting for the memory

  /// A request of the kernel's for an element, counted and range-checked. array and arg are for the message.
  /// answered gets the data of a read; with a write it gets nothing.
  void issue(const std::string &array, unsigned arg, uint64_t base, uint64_t index, unsigned bytes,
             const Bytes *writeData, std::function<void(const Bytes &)> answered);

  void writeVal(const std::string &port, uint64_t v);
  uint64_t readVal(const std::string &port);
  bool readBit(const std::string &port) { return readVal(port) & 1; }
  /// The port's width in bits; fatal if there is no such port.
  unsigned width(const std::string &port);

  SST::Output &out;
  SST::VerilatorSST::VerilatorSSTBase *model;

private:
  enum class State { Idle, Reset, Run, Finished };
  /// One read or write, in as many parts as the cache lines it touches.
  struct Request {
    Bytes data;
    unsigned partsLeft = 0;
    std::function<void(const Bytes &)> answered;
  };
  struct Part {
    std::shared_ptr<Request> request;
    unsigned offset = 0;
  };
  void send(uint64_t addr, unsigned size, const Bytes *writeData, std::function<void(const Bytes &)> answered);

  StdMem *memory;
  uint64_t lineSize = 64;
  unsigned resetCycles = BAMBU_KERNEL_DEFAULT_RESET_CYCLES;
  uint64_t maxCycles = BAMBU_KERNEL_DEFAULT_MAX_CYCLES;
  uint64_t validStart = 0, validEnd = ~uint64_t(0);
  std::unordered_map<StdMem::Request::id_t, Part> inflight;

  State state = State::Idle;
  uint64_t c = 0, startCycle = 0, doneCycle = 0;
  bool doneSeen = false;
  SST::Statistics::Statistic<uint64_t> *statCycles, *statReads, *statWrites;
};

} // namespace SST::SodaSystem

#endif
