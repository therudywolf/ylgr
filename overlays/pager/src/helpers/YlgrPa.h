#pragma once

#include <stdint.h>
#include <string.h>

namespace ylgr {
// 0 and 1 retain the meaning of the saved Eco and Turbo settings.
enum class PaMode : uint8_t { Eco = 0, Turbo = 1, Normal = 2 };

inline uint8_t normalizedPa(uint8_t value) {
  return value <= static_cast<uint8_t>(PaMode::Normal) ? value : static_cast<uint8_t>(PaMode::Eco);
}

inline uint8_t nextPa(uint8_t value) {
  return value == 0 ? 2 : value == 2 ? 1 : 0;
}

inline bool paEnabled(uint8_t mode, bool boost, bool sos) {
  return sos || mode == static_cast<uint8_t>(PaMode::Turbo) ||
         (mode == static_cast<uint8_t>(PaMode::Normal) && boost);
}

inline const char* paLabel(uint8_t value) {
  switch (static_cast<PaMode>(value)) {
    case PaMode::Eco: return "eco";
    case PaMode::Normal: return "normal";
    case PaMode::Turbo: return "turbo";
  }
  return "unknown";
}

inline const char* paPreference(const char* arg) {
  if (!strcmp(arg, "on") || !strcmp(arg, "turbo")) return "1";
  if (!strcmp(arg, "off") || !strcmp(arg, "eco")) return "0";
  if (!strcmp(arg, "normal")) return "2";
  return nullptr;
}
}  // namespace ylgr
