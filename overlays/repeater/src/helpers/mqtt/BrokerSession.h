#pragma once

#include <atomic>
#include <stdint.h>

namespace mqtt_uplink {

// ESP-MQTT runs callbacks on a separate task. Only the phase is shared.
// The main loop owns all timers, retry counters and client lifetime.
class BrokerSession {
 public:
  enum class Action { None, Start, Stop };
  // Allow several 10 s network operations (DNS/TCP, TLS, WS and CONNACK).
  static constexpr uint32_t kConnectTimeoutMs = 60000;

  bool connected() const { return phase_ == Phase::Online; }
  bool connecting() const { return phase_ == Phase::Connecting; }
  bool waiting() const { return phase_ == Phase::Backoff; }

  // The initial announcement and manual sends also count toward this
  // broker's interval. A reconnect on another broker must not postpone it.
  bool takeStatusSlot(uint32_t now, bool periodic, uint32_t interval, bool force = false) {
    if (!connected()) return false;
    if (!force && announced_ && (!periodic || now - last_status_ < interval)) return false;
    announced_ = true;
    last_status_ = now;
    return true;
  }

  void onConnected() {
    Phase expected = Phase::Connecting;
    phase_.compare_exchange_strong(expected, Phase::Online);
  }

  void onFailure() {
    Phase phase = phase_.load();
    while (phase == Phase::Connecting || phase == Phase::Online) {
      if (phase_.compare_exchange_strong(phase, Phase::Failed)) return;
    }
  }

  void reset() {
    phase_ = Phase::Idle;
    failures_ = 0;
  }

  void startFailed(uint32_t now) {
    phase_ = Phase::Backoff;
    since_ = now;
    if (failures_ < 6) ++failures_;
  }

  uint32_t retryDelayMs() const {
    if (failures_ == 0) return 0;
    return failures_ >= 6 ? 300000u : (10000u << (failures_ - 1));
  }

  Action poll(uint32_t now, bool ready, bool token_expiring, bool allow_start) {
    Phase phase = phase_.load();
    if (!ready || token_expiring) {
      reset();
      return phase == Phase::Idle || phase == Phase::Backoff ? Action::None : Action::Stop;
    }
    if (phase == Phase::Online) {
      failures_ = 0;
      return Action::None;
    }
    if (phase == Phase::Connecting) {
      if (now - since_ < kConnectTimeoutMs) return Action::None;
      // An acknowledgement may arrive at the timeout boundary.
      if (!phase_.compare_exchange_strong(phase, Phase::Failed)) return Action::None;
      phase = Phase::Failed;
    }
    if (phase == Phase::Failed) {
      startFailed(now);
      return Action::Stop;
    }
    if (!allow_start || (phase == Phase::Backoff && now - since_ < retryDelayMs())) {
      return Action::None;
    }
    since_ = now;
    announced_ = false;
    phase_ = Phase::Connecting;
    return Action::Start;
  }

 private:
  enum class Phase : uint32_t { Idle, Connecting, Online, Failed, Backoff };
  std::atomic<Phase> phase_{Phase::Idle};
  uint32_t since_ = 0;
  uint32_t last_status_ = 0;
  uint8_t failures_ = 0;
  bool announced_ = false;
};

}  // namespace mqtt_uplink
