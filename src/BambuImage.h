//
// BambuImage.h
//
// Reads a file in the format of bambu's testbench images (tb_init.mem, tb_expected.mem), as
// bambu's tb_shim_pkg.sv defines it:
//
//   w <run> <id> <element> <value>        argument P<id> (decimal run and id, hex the rest)
//   m <run> <id> <addr> <bytes> <hex>     a memory region; <bytes> is decimal, the hex string holds
//                                         the bytes most significant first
//

#ifndef _BAMBUIMAGE_H_
#define _BAMBUIMAGE_H_

#include <cstdint>
#include <string>
#include <vector>

namespace SST::SodaSystem {

struct BambuImage {
  struct Region {
    uint64_t addr = 0;
    std::vector<uint8_t> bytes;
  };

  std::vector<Region> regions;
  std::vector<uint64_t> params; ///< argument values, by number

  /// Add what the file holds; false and a message in err if it cannot be read.
  bool load(const std::string &path, std::string &err);
};

} // namespace SST::SodaSystem

#endif
