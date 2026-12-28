#pragma once

#include <MeshCore.h>
#include <string.h>

// Keep each recipient and all its ACKs until the last reply window closes.
class YlgrSos {
public:
  static constexpr uint8_t MaxTargets = 3;
  static constexpr uint8_t MaxRounds = 3;
  static constexpr uint32_t RoundMs = 30000;
  static constexpr uint32_t TurboMs = 150000;

  bool busy() const { return _active || _draining; }
  bool active() const { return _active; }
  bool boostActive(uint32_t now) const { return _draining && now - _start < TurboMs; }
  bool channelQueued() const { return _channel; }
  bool directQueued() const { return _direct; }
  uint8_t total() const { return _total; }
  uint8_t acked() const { return _acked; }

  bool prepare() {
    if (busy()) return false;
    *this = YlgrSos();
    return true;
  }

  void addTarget(const uint8_t* key) {
    if (_total < MaxTargets) memcpy(_targets[_total++].key, key, PUB_KEY_SIZE);
  }

  // Return true only if Turbo needs to be enabled at runtime.
  bool begin(uint32_t now, bool channelQueued, bool turboEnabled) {
    _channel = channelQueued;
    _active = _total != 0;
    _draining = _active || _channel;
    _forced = _draining && !turboEnabled;
    _start = now;
    return _forced;
  }

  template<class Send>
  int sendRound(uint32_t now, Send send) {
    if (!_active || _round >= MaxRounds || (_round && now - _last < RoundMs)) return 0;
    int queued = 0;
    for (uint8_t i = 0; i < _total; ++i) {
      Target& t = _targets[i];
      if (t.acked) continue;
      uint32_t ack = 0;
      if (send(t.key, _round, ack)) {
        t.acks[_round] = ack;
        _direct = true;
        ++queued;
      }
    }
    _last = now;
    ++_round;
    return queued;
  }

  bool takeAck(uint32_t ack, uint32_t now) {
    if (!_active || !ack || (_round == MaxRounds && now - _last >= RoundMs)) return false;
    Target* match = nullptr;
    for (uint8_t i = 0; i < _total; ++i) {
      Target& t = _targets[i];
      for (uint8_t r = 0; r < _round; ++r) {
        if (t.acks[r] != ack) continue;
        if (match && match != &t) return false;  // ambiguous across recipients
        match = &t;
      }
    }
    if (!match || match->acked) return false;
    match->acked = true;
    _active = ++_acked < _total;
    return true;
  }

  bool finishIfExpired(uint32_t now) {
    if (!_active || _round != MaxRounds || now - _last < RoundMs) return false;
    _active = false;
    return true;
  }

  // A user who switched to Turbo in the meantime keeps that choice.
  bool restoreEco(uint32_t now, bool idle, bool turboEnabled) {
    if (!_draining || ((_active || !idle) && now - _start < TurboMs)) return false;
    _draining = false;
    const bool restore = _forced && !turboEnabled;
    _forced = false;
    return restore;
  }

private:
  struct Target {
    uint8_t key[PUB_KEY_SIZE];
    uint32_t acks[MaxRounds];
    bool acked;
  };
  Target _targets[MaxTargets] = {};
  uint32_t _start = 0, _last = 0;
  uint8_t _total = 0, _acked = 0, _round = 0;
  bool _active = false, _draining = false, _forced = false, _channel = false, _direct = false;
};
