//
// BambuKernelDevice.h
//
// What an owner of a bambu kernel (BambuKernelHost, BambuKernelRoCC, BambuKernelRevCoProc) has in
// common: the parameters of the engine, the clock at twice the model's, the engine with its
// statistics, the kernel's constants loaded in the init phase, and the forwarding of the SST
// lifecycle calls to the model and the memory interface.
//
// It is a helper object the owner holds, not a base class: the owners have different SST base
// classes, and the functions that load slots, register clocks and statistics are protected members
// of those. So the owner loads the `model` and memory slots itself and passes them in, with a
// function that registers a statistic. One owner could hold several devices.
//

#ifndef _BAMBUKERNELDEVICE_H_
#define _BAMBUKERNELDEVICE_H_

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <sst/core/output.h>
#include <sst/core/params.h>

#include "BambuImage.h"
#include "BambuKernelEngine.h"

namespace SST::SodaSystem {

class BambuKernelDevice {
public:
  using StdMem = SST::Interfaces::StandardMem;
  using StatReg = std::function<SST::Statistics::Statistic<uint64_t> *(const char *)>;

  /// Parameters (all optional): queueSize, resetCycles, readSize, baseAddr, maxCycles,
  /// idealLatency, validStart and validEnd (the memory the system serves, inclusive: a request outside
  /// it is a fatal error that names the address and the arguments), relocateFrom (default baseAddr), relocateSize and relocateTo (the kernel's
  /// addresses in that window go to relocateTo and up, see BambuKernelEngine::Config), and globalsFile, the kernel's constants (bambu's testbench image format),
  /// written into the memory behind the interface in init phase 0.
  /// defaultBaseAddr: the base address below which requests are ignored when not given.
  /// forwardMemory false: the owner passes init, setup, complete and finish to the memory
  /// interface itself (RevMemCoProc does); the device then only does the model's.
  BambuKernelDevice(SST::Output &out, const SST::Params &params, uint64_t defaultBaseAddr,
                    SST::VerilatorSST::VerilatorSSTBase *model, StdMem *memory, const StatReg &stat,
                    bool forwardMemory = true);

  /// The clock the owner registers: twice clockFreq (default 1GHz), acting on the odd edges, halfway
  /// between two edges of the model (see BambuKernelEngine).
  static std::string doubledClock(const SST::Params &params);

  void init(unsigned int phase);
  void setup();
  void finish();
  void complete(unsigned int phase) {
    if (forwardMemory)
      memory->complete(phase);
  }

  /// A response from the memory interface; fatal if it answers no request of the engine.
  void handleMem(StdMem::Request *req);

  BambuKernelEngine *engine() { return eng.get(); }

private:
  SST::Output &out;
  SST::VerilatorSST::VerilatorSSTBase *model;
  StdMem *memory;
  bool forwardMemory;
  std::unique_ptr<BambuKernelEngine> eng;
  std::vector<BambuImage::Region> globals;

public:
  /// relocateTo was given (the host then sizes the window from its image if relocateSize was not)
  bool relocateTo = false;
};

} // namespace SST::SodaSystem

#endif
