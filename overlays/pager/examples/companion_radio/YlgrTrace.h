#pragma once
#include <Packet.h>
#include <string.h>

namespace ylgr {
constexpr uint32_t TraceTimeoutMs = 7000;
inline bool traceMatches(uint32_t expected, uint32_t actual, uint32_t sent, uint32_t now) {
  return expected == actual && now - sent <= TraceTimeoutMs;
}

// A contact must still exist under the original full key on every retry.
// Only discovery supplies a short identifier and permits an unknown repeater.
struct TraceTarget {
  enum { DiscoveryBytes = 8 };
  uint8_t key[PUB_KEY_SIZE]{};
  uint8_t length = 0;

  bool select(const uint8_t* src, size_t n) {
    length = 0;
    if (!src || (n != PUB_KEY_SIZE && n != DiscoveryBytes)) return false;
    memmove(key, src, n); // retries reuse this same buffer
    length = n;
    return true;
  }
  bool valid() const { return length == PUB_KEY_SIZE || length == DiscoveryBytes; }
  bool matches(const uint8_t* current) const {
    return valid() && current && memcmp(key, current, length) == 0;
  }
  bool canSend(const uint8_t* current) const {
    return current ? matches(current) : length == DiscoveryBytes;
  }
};

// A normal path encodes size-1, a TRACE encodes log2(size). There is no
// three-byte TRACE. Never turn 3-byte hashes into 4-byte reads or send a
// partial round trip when the selected route exceeds the pager's limit.
inline uint8_t traceRoundTrip(uint8_t* out, const uint8_t* path, uint8_t encoded,
                              const uint8_t* repeater) {
  const uint8_t width = (encoded >> 6) + 1;
  const uint8_t hops = encoded & 63;
  if (width > 2 || !hops || hops > 8 || (2 * hops + (repeater ? 1 : 0)) * width > MAX_PATH_SIZE)
    return 0;
  uint8_t n = hops * width;
  memcpy(out, path, n);
  if (repeater) {
    memcpy(out + n, repeater, width);
    n += width;
  }
  for (int h = hops - 1; h >= 0; --h) {
    memcpy(out + n, path + h * width, width);
    n += width;
  }
  return n;
}
} // namespace ylgr
