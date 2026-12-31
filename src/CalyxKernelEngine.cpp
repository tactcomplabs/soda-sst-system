//
// CalyxKernelEngine.cpp
//

#include "CalyxKernelEngine.h"

#include <algorithm>
#include <cstring>

namespace SST::SodaSystem {

using namespace SST::VerilatorSST;

namespace {
const char *const SUFFIX = "_content_en";
}

CalyxKernelEngine::CalyxKernelEngine(SST::Output &out, const SST::Params &params, VerilatorSSTBase *model,
                                     StdMem *memory, const std::vector<std::string> &order, const StatReg &stat)
    : ArrayKernelEngine(out, params, model, memory, stat) {
  for (const char *p : {"go", "done", "reset"})
    if (!model->isNamedPort(p))
      out.fatal(CALL_INFO, -1, "the kernel has no port %s (is it Calyx's main?)\n", p);

  // the memories are the ports named <m>_content_en
  for (const std::string &p : model->getPortsNames()) {
    if (p.size() <= strlen(SUFFIX) || p.compare(p.size() - strlen(SUFFIX), std::string::npos, SUFFIX))
      continue;
    Mem m;
    m.name = p.substr(0, p.size() - strlen(SUFFIX));
    for (const char *s : {"_addr0", "_write_en", "_write_data", "_read_data", "_done"})
      width(m.name + s);
    if (model->isNamedPort(m.name + "_addr1"))
      out.fatal(CALL_INFO, -1, "memory %s has more than one dimension, which is not handled yet\n", m.name.c_str());
    m.elemBytes = (width(m.name + "_write_data") + 7) / 8;
    if (m.elemBytes > 64 || width(m.name + "_addr0") > 64)
      out.fatal(CALL_INFO, -1, "memory %s: elements wider than 512 bits are not handled\n", m.name.c_str());
    const auto at = std::find(order.begin(), order.end(), m.name);
    if (at == order.end())
      out.fatal(CALL_INFO, -1, "memory %s is not in the arguments parameter\n", m.name.c_str());
    m.arg = at - order.begin();
    mems.push_back(std::move(m));
  }
  if (mems.size() != order.size())
    out.fatal(CALL_INFO, -1, "the arguments parameter names %zu memories, the kernel has %zu\n", order.size(), mems.size());
}

void CalyxKernelEngine::setArgs(const std::vector<uint64_t> &args) {
  for (Mem &m : mems) {
    m.base = args.at(m.arg);
    m.busy = m.answered = m.doneHigh = false;
    out.verbose(CALL_INFO, 1, 0, "memory %s: %u-byte elements at 0x%" PRIx64 "\n", m.name.c_str(), m.elemBytes, m.base);
  }
}

void CalyxKernelEngine::setReset(bool on) {
  writeVal("reset", on);
  if (!on)
    return;
  writeVal("go", 0);
  for (const Mem &m : mems) {
    writeVal(m.name + "_done", 0);
    writeVal(m.name + "_read_data", 0);
  }
}

// go is held until done (Calyx's go/done interface)
bool CalyxKernelEngine::done() {
  if (!readBit("done"))
    return false;
  writeVal("go", 0);
  return true;
}

bool CalyxKernelEngine::idle() const {
  return std::none_of(mems.begin(), mems.end(), [](const Mem &m) { return m.busy || m.answered; });
}

// Per memory: raise done for one step when an answer is in, otherwise take a new request.
void CalyxKernelEngine::serve() {
  for (Mem &m : mems) {
    if (m.answered) {
      // the writes come before the reads: with useVPI each write re-evaluates the model
      Bytes rd((width(m.name + "_read_data") + 7) / 8, 0);
      std::copy_n(m.data.begin(), std::min(m.data.size(), rd.size()), rd.begin());
      model->writePort(m.name + "_read_data", rd);
      writeVal(m.name + "_done", 1);
      m.answered = m.busy = false;
      m.doneHigh = true;
      continue;   // content_en is still the request just answered
    }
    if (m.doneHigh) {
      writeVal(m.name + "_done", 0);
      m.doneHigh = false;
    }
    if (m.busy || !readBit(m.name + SUFFIX))
      continue;
    const uint64_t index = readVal(m.name + "_addr0");
    m.busy = true;
    if (readBit(m.name + "_write_en")) {
      Bytes data = model->readPort(m.name + "_write_data");
      data.resize(m.elemBytes, 0);
      issue("memory " + m.name, m.arg, m.base, index, m.elemBytes, &data, [&m](const Bytes &) { m.answered = true; });
    } else {
      issue("memory " + m.name, m.arg, m.base, index, m.elemBytes, nullptr, [&m](const Bytes &d) {
        m.data = d;
        m.answered = true;
      });
    }
  }
}

} // namespace SST::SodaSystem
