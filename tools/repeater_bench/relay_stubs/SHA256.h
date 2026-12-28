#pragma once
#include <cstddef>
#include <cstdlib>

// Packet.cpp requires a void-pointer update API. Hashing is outside this bench.
class SHA256 {
public:
  void update(const void*, std::size_t) { std::abort(); }
  void finalize(void*, std::size_t) { std::abort(); }
};
