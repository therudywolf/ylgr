#pragma once

#include <MeshCore.h>
#include <string.h>

// The companion protocol tracks one phone command at a time. UI requests
// share the RTC tag allocator but must neither replace nor consume this slot.
class YlgrPendingRequest {
public:
  enum Kind : uint8_t { None, Login, Status, Telemetry, Binary, Discovery };

  void begin(Kind kind, const uint8_t* key, uint32_t tag, uint32_t now, uint32_t timeout) {
    _kind = kind;
    _loginPeer = nullptr;
    memcpy(_key, key, sizeof(_key));
    _tag = tag;
    _start = now;
    _timeout = timeout;
  }

  // A correlation ID, not an access token. Seed once per run so sequential
  // requests cannot collide even if the RNG or clock repeats a value.
  template<class Random>
  uint32_t nextLoginTag(Random& random) {
    if (!_seeded) {
      random.random(reinterpret_cast<uint8_t*>(&_sequence), sizeof(_sequence));
      _seeded = true;
    }
    return ++_sequence;
  }

  void beginRepeaterLogin(const uint8_t* key, uint32_t attempt, uint32_t now, uint32_t timeout) {
    begin(Login, key, attempt, now, timeout);
    // Keep legacy uncertainty across A -> B -> A and unrelated phone requests.
    // A missing response cannot be matched to a second untagged login.
    LegacyPeer* peer = nullptr;
    LegacyPeer* available = nullptr;
    for (auto& previous : _recent) {
      if (previous.used && !memcmp(previous.key, key, PUB_KEY_SIZE)) {
        peer = &previous;
        break;
      }
      if (!previous.used || (!previous.tagged && previous.elapsed(now))) available = &previous;
    }
    if (!peer) {
      // Prefer an unused slot. If every record is recent, continue to
      // accept exact echoes but do not guess at the identity of old replies.
      if (!available) {
        available = &_recent[_replace++ % PeerCount];
        _overflow = true;
        _overflowAt = now;
      }
      peer = available;
      *peer = {};
      memcpy(peer->key, key, PUB_KEY_SIZE);
      peer->used = true;
    }
    if (_overflow && now - _overflowAt >= QuietMs) _overflow = false;
    // Older servers can restart with an earlier RTC. Do not retain a
    // duplicate-suppression clock forever after a quiet interval.
    if (peer->elapsed(now)) peer->answered = false;
    _allowLegacy = !_overflow && !peer->tagged && (!peer->unanswered || peer->elapsed(now));
    peer->started = now;
    peer->guard = timeout > QuietMs ? timeout : QuietMs;
    peer->unanswered = true;
    _loginPeer = peer;
  }

  void cancelLogin(const uint8_t* key = nullptr) {
    if (_kind == Login && (!key || !memcmp(_key, key, PUB_KEY_SIZE))) _kind = None;
  }

  static bool taggedLogin(const uint8_t* data, uint8_t len) {
    // Binary owner replies may contain the same two letters in a name.
    // Match the envelope, not just the marker, before reserving this reply.
    return len >= 15 && len < 16 + CIPHER_BLOCK_SIZE && data[4] == 0 &&
           data[5] == 0 && data[6] <= 1 && (data[6] == 1) == ((data[7] & 3) == 3) &&
           data[13] == 'Y' && data[14] == 'L' &&
           (len == 15 || (data[15] == 1 && padded(data, len, 16)));
  }

  // An ambiguous legacy reply must not become an unsolicited phone frame.
  // Keep the filter local to peers with an unanswered login. An unrelated
  // matched phone command always takes precedence over this heuristic.
  bool discardUnmatchedLogin(const uint8_t* key, const uint8_t* data, uint8_t len, uint32_t now) const {
    if (taggedLogin(data, len)) return true;
    if (!isLoginSuccess(data, len)) return false;
    for (const auto& peer : _recent) {
      if (peer.used && peer.unanswered && !peer.elapsed(now) &&
          !memcmp(key, peer.key, PUB_KEY_SIZE)) return true;
    }
    return false;
  }

  Kind take(const uint8_t* key, uint32_t tag, const uint8_t* data, uint8_t len,
            uint32_t now, bool pathDiscovery = false) {
    if (_kind == None || len <= 4) return None;
    if (now - _start >= _timeout) {
      _kind = None;
      return None;
    }
    if ((_kind == Discovery) != pathDiscovery || memcmp(_key, key, sizeof(_key)) != 0) return None;
    const bool echoed = taggedLogin(data, len);
    if (_kind == Login) {
      if (echoed) {
        if (!_loginPeer || len < 16 || memcmp(data + 8, &_tag, sizeof(_tag))) return None;
        _loginPeer->tagged = true;
      } else {
        if (!isLoginSuccess(data, len)) return None;
        if (_loginPeer) {
          if (data[4] == 0 && (data[6] > 1 || (data[6] == 1) != ((data[7] & 3) == 3))) return None;
          if (!_allowLegacy || (_loginPeer->answered && tag <= _loginPeer->serverTime)) return None;
          _loginPeer->serverTime = tag;
          _loginPeer->answered = true;
        }
      }
      if (_loginPeer) _loginPeer->unanswered = false;
    } else if (echoed || tag != _tag) {
      return None;
    }
    // A login reply uses the server clock, which can equal the STATUS tag.
    if (_kind == Status && len < 4 + 52) return None;
    Kind matched = _kind;
    _kind = None;
    return matched;
  }

private:
  static bool padded(const uint8_t* data, uint8_t len, uint8_t used) {
    if (len < used || len - used >= CIPHER_BLOCK_SIZE) return false;
    while (used < len) {
      if (data[used++] != 0) return false;
    }
    return true;
  }

  static bool isLoginSuccess(const uint8_t* data, uint8_t len) {
    if (len >= 6 && !memcmp(data + 4, "OK", 2)) return padded(data, len, 6);
    return len >= 13 && data[4] == 0 && data[6] <= 2 && padded(data, len, 13);
  }

  static constexpr uint32_t QuietMs = 60000;
  static constexpr unsigned PeerCount = 4;
  struct LegacyPeer {
    uint8_t key[PUB_KEY_SIZE]{};
    bool used = false, tagged = false, unanswered = false, answered = false;
    uint32_t started = 0, guard = 0, serverTime = 0;
    bool elapsed(uint32_t now) const { return now - started >= guard; }
  };
  LegacyPeer _recent[PeerCount]{};
  LegacyPeer* _loginPeer = nullptr;
  unsigned _replace = 0;
  bool _allowLegacy = false, _overflow = false, _seeded = false;
  uint32_t _overflowAt = 0, _sequence = 0;
  Kind _kind = None;
  uint8_t _key[PUB_KEY_SIZE]{};
  uint32_t _tag = 0, _start = 0, _timeout = 0;
};
