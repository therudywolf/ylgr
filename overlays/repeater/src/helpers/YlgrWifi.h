#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace YlgrWifi {

constexpr uint8_t kProfiles = 4;
enum class Link : uint8_t { Pending, Failed, Online };
enum class Action : uint8_t { Wait, Connect, PowerDown, KeepAlive };
enum class Scan : uint8_t { Temporary, Interrupt, KeepConnection };

// Neither a stale driver status nor a stale GOT_IP event proves a live link.
inline Link confirmedLink(Link event, bool driverConnected) {
  return event == Link::Online && !driverConnected ? Link::Pending : event;
}

// Keep deadlines out of the state encoding. Both a first attempt and the end
// of a cooldown can land exactly at millis() == 0.
class Retry {
  enum class Phase : uint8_t { Idle, Trying, Connected, Cooling };
  Phase phase_ = Phase::Idle;
  uint32_t since_ = 0;
  uint32_t cooldown_ = 0;
  uint8_t failures_ = 0;
  uint8_t level_ = 0;
  uint8_t preferred_ = 0;
  uint8_t profile_ = 0;

public:
  uint8_t profile() const { return profile_; }
  uint8_t failures() const { return failures_; }
  uint8_t level() const { return level_; }
  bool cooling() const { return phase_ == Phase::Cooling; }
  uint32_t cooldownMs() const { return cooldown_; }

  void reset() {
    phase_ = Phase::Idle;
    failures_ = level_ = 0;
    cooldown_ = 0;
  }

  // An interrupted attempt is repeated on the same profile. A scan that
  // temporarily started the radio must leave the cooldown intact.
  Scan beginScan(bool started, bool connected) {
    if (!started) return Scan::Temporary;
    if (connected) return Scan::KeepConnection;
    if (phase_ == Phase::Trying) phase_ = Phase::Idle;
    return Scan::Interrupt;
  }

  Action poll(uint32_t now, Link link, bool manualPower) {
    const uint32_t elapsed = now - since_;
    if (cooling()) {
      if (elapsed < cooldown_) return Action::Wait;
      failures_ = 0;
      cooldown_ = 0;
    } else if (link == Link::Online) {
      if (phase_ == Phase::Connected && elapsed < 30000) return Action::Wait;
      // A manual override does not validate any of the automatic profiles.
      if (!manualPower) preferred_ = profile_;
      phase_ = Phase::Connected;
      failures_ = level_ = 0;
      since_ = now;
      return Action::KeepAlive;
    } else if (phase_ == Phase::Trying) {
      // Allow a full scan + authentication + DHCP unless the driver failed.
      if (elapsed < (link == Link::Failed ? 3000U : 18000U)) return Action::Wait;
      if (++failures_ == kProfiles) {
        static constexpr uint32_t steps[] = {25000, 60000, 120000, 300000};
        cooldown_ = steps[level_];
        if (level_ + 1U < sizeof(steps) / sizeof(steps[0])) ++level_;
        phase_ = Phase::Cooling;
        since_ = now;
        return Action::PowerDown;
      }
    }

    // Losing an established connection never counts as a failed attempt.
    profile_ = (preferred_ + failures_) % kProfiles;
    phase_ = Phase::Trying;
    since_ = now;
    return Action::Connect;
  }
};

inline bool parseTxPower(const char* arg, int8_t& qdBm) {
  if (!arg) return false;
  while (*arg == ' ') ++arg;
  const bool automatic = strncmp(arg, "auto", 4) == 0;
  char* end = nullptr;
  const float dbm = automatic ? 0.0f : strtof(arg, &end);
  const char* tail = automatic ? arg + 4 : end;
  while (*tail == ' ') ++tail;
  if (*tail || (!automatic && !(dbm >= 8.5f && dbm <= 19.5f))) return false;
  qdBm = automatic ? 0 : static_cast<int8_t>(dbm * 4.0f + 0.5f);
  return true;
}

}  // namespace YlgrWifi
