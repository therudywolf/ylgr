#pragma once

#include "WebPanelServer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace WebHealth {

constexpr size_t kJsonSize = 1024;
constexpr size_t kReplySize = 256;

// Accept the compact, flat numeric objects emitted by the stats commands.
// In particular, do not splice a truncated reply or nan/inf into public JSON.
inline bool numericStats(const char* p) {
  if (*p++ != '{') return false;
  for (;;) {
    if (*p++ != '"') return false;
    const size_t key = strspn(p, "abcdefghijklmnopqrstuvwxyz0123456789_");
    if (!key) return false;
    p += key;
    if (*p++ != '"' || *p++ != ':') return false;
    if (*p == '-') ++p;
    const size_t digits = strspn(p, "0123456789");
    if (!digits || (digits > 1 && *p == '0')) return false;
    p += digits;
    if (*p == '.') {
      const size_t decimals = strspn(++p, "0123456789");
      if (!decimals) return false;
      p += decimals;
    }
    if (*p == '}') return p[1] == 0;
    if (*p++ != ',') return false;
  }
}

inline const char* matchWord(const char* p, const char* const* choices) {
  for (; *choices; ++choices) {
    const size_t len = strlen(*choices);
    if (strncmp(p, *choices, len) == 0 && (p[len] == ' ' || p[len] == 0)) return *choices;
  }
  return "unknown";
}

inline const char* wifiState(const char* reply, int& rssi) {
  rssi = 0;
  // The unquoted network name can itself contain " status:" or " rssi:".
  // Only the last status and fields following it belong to the network service.
  const char* status = nullptr;
  while ((reply = strstr(reply, " status:")) != nullptr) {
    reply += 8;
    status = reply;
  }
  if (!status) return "unknown";
  static const char* const states[] = {"connected", "connecting", "disconnected", "backoff", "unconfigured", nullptr};
  const char* state = matchWord(status, states);
  const char* signal = strstr(status, " rssi:");
  if (signal && strcmp(state, "connected") == 0) {
    char* end;
    const long value = strtol(signal + 6, &end, 10);
    if (end != signal + 6 && (*end == '(' || *end == ' ' || *end == 0) && value >= -127 && value <= 0) {
      rssi = static_cast<int>(value);
    }
  }
  return state;
}

// A zero result means no response should be sent from this buffer.
inline size_t formatJson(WebPanelCommandRunner& runner, const char* firmware, char* reply, char* out, size_t capacity) {
  size_t used = 0;
  const auto append = [&](const char* text) -> bool {
    const size_t len = strlen(text);
    if (len >= capacity - used) return false;
    memcpy(out + used, text, len + 1);
    used += len;
    return true;
  };
  const auto query = [&](const char* command) {
    memset(reply, 0, kReplySize);
    runner.runWebCommand(command, reply, kReplySize);
    reply[kReplySize - 1] = 0;
  };

  if (!append("{\"fw\":\"")) return 0;
  for (const char* p = firmware; *p; ++p) {
    char escaped[7] = {*p, 0};
    if (*p == '\\' || *p == '"') {
      escaped[0] = '\\';
      escaped[1] = *p;
    } else if (static_cast<unsigned char>(*p) < 0x20) {
      snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(*p));
    }
    if (!append(escaped)) return 0;
  }
  if (!append("\"")) return 0;

  static const struct { const char* key; const char* command; } fields[] = {
    {",\"core\":", "stats-core"}, {",\"radio\":", "stats-radio"}, {",\"packets\":", "stats-packets"}
  };
  for (const auto& field : fields) {
    query(field.command);
    if (numericStats(reply) && (!append(field.key) || !append(reply))) return 0;
  }

  query("get wifi.status");
  int rssi;
  const char* state = wifiState(reply, rssi);
  query("get lna.state");
  static const char* const modes[] = {"on", "off", "bypass", "n/a", nullptr};
  const char* lna = strncmp(reply, "> ", 2) == 0 ? matchWord(reply + 2, modes) : "unknown";
  const int count = snprintf(out + used, capacity - used, ",\"wifi\":\"%s\",\"wifi_rssi\":%d,\"lna\":\"%s\"}",
                             state, rssi, lna);
  return count < 0 || static_cast<size_t>(count) >= capacity - used ? 0 : used + static_cast<size_t>(count);
}

}  // namespace WebHealth
