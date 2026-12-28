#pragma once

#include <stdint.h>

namespace YlgrPower {

// SX1262 drive in dBm, before the external power amplifier.
constexpr int kMin = -9;
constexpr int kMax = 22;

inline int8_t fromPrefs(int8_t dbm) {
  return dbm < kMin ? kMin : dbm > kMax ? kMax : dbm;
}

inline bool parse(const char* arg, int8_t& dbm) {
  while (*arg == ' ' || *arg == '\t') ++arg;
  const bool negative = *arg == '-';
  if (negative || *arg == '+') ++arg;
  if (*arg < '0' || *arg > '9') return false;

  const int limit = negative ? -kMin : kMax;
  int value = 0;
  do {
    value = value * 10 + (*arg++ - '0');
    if (value > limit) return false;  // bound each step before the next multiply
  } while (*arg >= '0' && *arg <= '9');
  while (*arg == ' ' || *arg == '\t' || *arg == '\r' || *arg == '\n') ++arg;
  if (*arg != 0) return false;

  dbm = negative ? -value : value;
  return true;
}

}  // namespace YlgrPower
