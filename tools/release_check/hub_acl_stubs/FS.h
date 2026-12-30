#pragma once
#include <stdint.h>
#include <vector>

namespace fs {
struct FS {
  std::vector<uint8_t> bytes;
  unsigned writes = 0;
  bool readOK = true;
  bool writeOK = true;
  bool mkdir(const char*);
};
}
