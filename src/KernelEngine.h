//
// KernelEngine.h
//
// What an owner needs to run a kernel once its data is in memory, whichever tool made it: the arguments (addresses),
// a start, a step per kernel cycle and the end. BambuKernelEngine is one for bambu's ports, CalyxKernelEngine and
// CirctKernelEngine (over ArrayKernelEngine) for Calyx's and CIRCT's; KernelRevCoProc and KernelRoCC drive any of them.
//

#ifndef _KERNELENGINE_H_
#define _KERNELENGINE_H_

#include <cstdint>
#include <vector>

namespace SST::SodaSystem {

class KernelEngine {
public:
  virtual ~KernelEngine() = default;

  virtual unsigned numArgs() const = 0;
  /// Begin a run with these arguments.
  virtual void start(const std::vector<uint64_t> &args) = 0;
  /// One kernel cycle of work; call it halfway between two edges of the model's clock.
  virtual void step() = 0;
  virtual bool running() const = 0;
  /// the kernel is done and every request answered
  virtual bool finished() const = 0;
  /// the cycles of the last run
  virtual uint64_t cycles() const = 0;
  /// Write memory through the kernel's interface, for the owner (a status record); nobody waits for the answer.
  virtual void write(uint64_t addr, const std::vector<uint8_t> &data) = 0;
  /// requests of the current (or last) run
  uint64_t reads = 0, writes = 0;
};

} // namespace SST::SodaSystem

#endif
