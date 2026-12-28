#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace YlgrCommand {

// Keep the serial line limit (158 bytes plus CR and NUL). Never dispatch
// a truncated command or treat the remainder of a bad line as a new one.
class SerialLine {
  size_t used = 0;
  bool discard = false;

public:
  char data[160] = {};
  enum Result { Pending, Complete, Rejected };

  Result push(char c) {
    if (c == '\r') {
      data[used] = 0;
      used = 0;
      const bool bad = discard;
      discard = false;
      return bad ? Rejected : Complete;
    }
    if (c == '\n' || discard) return Pending;
    if (!c || used >= sizeof(data) - 2) {
      used = 0;
      discard = true;
    } else {
      data[used++] = c;
    }
    return Pending;
  }
};

// CommonCLI splits the arguments in-place in a smaller scratch buffer.
template <size_t N>
inline bool copyArgs(char (&dest)[N], const char* src) {
  const size_t length = strlen(src);
  if (length >= N) return false;
  memcpy(dest, src, length + 1);
  return true;
}

inline const char* skipSpace(const char* p) {
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
  return p;
}

inline bool decimal(const char* arg, float low, float high, float& result) {
  arg = skipSpace(arg);
  if (*arg == '+') ++arg;
  if (*arg < '0' || *arg > '9' || (arg[0] == '0' && (arg[1] == 'x' || arg[1] == 'X'))) return false;
  char* end;
  const double value = strtod(arg, &end);
  if (!(value >= low && value <= high) || *skipSpace(end)) return false;
  result = static_cast<float>(value);
  return true;
}

inline bool frequency(const char* arg, float& result, bool sx1262) {
  return decimal(arg, 150.0f, sx1262 ? 960.0f : 2500.0f, result);
}

inline bool sx1262Bandwidth(float bw) {
  // RadioLib's ten nominal kHz values, plus more precise representations
  // of the fractional dividers (rounded to 0.01 kHz or finer).
  static const float nominal[] = {7.8f, 10.4f, 15.6f, 20.8f, 31.25f, 41.7f, 62.5f, 125, 250, 500};
  for (float value : nominal) {
    if (bw == value) return true;
  }
  static const int fractional[] = {128, 96, 64, 48, 24};
  for (int divisor : fractional) {
    const float exact = 1000.0f / divisor;
    if (bw >= exact - 0.005f && bw <= exact + 0.005f) return true;
  }
  return false;
}

// All radio integer fields are positive. Validate before narrowing to uint8_t.
inline int positiveInt(const char* arg, int low, int high) {
  char* end;
  const long value = strtol(arg, &end, 10);
  if (value < low || value > high || *skipSpace(end)) return 0;
  return static_cast<int>(value);
}

// futureMillis takes a signed interval, including the 2 s before application.
constexpr int kMaxTempMinutes = (INT32_MAX - 2000) / 60000;

inline int tempMinutes(const char* arg) {
  return positiveInt(arg, 1, kMaxTempMinutes);
}

struct RadioParams {
  float freq, bw;
  uint8_t sf, cr;
  int minutes;
};

// Split only the bounded scratch copy. A trailing empty field is harmless.
inline bool parseRadio(char* args, bool temporary, RadioParams& out, bool sx1262) {
  char* fields[5] = {args};
  const int count = temporary ? 5 : 4;
  for (int i = 1; i < count; ++i) {
    char* comma = strchr(fields[i - 1], ',');
    if (!comma) return false;
    *comma = 0;
    fields[i] = comma + 1;
  }
  char* tail = strchr(fields[count - 1], ',');
  if (tail) {
    if (*skipSpace(tail + 1)) return false;
    *tail = 0;
  }

  RadioParams p = {};
  if (!frequency(fields[0], p.freq, sx1262) || !decimal(fields[1], 7.0f, 500.0f, p.bw)) return false;
  if (sx1262 && !sx1262Bandwidth(p.bw)) return false;
  p.sf = positiveInt(fields[2], 5, 12);
  p.cr = positiveInt(fields[3], 5, 8);
  if (!p.sf || !p.cr) return false;
  if (temporary) {
    p.minutes = tempMinutes(fields[4]);
    if (!p.minutes) return false;
  }
  out = p;
  return true;
}

}  // namespace YlgrCommand
