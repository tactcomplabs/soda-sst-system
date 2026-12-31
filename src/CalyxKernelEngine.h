//
// CalyxKernelEngine.h
//
// One Calyx kernel (a verilator-sst Direct model of Calyx's `main`): its go and done, and its external memories turned
// into memory requests. The rest of a run is ArrayKernelEngine's. Three owners drive it: CalyxKernelHost (no core),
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
// The kernel's arguments are its memories, in the order the owner names them. Only one-dimensional memories are
// handled (m_addr0 and no m_addr1), with elements of up to 512 bits. An element is one request, or one per cache line
// it touches.
//

#ifndef _CALYXKERNELENGINE_H_
#define _CALYXKERNELENGINE_H_

#include "ArrayKernelEngine.h"

namespace SST::SodaSystem {

class CalyxKernelEngine final : public ArrayKernelEngine {
public:
  /// order: the kernel's memories, all of them, in the order of the arguments.
  CalyxKernelEngine(SST::Output &out, const SST::Params &params, SST::VerilatorSST::VerilatorSSTBase *model,
                    StdMem *memory, const std::vector<std::string> &order, const StatReg &stat);

  unsigned numArgs() const override { return mems.size(); }

private:
  /// One external memory of the kernel and the request it has in flight, if any.
  struct Mem {
    std::string name;
    unsigned arg = 0;         ///< which argument is its address
    uint64_t base = 0;
    unsigned elemBytes = 0;
    bool busy = false;        ///< a request is in the memory system
    bool answered = false;    ///< its answer is in; done goes high in the next step
    bool doneHigh = false;    ///< done is high in this step: content_en is still the old request
    Bytes data;               ///< what the last read gave, held on read_data
  };

  void setArgs(const std::vector<uint64_t> &args) override;
  void setReset(bool on) override;
  void go() override { writeVal("go", 1); }
  void serve() override;
  bool done() override;
  bool idle() const override;

  std::vector<Mem> mems; ///< in the order of the model's ports, which is the order they are served in
};

} // namespace SST::SodaSystem

#endif
