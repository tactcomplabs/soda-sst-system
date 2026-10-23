//
// BambuImage.cpp
//

#include "BambuImage.h"

#include <fstream>
#include <sstream>

namespace SST::SodaSystem {

bool BambuImage::load(const std::string &path, std::string &err) {
  std::ifstream f(path);
  if (!f) {
    err = "cannot open " + path;
    return false;
  }
  std::string line;
  while (std::getline(f, line)) {
    std::istringstream is(line);
    std::string kind, zero;
    is >> kind >> zero;
    if (kind == "w") {
      unsigned idx;
      uint64_t elem, val;
      is >> std::dec >> idx >> std::hex >> elem >> val;
      if (params.size() <= idx)
        params.resize(idx + 1, 0);
      params[idx] = val;
    } else if (kind == "m") {
      unsigned id;
      uint64_t addr;
      unsigned size;
      std::string hex;
      is >> std::dec >> id >> std::hex >> addr >> std::dec >> size >> hex;
      if (hex.size() != 2 * size) {
        err = "bad region in " + path + ": " + line.substr(0, 40);
        return false;
      }
      Region r;
      r.addr = addr;
      r.bytes.resize(size);
      for (unsigned j = 0; j < size; j++)
        r.bytes[j] = uint8_t(std::stoul(hex.substr(hex.size() - 2 * (j + 1), 2), nullptr, 16));
      regions.push_back(std::move(r));
    }
  }
  return true;
}

} // namespace SST::SodaSystem
