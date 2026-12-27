#pragma once

#include <stdint.h>

namespace eclipse {
namespace detail {

struct Step {
  uint16_t until;  // Exclusive end in milliseconds since the notification.
  uint8_t pose;
};

inline Step currentStep(uint32_t elapsed) {
  // Match pose() and drawHome() in tools/pager_demo/index.html. Seek from
  // elapsed time so a delayed display refresh can skip obsolete frames.
  static constexpr Step steps[] = {
    {90, 0}, {160, 1}, {230, 2},  // C3, then reveal sender at 230 ms
    {300, 3}, {370, 4}, {440, 5},  // reveal read hint at 440 ms
    {510, 6}, {580, 7}, {650, 8}, {720, 9},
    {1170, 10},                          // C4
    {1230, 11}, {1310, 12}, {1370, 11},  // blink
    {1840, 10}, {1940, 13},              // ear twitch
    {2920, 10}, {3040, 10},              // restore home text before turning
    {3120, 9}, {3200, 8}, {3280, 7}, {3360, 6}, {3440, 5},
    {3520, 4}, {3600, 3}, {3680, 2}, {3760, 1},
  };
  for (const Step& step : steps) {
    if (elapsed < step.until) return step;
  }
  return {0, 0};  // C3, no further redraw
}

}  // namespace detail

inline uint8_t pose(uint32_t elapsed) {
  return detail::currentStep(elapsed).pose;
}

inline uint32_t nextFrame(uint32_t elapsed) {
  const uint32_t until = detail::currentStep(elapsed).until;
  return until ? until - elapsed : 0;
}

}  // namespace eclipse
