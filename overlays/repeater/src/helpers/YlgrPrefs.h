#pragma once

#include "YlgrSetup.h"
#include <stdint.h>

namespace YlgrPrefs {

constexpr const char* primary = "/com_prefs";
constexpr const char* backup = "/com_prefs.bak";
constexpr const char* temp = "/com_prefs.tmp";
constexpr const char* legacy = "/node_prefs";

// Only the primary rename commits a verified image. A temporary file never
// participates in boot, even when it happens to contain a complete record.
template <typename FS>
const char* committed(FS& fs) {
  if (fs.exists(primary)) return primary;
  if (fs.exists(backup)) return backup;
  return fs.exists(legacy) ? legacy : nullptr;
}

// Use the original field-by-field serializer, not the padded NodePrefs struct.
// The existing reader accepts shorter legacy records with optional tail fields.
class Image {
  uint8_t bytes[299];
  size_t used = 0;
  size_t cursor = 0;
  bool valid = true;

  template <typename FS>
  bool verify(FS& fs) const {
    auto file = fs.open(temp);
    if (!file) return false;
    uint8_t check[32];
    bool ok = file.size() == used;
    for (size_t pos = 0; ok && pos < used; pos += sizeof(check)) {
      const size_t count = used - pos < sizeof(check) ? used - pos : sizeof(check);
      ok = file.read(check, count) == count && memcmp(check, bytes + pos, count) == 0;
    }
    file.close();
    return ok;
  }

public:
  void write(const uint8_t* src, size_t count) {
    if (count > sizeof(bytes) - used) {
      valid = false;
      return;
    }
    memcpy(bytes + used, src, count);
    used += count;
  }

  template <typename FS>
  bool save(FS& fs) const {
    if (!valid || used != sizeof(bytes)) return false;
    auto file = fs.open(temp, "w", true);
    if (!file) return false;
    const bool written = file.write(bytes, used) == used;
    file.close();
    if (!written || !verify(fs)) {
      fs.remove(temp);
      return false;
    }
    // Keep an orphaned backup until a successful install. SPIFFS cannot
    // atomically replace an existing destination.
    const bool hadPrimary = fs.exists(primary);
    if (hadPrimary && ((fs.exists(backup) && !fs.remove(backup)) || !fs.rename(primary, backup))) {
      fs.remove(temp);
      return false;
    }
    if (!fs.rename(temp, primary)) {
      if (hadPrimary) fs.rename(backup, primary);  // on failure, boot still reads backup
      fs.remove(temp);
      return false;
    }
    if (fs.exists(backup)) fs.remove(backup);
    if (fs.exists(legacy)) fs.remove(legacy);
    return true;
  }

  template <typename FS>
  bool load(FS& fs, const char* path) {
    auto file = fs.open(path);
    if (!file) return false;
    used = file.size();
    cursor = 0;
    // Older files may lack optional fields, but must include the admin field.
    valid = used >= 72 && used <= sizeof(bytes) && file.read(bytes, used) == used;
    file.close();
    if (!valid) used = 0;
    return valid;
  }

  int available() const { return static_cast<int>(used - cursor); }
  size_t read(uint8_t* dest, size_t count) {
    if (count > used - cursor) count = used - cursor;
    memcpy(dest, bytes + cursor, count);
    cursor += count;
    return count;
  }
};

// Never expose a proposed credential to concurrent web requests before commit.
template <typename Prefs, typename Persist>
const char* change(Prefs& current, const char* value, bool guest, Persist persist) {
  Prefs next = current;
  if (guest) {
    if (!YlgrSetup::replace(next.guest_password, value, next.password, true))
      return "Err - use off or a unique password, 8-15 printable ASCII bytes without spaces";
  } else if (!YlgrSetup::replace(next.password, value, next.guest_password)) {
    return "Err - use a unique password, 8-15 printable ASCII bytes without spaces";
  }
  if (!persist(next)) return "Err - settings not saved";
  current = next;
  return "OK";
}

}  // namespace YlgrPrefs
