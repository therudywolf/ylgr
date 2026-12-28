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
  // A new name is committed only by the last rename. A leftover temporary
  // file must never take precedence over either known good copy.
  if (!fs.exists(Live) && fs.exists(Backup) && !fs.rename(Backup, Live)) return Backup;
  return Live;
}

template<class Storage>
bool replace(Storage& fs, const uint8_t* bytes, size_t count) {
  if (!count || !bytes) return false;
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
  if (ok && fs.exists(Live)) {
    if (fs.exists(Backup)) ok = fs.remove(Backup);
    if (ok) ok = fs.rename(Live, Backup);
  }
  if (ok && fs.rename(Pending, Live)) {
    if (fs.exists(Backup)) fs.remove(Backup);
    return true;
  }
  recover(fs);
  fs.remove(Pending);
  return false;
}
}  // namespace settings
}  // namespace ylgr
