#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

// Only Packet::isValidPathLen is needed. A call to an unrelated packet
// hashing operation would mean the test has left its intended scope.
struct SHA256 {
  void update(const void*, size_t) { abort(); }
  void finalize(uint8_t*, size_t) { abort(); }
};
