#pragma once

#include <stddef.h>
#include <string.h>

namespace YlgrSetup {

// Keep existing owner settings, including older short values. A truncated
// field or the upstream factory value must never enable remote access.
template <size_t N>
inline const char* configured(const char (&value)[N]) {
  if (!value[0] || !memchr(value, 0, N) || strcmp(value, "password") == 0) return nullptr;
  for (const char* p = value; *p; ++p) {
    if (static_cast<unsigned char>(*p) > ' ') return value;
  }
  return nullptr;
}

template <typename FileType, size_t N>
inline void readField(FileType& file, char (&value)[N]) {
  if (file.read(reinterpret_cast<unsigned char*>(value), N) != N || !configured(value)) {
    memset(value, 0, N);
  }
}

template <size_t N>
inline bool allowPeer(const char (&admin)[N], const char (&guest)[N], bool isGuest) {
  return configured(admin) && (!isGuest || configured(guest));
}

// New settings must fit both the 16-byte legacy fields and the radio CLI.
// Never silently truncate a longer password or echo it in a reply.
template <size_t N>
inline bool replace(char (&field)[N], const char* value, const char (&other)[N], bool guest = false) {
  if (guest && (!value[0] || strcmp(value, "off") == 0)) {
    memset(field, 0, N);
    return true;
  }
  const size_t len = strlen(value);
  if (len < 8 || len >= N || strcmp(value, "password") == 0) return false;
  if (configured(other) && strcmp(value, other) == 0) return false;
  for (size_t i = 0; i < len; ++i) {
    if (value[i] < '!' || value[i] > '~') return false;
  }
  memset(field, 0, N);
  memcpy(field, value, len);
  return true;
}

}  // namespace YlgrSetup
