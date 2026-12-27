#pragma once

#include "YlgrDelivery.h"

namespace ylgr {

// Only the public identity is persistent. No ACL, password or contact flags.
struct HubPin {
  enum Mode : uint8_t { Build, None, Selected };
  Mode mode = Build;
  Binding key = {};

  // Explicit byte format, independent of struct padding. Reject corrupt records
  // rather than silently reverting a user override to the build default.
  static constexpr size_t Size = PUB_KEY_SIZE + 3;
  static uint8_t checksum(const uint8_t* bytes) {
    uint8_t crc = 0;
    for (size_t i = 0; i < Size - 1; ++i) {
      crc ^= bytes[i];
      for (int j = 0; j < 8; ++j) crc = (crc << 1) ^ ((crc & 128) ? 7 : 0);
    }
    return crc;
  }
  void encode(uint8_t* bytes) const {
    bytes[0] = 1;
    bytes[1] = mode;
    memcpy(bytes + 2, key.id, sizeof(key.id));
    bytes[Size - 1] = checksum(bytes);
  }
  bool decode(const uint8_t* bytes, size_t len) {
    mode = None;
    key = {};
    if (len != Size || bytes[0] != 1 || bytes[1] > Selected ||
        bytes[Size - 1] != checksum(bytes)) return false;
    Binding saved{};
    memcpy(saved.id, bytes + 2, sizeof(saved.id));
    if ((bytes[1] == Selected) != saved.present()) return false;
    mode = Mode(bytes[1]);
    key = saved;
    return true;
  }
};

// One volatile login, like the phone request slot. A new attempt revokes the
// previous role immediately, including when sending fails or the server is silent.
class HubAccess {
public:
  enum Role : uint8_t { Unknown, Guest, Admin };
  void begin(const uint8_t* key) {
    memcpy(peer.id, key, sizeof(peer.id));
    role = Unknown;
    waiting = true;
  }
  void revoke(const uint8_t* key) {
    if (peer.matches(key)) *this = HubAccess{};
  }
  // Called only for a LOGIN already validated by YlgrPendingRequest::take.
  void matched(const uint8_t* key, const uint8_t* data, size_t len) {
    if (!waiting || !peer.matches(key)) return;
    waiting = false;
    // Legacy "OK" has no admin proof. The repeater sets byte 6 from ACL bits 0..1.
    role = len >= 13 && data[4] == 0 && data[6] == 1 && (data[7] & 3) == 3 ? Admin : Guest;
  }
  Role forPeer(const uint8_t* key) const { return peer.matches(key) ? role : Unknown; }
private:
  Binding peer = {};
  Role role = Unknown;
  bool waiting = false;
};

struct CoverageWalk {
  bool active = false;
  bool interrupted = false;
  uint32_t started = 0, last = 0;
  uint16_t sent = 0, replies = 0;
  int16_t weakest = 0, strongest = 0, latest = 0;

  void begin(uint32_t now) {
    *this = CoverageWalk{};
    active = true;
    started = last = now;
  }
  bool expired(uint32_t now) const { return active && now - started >= 1800000U; }
  bool due(uint32_t now) const { return active && !expired(now) && now - last >= 15000U; }
  void sentAt(uint32_t now) {
    last = now;
    ++sent;
  }
  static int16_t localRSSI(float sample) {
    return sample >= -160 && sample < 0 ? (int16_t)sample : 0;
  }
  void reply(uint32_t now, int16_t local) {
    if (!active || expired(now) || replies >= sent) return;
    ++replies;
    latest = local;
    if (!local) return;
    if (!weakest || local < weakest) weakest = local;
    if (!strongest || local > strongest) strongest = local;
  }
  void stop(bool pending) {
    if (!active) return;
    active = false;
    interrupted = pending;
  }
};

}  // namespace ylgr
