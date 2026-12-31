//
// CirctKernelEngine.h
//
// One kernel from CIRCT's hlstool (a verilator-sst Direct model of a function that went through its --dynamic-hw flow):
// its handshakes, and its array arguments turned into memory requests. The rest of a run is ArrayKernelEngine's. Three
// owners drive it: CirctKernelHost (no core), CirctKernelRoCC (a Vanadis core's accelerator) and CirctKernelRevCoProc (a
// Rev core's coprocessor).
//
// Everything that moves has a valid and a ready, and moves at a clock edge where both are high. For a function with
// arguments 0 to N-1 the ports are (scripts/build_circt_kernel.sh splits the store's pair of address and data):
//
//   in<N>_valid, _ready                                 the start
//   out0_valid, _ready                                  the end; a function that returns a value is not handled
//   in<n>, in<n>_valid, _ready                          argument n, an integer
//   in<n>_ld<k>_addr, _addr_valid, _addr_ready          a load from argument n, an array: the k-th in the function
//   in<n>_ld<k>_data, _data_valid, _data_ready          its answers, in the order of the requests
//   in<n>_st<k>_address, _data, _valid, _ready          a store to it
//   in<n>_st<k>_done_valid, _done_ready                 the store is done; the kernel waits for it where order matters
//
// A port may have queueSize requests waiting for their answers. The ports are independent of each other: what order the
// kernel needs between them it keeps itself, by waiting for answers.
//
// In a step the engine first sets all of its valids, readys and data, then reads the kernel's, which may depend on them
// in the same cycle. What it finds high on both sides moves at the next edge.
//

#ifndef _CIRCTKERNELENGINE_H_
#define _CIRCTKERNELENGINE_H_

#include <deque>

#include "ArrayKernelEngine.h"

namespace SST::SodaSystem {

class CirctKernelEngine final : public ArrayKernelEngine {
public:
  /// Parameter besides the base class's: queueSize.
  /// names: the function's arguments, for messages; there have to be as many as it has.
  CirctKernelEngine(SST::Output &out, const SST::Params &params, SST::VerilatorSST::VerilatorSSTBase *model,
                    StdMem *memory, const std::vector<std::string> &names, const StatReg &stat);

  unsigned numArgs() const override { return names.size(); }

private:
  struct Answer {
    bool ready = false;
    Bytes data;
  };
  /// A load or a store of the function. port is the common start of its names.
  struct Port {
    std::string port;
    bool store = false;
    unsigned arg = 0;
    unsigned elemBytes = 0;
    std::deque<std::shared_ptr<Answer>> waiting; ///< requests whose answer the kernel has not taken
    bool offered = false, room = false;          ///< this step's valid of the answer and ready for a request
    std::string valid, ready, answerValid, answerReady; ///< names of ports
  };
  /// The start, or an integer argument: something the kernel takes once a run.
  struct Token {
    std::string port;
    int arg = -1;
    bool taken = false;
  };

  void setArgs(const std::vector<uint64_t> &a) override;
  void setReset(bool on) override;
  void go() override { offerTokens(); }
  void serve() override;
  bool done() override { return readBit("out0_valid"); }
  bool idle() const override;

  void offerTokens();
  /// Set an input, if it does not have the value: every write evaluates the model.
  void drive(const std::string &port, uint64_t v);

  const std::vector<std::string> names;
  unsigned queueSize;
  std::vector<uint64_t> args;
  std::vector<Port> ports;
  std::vector<Token> tokens;
  std::unordered_map<std::string, uint64_t> driven;
};

} // namespace SST::SodaSystem

#endif
