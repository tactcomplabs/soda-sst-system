//
// CalyxKernelEngine.h
//
// Everything about running one Calyx kernel (a verilator-sst Direct model of Calyx's `main`) that does not depend on
// who is in charge of it: reset, go held until done, and the kernel's external memories turned into StandardMem
// requests. It is BambuKernelEngine for Calyx's interface. Three owners drive it: CalyxKernelHost (no core),
// CalyxKernelRoCC (a Vanadis core's accelerator) and CalyxKernelRevCoProc (a Rev core's coprocessor).
//
// The kernel is compiled so that each @external memory becomes ports on main
// (calyx -p external-to-ref -x external-to-ref:activate=true -p all -b verilog --synthesis;
// scripts/build_calyx_kernel.sh). For a memory m the ports are, as Calyx's seq_mem_d1 has them:
//
//   kernel → engine   m_addr0, m_content_en, m_write_en, m_write_data
//   engine → kernel   m_read_data, m_done
//
// A request is content_en high (a write if write_en is high too). The kernel keeps content_en high
// until it sees done, so the engine takes a request only when the memory is idle, answers it with done
// for one cycle (read_data with it for a read), and ignores content_en in that cycle. read_data is
// held until the next answer, as seq_mem's register holds it.
//
// The kernel's arguments are its memories: argument n is the address of the n-th memory in the order the owner names
// them, and element i of a memory with address b lives at b + i * (width of m_write_data in bytes). A Calyx kernel
// has no memory of its own in the system, so there is nothing to relocate or reserve.
//
// Clocking is BambuKernelEngine's: a clock at twice clockFreq, step() on its odd edges, halfway between two of the
// model's own edges; useVPI=1 on the model.
//
// Only one-dimensional memories are handled (m_addr0 and no m_addr1), with elements of up to 512 bits. An element is
// one request, or one per cache line it touches.
//

#ifndef _CALYXKERNELENGINE_H_
#define _CALYXKERNELENGINE_H_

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

class CalyxKernelEngine final : public KernelEngine {
public:
  using StdMem = SST::Interfaces::StandardMem;
  using StatReg = std::function<SST::Statistics::Statistic<uint64_t> *(const char *)>;

  /// Parameters (all optional): resetCycles, maxCycles, and validStart and validEnd (the memory the system serves,
  /// inclusive: a request outside it is a fatal error that names the memory and its address).
  /// order: the kernel's memories, all of them, in the order of the arguments.
  CalyxKernelEngine(SST::Output &out, const SST::Params &params, SST::VerilatorSST::VerilatorSSTBase *model,
                    StdMem *memory, const std::vector<std::string> &order, const StatReg &stat);

  /// For the owner's SST_ELI_DOCUMENT_STATISTICS
#define CALYX_KERNEL_ELI_STATISTICS \
    {"kernel_cycles", "Cycles from go to done (one value per run)", "cycles",   1}, \
    {"kernel_reads",  "Memory reads a run issued",                  "requests", 1}, \
    {"kernel_writes", "Memory writes a run issued",                 "requests", 1}

  void setLineSize(uint64_t n) { lineSize = n ? n : 64; }
  unsigned numArgs() const override { return mems.size(); }
  void start(const std::vector<uint64_t> &args) override;
  void step() override;
  bool running() const override { return state == State::Reset || state == State::Run; }
  bool finished() const override { return state == State::Finished; }
  uint64_t cycles() const override { return doneCycle - startCycle; }

  /// A memory response; fatal if it answers no request of the engine.
  void handleMem(StdMem::Request *req);
  /// Read memory through the same interface, so that what sits dirty in a cache counts.
  void read(uint64_t addr, unsigned size, std::function<void(const std::vector<uint8_t> &)> done);
  void write(uint64_t addr, const std::vector<uint8_t> &data) override;

private:
  enum class State { Idle, Reset, Run, Finished };

  /// One external memory of the kernel and the request it has in flight, if any.
  struct Mem {
    std::string name;
    unsigned arg = 0;         ///< which argument is its address
    uint64_t base = 0;
    unsigned elemBytes = 0, addrBits = 0;
    bool busy = false;        ///< a request is in the memory system
    bool answered = false;    ///< its answer is in; done goes high in the next step
    bool doneHigh = false;    ///< done is high in this step: content_en is still the old request
    unsigned partsLeft = 0;
    std::vector<uint8_t> data; ///< read data of the request in flight, then held on read_data
  };
  /// A read or write of the owner's.
  struct OwnRequest {
    std::vector<uint8_t> data;
    unsigned partsLeft = 0;
    std::function<void(const std::vector<uint8_t> &)> done; ///< of a read
  };
  struct Part {
    unsigned mem = 0, offset = 0;
    std::shared_ptr<OwnRequest> own; ///< set: the owner's request, not the kernel's
  };

  void serve();
  void issue(unsigned m, uint64_t addr, bool write, const std::vector<uint8_t> &data);
  void writeVal(const std::string &port, uint64_t v);
  bool readBit(const std::string &port) { return readVal(port) & 1; }
  uint64_t readVal(const std::string &port);

  SST::Output &out;
  SST::VerilatorSST::VerilatorSSTBase *model;
  StdMem *memory;
  uint64_t lineSize = 64;
  unsigned resetCycles = BAMBU_KERNEL_DEFAULT_RESET_CYCLES;
  uint64_t maxCycles = BAMBU_KERNEL_DEFAULT_MAX_CYCLES;
  uint64_t validStart = 0, validEnd = ~uint64_t(0);

  std::vector<Mem> mems; ///< in the order of the model's ports, which is the order they are served in
  std::unordered_map<StdMem::Request::id_t, Part> inflight;

  State state = State::Idle;
  uint64_t c = 0, startCycle = 0, doneCycle = 0;
  bool doneSeen = false;
  SST::Statistics::Statistic<uint64_t> *statCycles, *statReads, *statWrites;
};

} // namespace SST::SodaSystem

#endif
