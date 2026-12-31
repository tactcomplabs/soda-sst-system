//
// CirctKernelEngine.cpp
//

#include "CirctKernelEngine.h"

#include <algorithm>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

CirctKernelEngine::CirctKernelEngine(SST::Output &out, const SST::Params &params, VerilatorSSTBase *model,
                                     StdMem *memory, const std::vector<std::string> &names, const StatReg &stat)
    : ArrayKernelEngine(out, params, model, memory, stat), names(names) {
  queueSize = params.find<unsigned>("queueSize", BAMBU_KERNEL_DEFAULT_QUEUE_SIZE);
  if (!queueSize)
    out.fatal(CALL_INFO, -1, "queueSize must be at least 1\n");
  const std::string start = "in" + std::to_string(names.size());
  for (const std::string &p : {std::string("reset"), start + "_valid", start + "_ready"})
    if (!model->isNamedPort(p))
      out.fatal(CALL_INFO, -1, "the kernel has no port %s: is it from hlstool --dynamic-hw, with %zu arguments?\n",
                p.c_str(), names.size());
  if (model->isNamedPort(start) || model->isNamedPort(start + "_ld0_addr") || model->isNamedPort(start + "_st0_valid"))
    out.fatal(CALL_INFO, -1, "the kernel has more than the %zu arguments that are named\n", names.size());
  if (!model->isNamedPort("out0_valid") || model->isNamedPort("out0"))
    out.fatal(CALL_INFO, -1, "the kernel returns a value, which is not handled: give it an array for its result\n");

  for (unsigned n = 0; n < names.size(); n++) {
    const std::string in = "in" + std::to_string(n);
    if (model->isNamedPort(in)) {
      if (width(in) > 64)
        out.fatal(CALL_INFO, -1, "argument %s is wider than 64 bits\n", names[n].c_str());
      tokens.push_back({in, int(n)});
      continue;
    }
    for (const bool store : {false, true})
      for (unsigned k = 0;; k++) {
        const std::string p = in + (store ? "_st" : "_ld") + std::to_string(k);
        if (!model->isNamedPort(p + (store ? "_valid" : "_addr_valid")))
          break;
        Port m;
        m.port = p;
        m.store = store;
        m.arg = n;
        m.elemBytes = (width(p + "_data") + 7) / 8;
        if (m.elemBytes > 8 || width(p + (store ? "_address" : "_addr")) > 64)
          out.fatal(CALL_INFO, -1, "argument %s: elements wider than 64 bits are not handled\n", names[n].c_str());
        m.valid = p + (store ? "_valid" : "_addr_valid");
        m.ready = p + (store ? "_ready" : "_addr_ready");
        m.answerValid = p + (store ? "_done_valid" : "_data_valid");
        m.answerReady = p + (store ? "_done_ready" : "_data_ready");
        ports.push_back(std::move(m));
      }
  }
  tokens.push_back({start});
}

void CirctKernelEngine::setArgs(const std::vector<uint64_t> &a) {
  args = a;
  for (unsigned n = 0; n < names.size(); n++)
    out.verbose(CALL_INFO, 1, 0, "argument %s: 0x%" PRIx64 "\n", names[n].c_str(), args.at(n));
  for (Port &p : ports)
    p.waiting.clear();
  for (Token &t : tokens)
    t.taken = false;
}

void CirctKernelEngine::drive(const std::string &port, uint64_t v) {
  const auto at = driven.find(port);
  if (at != driven.end() && at->second == v)
    return;
  driven[port] = v;
  writeVal(port, v);
}

void CirctKernelEngine::setReset(bool on) {
  drive("reset", on);
  if (!on)
    return;
  drive("out0_ready", 0);
  for (const Token &t : tokens)
    drive(t.port + "_valid", 0);
  for (const Port &p : ports) {
    drive(p.ready, 0);
    drive(p.answerValid, 0);
  }
}

// In the first step this is all that happens: the engine's readys are still low, so nothing else can move.
void CirctKernelEngine::offerTokens() {
  for (const Token &t : tokens) {
    if (t.arg >= 0 && !t.taken)
      drive(t.port, args[t.arg]);
    drive(t.port + "_valid", !t.taken);
  }
  for (Token &t : tokens)
    t.taken = t.taken || readBit(t.port + "_ready");
}

void CirctKernelEngine::serve() {
  drive("out0_ready", 1);
  for (Port &p : ports) {
    p.room = p.waiting.size() < queueSize;
    p.offered = !p.waiting.empty() && p.waiting.front()->ready;
    drive(p.ready, p.room);
    if (p.offered && !p.store) {
      uint64_t v = 0;
      const Bytes &d = p.waiting.front()->data;
      for (unsigned i = 0; i < d.size(); i++)
        v |= uint64_t(d[i]) << (8 * i);
      drive(p.port + "_data", v);
    }
    drive(p.answerValid, p.offered);
  }
  offerTokens(); // the last to be set; from here on the kernel's outputs are what the next edge sees

  for (Port &p : ports) {
    if (p.offered && readBit(p.answerReady))
      p.waiting.pop_front();
    if (!p.room || !readBit(p.valid))
      continue;
    const uint64_t index = readVal(p.port + (p.store ? "_address" : "_addr"));
    Bytes data;
    if (p.store) {
      data = model->readPort(p.port + "_data");
      data.resize(p.elemBytes, 0);
    }
    auto a = std::make_shared<Answer>();
    p.waiting.push_back(a);
    issue("array " + names[p.arg], p.arg, args[p.arg], index, p.elemBytes, p.store ? &data : nullptr,
          [a](const Bytes &d) {
            a->data = d;
            a->ready = true;
          });
  }
}

bool CirctKernelEngine::idle() const {
  return std::all_of(ports.begin(), ports.end(), [](const Port &p) {
    return std::all_of(p.waiting.begin(), p.waiting.end(), [](const auto &a) { return a->ready; });
  });
}

} // namespace SST::SodaSystem
