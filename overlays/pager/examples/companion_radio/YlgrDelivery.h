#pragma once

#include <MeshCore.h>
#include <string.h>

namespace ylgr {

// Both the initial transmission and its single retry can be acknowledged.
// The value zero is reserved for the absence of an expected token.
struct AckWindow {
  enum State { Idle, Waiting, Retry, Late, Delivered, Missing };
  State state = Idle;
  uint32_t first = 0, second = 0, started = 0, sent = 0, timeout = 0;
  uint32_t rtt = 0, done = 0;

  bool busy() const { return state == Waiting || state == Retry || state == Late; }

  bool begin(uint32_t token, uint32_t now, uint32_t estimate) {
    if (busy()) return false;
    first = token;
    second = 0;
    started = sent = now;
    timeout = estimate > 2500 ? estimate : 6000;
    rtt = 0;
    state = token ? Waiting : Missing;
    done = now;
    return true;
  }

  bool expired(uint32_t now) const { return busy() && now - sent >= timeout; }

  void retried(uint32_t token, uint32_t now, uint32_t estimate) {
    second = token;
    state = token ? Retry : Late;  // enqueue failed: keep listening for the first ACK
    sent = now;
    timeout = estimate > 3000 ? estimate : 7000;
  }

  void finish(uint32_t now) {
    state = Missing;
    done = now;
    first = second = 0;
  }

  bool receive(uint32_t token, uint32_t now) {
    if (!busy() || !token || (token != first && token != second)) return false;
    if (state != Waiting && expired(now)) {
      finish(now);
      return false;
    }
    state = Delivered;
    rtt = now - started;
    done = now;
    first = second = 0;
    return true;
  }
};

// Store identities rather than pointers into mutable slots. Keep independent
// tables so an SOS with retries cannot evict the phone's outstanding sends.
template<size_t N>
class AckLedger {
  struct Entry {
    uint32_t token, at;
    uint8_t key[PUB_KEY_SIZE];
  };
  Entry entries[N] = {};
  size_t next = 0;
public:
  bool contains(uint32_t token) const {
    for (const auto& e : entries) if (e.token == token) return true;
    return false;
  }

  void record(uint32_t token, uint32_t now, const uint8_t* key) {
    if (!token) return;
    Entry& e = entries[next];
    next = (next + 1) % N;
    e.token = token;
    e.at = now;
    memcpy(e.key, key, sizeof(e.key));
  }
  const uint8_t* take(uint32_t token, uint32_t now, uint32_t& elapsed) {
    if (!token) return nullptr;
    for (auto& e : entries) {
      if (e.token != token) continue;
      e.token = 0;
      elapsed = now - e.at;
      return e.key;
    }
    return nullptr;
  }
};

// Archive v2 may end with one 32-byte binding per entry in chronological
// order. Older readers ignore the trailer. Never serialize a channel secret.
struct Binding {
  uint8_t id[PUB_KEY_SIZE];

  bool present() const {
    for (uint8_t b : id) if (b) return true;
    return false;
  }
  bool matches(const uint8_t* key) const {
    return present() && memcmp(id, key, sizeof(id)) == 0;
  }
};

struct ReplyTarget {
  Binding binding = {};
  bool direct = false;
  uint8_t slot = 0;

  void select(bool dm, uint8_t index, const Binding& identity) {
    binding = identity;
    direct = dm;
    slot = index;
  }
  bool channelMatches(uint8_t index, const Binding& current) const {
    return !direct && index == slot && binding.matches(current.id);
  }
};

struct HubRequest {
  Binding peer = {};
  uint32_t started = 0;
  uint32_t tag = 0;
  bool pending = false;
  // A pin change cancels the waiter, but not replies already in flight.
  // Keep the full identity for each of the last three UI requests.
  struct Recent {
    Binding peer;
    uint32_t tag;
    uint32_t start;
  } recent[3] = {};
  uint8_t count = 0;

  void start(const uint8_t* key, uint32_t id, uint32_t now) {
    if (peer.present()) {
      recent[2] = recent[1];
      recent[1] = recent[0];
      recent[0] = {peer, tag, started};
      if (count < 3) ++count;
    }
    memcpy(peer.id, key, sizeof(peer.id));
    tag = id;
    started = now;
    pending = true;
  }
  bool owns(const uint8_t* key, uint32_t id, uint32_t now) const {
    if (tag == id && now - started < 60000 && peer.matches(key)) return true;
    for (uint8_t i = 0; i < count; ++i) {
      const auto& old = recent[i];
      if (id == old.tag && now - old.start < 60000 && old.peer.matches(key)) return true;
    }
    return false;
  }
  bool accept(const uint8_t* key, uint32_t id, uint32_t now, uint32_t limit) {
    if (!pending || now - started >= limit || tag != id || !peer.matches(key)) return false;
    pending = false;
    return true;
  }
};

// The repeater echoes the optional two-character CLI command prefix.
// Use a non-hex first character to stay outside normal numeric client IDs.
inline uint16_t cliToken(uint32_t seq) {
  const char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
  return (uint16_t)('G' + (seq / 62) % 20) << 8 | alphabet[seq % 62];
}
inline uint16_t replyToken(const char* text) {
  if (!text || !text[0] || !text[1] || text[2] != '|') return 0;
  return (uint16_t)(uint8_t)text[0] << 8 | (uint8_t)text[1];
}

} // namespace ylgr
