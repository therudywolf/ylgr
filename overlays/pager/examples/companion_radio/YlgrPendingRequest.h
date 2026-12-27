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
    memcpy(_key, key, sizeof(_key));
    _tag = tag;
    _start = now;
    _timeout = timeout;
  }

  Kind take(const uint8_t* key, uint32_t tag, const uint8_t* data, uint8_t len,
            uint32_t now, bool pathDiscovery = false) {
    if (_kind == None || len <= 4) return None;
    if (now - _start >= _timeout) {
      _kind = None;
      return None;
    }
    if ((_kind == Discovery) != pathDiscovery || memcmp(_key, key, sizeof(_key)) != 0) return None;
    if (_kind == Login) {
      // Login carries the server clock, not the request tag. The servers
      // send no response on failure, so an unrelated reply is not a rejection.
      if (!isLoginSuccess(data, len)) return None;
    } else if (tag != _tag) {
      return None;
    }
    // A login reply uses the server clock, which can equal the STATUS tag.
    if (_kind == Status && len < 4 + 52) return None;
    Kind matched = _kind;
    _kind = None;
    return matched;
  }

private:
  static bool isLoginSuccess(const uint8_t* data, uint8_t len) {
    uint8_t used;
    if (len >= 6 && memcmp(data + 4, "OK", 2) == 0) {
      used = 6;  // legacy repeater
    } else if (len >= 13 && data[4] == 0 && data[6] <= 2) {
      used = 13; // RESP_SERVER_LOGIN_OK, including room guest mode and firmware level
    } else {
      return false;
    }
    // A PATH wrapper changes the alignment, leaving 0..15 bytes of zero padding.
    if (len - used >= CIPHER_BLOCK_SIZE) return false;
    while (used < len) {
      if (data[used++] != 0) return false;
    }
    return true;
  }

  Kind _kind = None;
  uint8_t _key[PUB_KEY_SIZE];
  uint32_t _tag, _start, _timeout;
};
