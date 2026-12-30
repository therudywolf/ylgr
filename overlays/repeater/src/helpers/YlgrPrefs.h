#pragma once

#include "YlgrSetup.h"
#include <stdint.h>
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  #include "YlgrCommand.h"
  #include "YlgrPower.h"
#endif

namespace YlgrPrefs {

constexpr size_t commonSize = 299;

#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
// The ESP32 record is little-endian and several fields are unaligned.
// Validate the original bytes before selecting a copy or changing live prefs.
template <typename T>
inline T commonValue(const uint8_t* src) {
  T value;
  memcpy(&value, src, sizeof(value));
  return value;
}

inline bool validCommon(const uint8_t* data, size_t size) {
  static_assert(sizeof(float) == 4 && sizeof(double) == 8, "Unexpected ESP32 field sizes");
  if (!data || size != commonSize) return false;
  // Name, admin, guest, bridge and owner. An empty field is valid on first boot.
  if (!memchr(data + 4, 0, 32) || !memchr(data + 56, 0, 16) ||
      !memchr(data + 88, 0, 16) || !memchr(data + 136, 0, 16) ||
      !memchr(data + 170, 0, 120)) return false;
  const auto inRange = [](double x, double low, double high) {
    return x >= low && x <= high;
  };
  // The CLI accepts duty cycles down to 1% (airtime factor 99).
  return inRange(commonValue<float>(data), 0, 99) &&
         inRange(commonValue<double>(data + 40), -90, 90) &&
         inRange(commonValue<double>(data + 48), -180, 180) &&
         inRange(commonValue<float>(data + 72), 150, 960) &&
         inRange(commonValue<int8_t>(data + 76), YlgrPower::kMin, YlgrPower::kMax) &&
         data[77] <= 1 && data[78] <= 120 &&
         inRange(commonValue<float>(data + 80), 0, 20) &&
         inRange(commonValue<float>(data + 84), 0, 2) &&
         inRange(commonValue<float>(data + 104), 0, 2) &&
         inRange(data[112], 5, 12) && inRange(data[113], 5, 8) &&
         data[114] <= 1 && data[115] <= 1 &&
         YlgrCommand::sx1262Bandwidth(commonValue<float>(data + 116)) &&
         data[121] <= 2 && data[122] <= 3 && data[124] <= 64 && data[125] <= 168 &&
         data[127] <= 1 && commonValue<uint16_t>(data + 128) <= 10000 &&
         data[130] <= 1 && data[135] <= 14 && data[152] <= 1 &&
         data[156] <= 1 && data[161] <= 2 && inRange(commonValue<float>(data + 166), 0, 10) &&
         data[291] <= 1 && data[292] <= 2 && commonValue<uint16_t>(data + 293) <= 600 &&
         data[295] <= 64 && data[296] <= 64 && data[297] <= 1 && data[298] <= 1;
}
#endif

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
  uint8_t bytes[commonSize];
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
#if defined(YLGR_HUB_STORAGE) && YLGR_HUB_STORAGE
  template <typename Reader>
  bool loadCommon(Reader reader) {
    size_t n = 0;
    cursor = used = 0;
    valid = reader(bytes, sizeof(bytes), n) && validCommon(bytes, n);
    if (valid) used = n;
    return valid;
  }

  template <typename Writer>
  bool saveCommon(Writer writer) const {
    return valid && validCommon(bytes, used) && writer(bytes, used);
  }
#endif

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
