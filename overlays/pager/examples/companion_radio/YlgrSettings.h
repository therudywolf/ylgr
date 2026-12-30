#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace ylgr {
namespace settings {
constexpr const char* Live = "/prefs.json";
constexpr const char* Backup = "/prefs.old";
constexpr const char* Pending = "/prefs.tmp";

template<class Storage>
const char* recover(Storage& fs) {
  // Selecting a file must never modify the filesystem.
  return !fs.exists(Live) && fs.exists(Backup) ? Backup : Live;
}

template<class Storage>
bool replace(Storage& fs, const uint8_t* bytes, size_t count) {
  // The caller validates the current generation before rotating it.
  if (!count || !bytes || (!fs.exists(Live) && !fs.exists(Backup) && fs.exists(Pending))) return false;
  auto file = fs.open(Pending, "w", true);
  if (!file) return false;
  bool ok = file.write(bytes, count) == count;
  file.close();
  if (ok) {
    auto check = fs.open(Pending);
    ok = check && check.size() == count;
    uint8_t buf[64];
    for (size_t pos = 0; ok && pos < count; pos += sizeof(buf)) {
      const size_t n = count - pos < sizeof(buf) ? count - pos : sizeof(buf);
      ok = check.read(buf, n) == n && !memcmp(buf, bytes + pos, n);
    }
    if (check) check.close();
  }
  bool moved = false;
  if (ok && fs.exists(Live)) {
    if (fs.exists(Backup)) ok = fs.remove(Backup);
    if (ok) {
      moved = fs.rename(Live, Backup);
      ok = moved;
    }
  }
  // Keep the previous generation after commit. If rollback fails the loader
  // can still open it directly without another rename.
  if (ok && fs.rename(Pending, Live)) return true;
  if (moved && !fs.exists(Live)) fs.rename(Backup, Live);
  fs.remove(Pending);
  return false;
}
}  // namespace settings
}  // namespace ylgr
