#pragma once
#include <stdint.h>

// Only decoded envelope metadata survives the RX callback. No raw bytes,
// path hashes, transport codes or payload are retained.
class YlgrAir {
public:
  enum { Capacity = 32, MaxPath = 64, MaxPayload = 184 };
  struct Record {
    uint32_t at;
    float snr, rssi;
    uint8_t type, route, hops, hashBytes;
    bool direct() const { return route == 2 || route == 3; }
    uint32_t age(uint32_t now) const { return (now - at) / 1000U; }
    const char* name() const {
      static const char* const names[] = {
        "REQ", "RESP", "TXT", "ACK", "ADV", "GROUP", "DATA", "ANON",
        "PATH", "TRACE", "MULTI", "CTRL", "0xC", "0xD", "0xE", "RAW"
      };
      return names[type];
    }
  };

  bool push(const uint8_t* raw, int len, float snr, float rssi, uint32_t now) {
    // logRxRaw runs before Dispatcher::tryParsePacket, even for short frames.
    if (!raw || len < 2 || (raw[0] >> 6) != 0) return false;
    const uint8_t route = raw[0] & 3;
    const int header = (route == 0 || route == 3) ? 6 : 2;
    if (len <= header) return false;
    const uint8_t path = raw[header - 1];
    const uint8_t width = (path >> 6) + 1;
    const uint8_t count = path & 63;
    const int bytes = count * width;
    const int payload = len - header - bytes;
    if (width > 3 || bytes > MaxPath || payload <= 0 || payload > MaxPayload) return false;
    Record r{now, snr, rssi, uint8_t((raw[0] >> 2) & 15), route, count, width};
    // DIRECT carries the remaining route (TRACE carries SNR samples).
    if (r.direct()) r.hops = r.hashBytes = 0;
    entries[total++ % Capacity] = r;
    if (used < Capacity) ++used;
    return true;
  }

  uint8_t size() const { return used; }
  const Record* get(uint8_t index = 0) const {
    return index < used ? &entries[(total - 1 - index) % Capacity] : nullptr;
  }

  // Keep the selected packet stable as new frames arrive. Once overwritten,
  // return to the newest frame. New arrivals are reachable on wraparound.
  struct Cursor {
    uint32_t selected = 0;
    bool details = false;
    void open(const YlgrAir& air) { selected = air.total; details = false; }
    uint8_t index(const YlgrAir& air) const {
      const uint32_t offset = air.total - selected;
      return selected != 0 && offset < air.size() ? offset : 0;
    }
    void next(const YlgrAir& air) {
      const uint8_t i = index(air) + 1;
      selected = air.total - (i < air.size() ? i : 0);
    }
    void enter(const YlgrAir& air) {
      selected = air.total - index(air);
      if (air.size()) details = !details;
    }
  };

private:
  Record entries[Capacity]{};
  uint32_t total = 0;
  uint8_t used = 0;
};
