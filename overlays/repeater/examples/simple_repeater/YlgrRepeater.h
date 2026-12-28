#pragma once
#include <stdint.h>
#include <string.h>

namespace ylgr {

// The dispatcher removes the last packet from the queue before TX starts.
// A quiet queue is not proof of an idle radio. tryResetAGC() is the final
// driver-level interlock and never does a channel scan.
struct RadioTasks {
  enum Action { None, Reset, Restore, Temporary };
  bool agcPending = false;
  bool configPending = false;
  bool active = false;
  bool scheduled = false;
  uint32_t requested = 0, duration = 0;
  uint32_t lastRx = 0, received = 0;

  void noteRx(uint32_t now, uint32_t count) {
    received = count;
    lastRx = now;
  }

  void schedule(uint32_t now, uint32_t minutes) {
    requested = now;
    duration = 2000U + minutes * 60000U;
    scheduled = true;
  }

  bool settingsPending(uint32_t now) const {
    const uint32_t elapsed = now - requested;
    return configPending || (scheduled && elapsed >= 2000U) || (active && elapsed >= duration);
  }

  template<class Radio>
  Action poll(Radio& driver, uint32_t now, uint32_t count, bool sending,
              bool queued, bool rxFault) {
    if (count != received) noteRx(now, count);
    if (sending) return None;

    const uint32_t elapsed = now - requested;
    const bool expire = (active || scheduled) && elapsed >= duration;
    const bool apply = scheduled && elapsed >= 2000U && !expire;
    const bool watchdog = !scheduled && now - lastRx >= 1200000U &&
                          (driver.isInRecvMode() || rxFault);
    if (!expire && !apply && !configPending && (queued || (!watchdog && !agcPending))) return None;
    if (!driver.tryResetAGC()) return None;
    agcPending = false;
    if (expire || apply) {
      scheduled = false;
      active = apply;
      lastRx = now;
      return active ? Temporary : Restore;
    }
    if (!watchdog) return Reset;
    lastRx = now;
    return active ? Temporary : Restore;
  }
};

struct AutoLna {
  enum Action { Keep, Bypass, Enable };
  uint8_t high = 0;
  bool bypass = false;
  uint32_t since = 0;

  Action sample(uint32_t now, int noise, bool enabled) {
    if (!enabled) {
      bypass = false;
      high = 0;
      return Keep;
    }
    if (bypass) {
      if (now - since < 300000U) return Keep;
      bypass = false;
      return Enable;
    }
    if (noise >= 0 || noise <= -82) high = 0;
    else if (++high >= 16) {
      high = 0;
      since = now;
      bypass = true;
      return Bypass;
    }
    return Keep;
  }

  uint32_t remaining(uint32_t now) const {
    const uint32_t age = now - since;
    return bypass && age < 300000U ? (300000U - age) / 1000U : 0U;
  }
};

// Independent causes can be reported on the same health tick. Keep one
// retry per source, with the original timestamp and exact UTF-8 bytes.
enum class AlertKind : uint8_t { Boot, Interference, Wifi, Count };
struct Alerts {
  struct Entry {
    char text[115] = {};
    uint32_t timestamp = 0, sent = 0;
  };
  Entry slots[static_cast<unsigned>(AlertKind::Count)]{};

  const Entry& schedule(AlertKind kind, const char* text, uint32_t stamp, uint32_t now) {
    Entry& e = slots[static_cast<unsigned>(kind)];
    size_t n = strnlen(text, sizeof(e.text) - 1);
    while (n && (static_cast<uint8_t>(text[n]) & 0xC0) == 0x80) --n;
    memcpy(e.text, text, n);
    e.text[n] = 0;
    e.timestamp = stamp;
    e.sent = now;
    return e;
  }

  template<class Send>
  void poll(uint32_t now, Send send) {
    for (auto& e : slots) {
      if (!e.text[0] || now - e.sent < 12000U) continue;
      send(e.text, e.timestamp, true);
      e.text[0] = 0;
    }
  }
};

// Wi-Fi loss and broker downtime are separate events. The MQTT client owns
// transport retries. It must not bring down Wi-Fi and the local web panel.
struct WifiAlarm {
  bool offline = false, alerted = false, everOnline = false;
  uint32_t since = 0, lastAlert = 0;

  bool poll(uint32_t now, bool required, bool connected) {
    if (!required || connected) {
      offline = false;
      if (connected) everOnline = true;
      return false;
    }
    if (!offline) { offline = true; since = now; }
    if (now - since < 1800000U) return false;
    if (alerted && (!everOnline || now - lastAlert < 21600000U)) return false;
    alerted = true;
    lastAlert = now;
    return true;
  }
};
}  // namespace ylgr
