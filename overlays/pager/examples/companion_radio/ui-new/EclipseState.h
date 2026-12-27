#pragma once

#include <stdint.h>
#include "EclipseMotion.h"

namespace eclipse {

// A new event replaces a running reaction. Never replay a hidden event on wake.
class Reaction {
  bool active = false;
  uint32_t started = 0;
public:
  void cancel() { active = false; }
  bool begin(uint32_t now, bool onHome, bool displayOn, bool priorityAlert) {
    active = onHome && displayOn && !priorityAlert;
    started = now;
    return active;
  }
  uint32_t elapsed(uint32_t now) {
    // A one-second hold begun on the last visible read hint must still
    // enter the archive if the phone drained the companion queue meanwhile.
    if (!readIntent(now)) cancel();
    return active && now - started < 3760u ? now - started : UINT32_MAX;
  }
  bool readIntent(uint32_t now) const {
    return active && now - started < 4000u;
  }
};

// Rolling 60 one-second bins. Sample the driver's counter without polling the
// radio or waking the screen. A gap during light sleep costs at most 60 steps.
class Activity {
  uint32_t previous = 0, last = 0, bucketStart = 0, sum = 0;
  uint16_t bins[60] = {};
  uint8_t head = 0;
  bool seen = false;
public:
  void update(uint32_t now, uint32_t received) {
    const uint32_t steps = (now - bucketStart) / 1000u;
    if (steps) {
      bucketStart += steps * 1000u;
      for (uint32_t i = 0; i < steps && i < 60; ++i) {
        head = (head + 1) % 60;
        sum -= bins[head];
        bins[head] = 0;
      }
    }
    if (received == previous) return;
    const uint32_t delta = received - previous;
    previous = received;
    if (delta > UINT16_MAX) {  // Counter reset, not a burst of packets.
      for (auto& bin : bins) bin = 0;
      sum = 0;
      seen = false;
      return;
    }
    last = now;
    seen = true;
    const uint32_t room = UINT16_MAX - bins[head];
    const uint32_t added = delta < room ? delta : room;
    bins[head] += added;
    sum += added;
  }
  uint32_t packets() const { return sum; }
  uint32_t age(uint32_t now) const { return seen ? (now - last) / 1000u : UINT32_MAX; }
};

} // namespace eclipse
