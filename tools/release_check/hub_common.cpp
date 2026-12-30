// Standalone host test. Use synthetic ESP32 records and an in-memory store.
#ifndef YLGR_HUB_STORAGE
#define YLGR_HUB_STORAGE 1
#endif
#include <helpers/YlgrPrefs.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include "hub_codec.inc"

#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "FAIL hub_common:%d: %s\n", __LINE__, #expr); std::exit(1); \
} } while (false)

namespace {
using Bytes = std::array<uint8_t, 299>;
static_assert(sizeof(Bytes) == YlgrPrefs::commonSize, "legacy record changed");

template<typename T>
void put(Bytes& image, size_t offset, T value) {
  CHECK(offset + sizeof(value) <= image.size());
  std::memcpy(image.data() + offset, &value, sizeof(value));
}

Bytes sample() {
  Bytes image{};
  put(image, 0, 0.5f);
  image[4] = 'A';
  put(image, 40, -45.0);
  put(image, 48, 120.0);
  put(image, 72, 915.0f);
  put(image, 76, int8_t(-9));
  image[112] = 7;
  image[113] = 5;
  put(image, 116, 125.0f);
  image[121] = 2;
  put(image, 131, uint32_t(115200));
  put(image, 166, 2.5f);
  image[290] = 0x7d;  // reserved, not a boolean
  put(image, 293, uint16_t(600));
  image[298] = 1;
  return image;
}

struct Store {
  Bytes record = sample();
  bool readable = true;
  bool writable = true;
  unsigned writes = 0;
  size_t returned = record.size();

  bool load(YlgrPrefs::Image& file) {
    return file.loadCommon([this](uint8_t* out, size_t cap, size_t& n) {
      CHECK(cap == record.size());
      std::memcpy(out, record.data(), cap);
      n = returned;
      return readable;
    });
  }
  bool save(const YlgrPrefs::Image& file) {
    return file.saveCommon([this](const uint8_t* bytes, size_t n) {
      CHECK(n == record.size());
      ++writes;
      if (!writable) return false;
      std::memcpy(record.data(), bytes, n);
      return true;
    });
  }
};

void checkCodec() {
  Store store;
  auto& bytes = store.record;
  std::memset(bytes.data() + 56, 'A', 15);
  std::memset(bytes.data() + 88, 'B', 8);
  std::memset(bytes.data() + 170, 'q', 119);
  bytes[121] = 1;
  bytes[125] = 47;
  bytes[295] = 64;
  bytes[296] = 8;
  bytes[298] = 1;
  const auto original = bytes;
  YlgrPrefs::Image in, out;
  CHECK(store.load(in));
  NodePrefs prefs{};
  readPrefsFields(in, &prefs);
  CHECK(in.available() == 0 && prefs.path_hash_mode == 1 && prefs.cad_enabled == 1);
  CHECK(prefs.password[14] == 'A' && prefs.guest_password[7] == 'B' && prefs.owner_info[118] == 'q');
  writePrefsFields(out, &prefs);
  CHECK(store.save(out) && bytes == original);
}

void checkRecords() {
  Store store;
  YlgrPrefs::Image file;
  CHECK(store.load(file));
  Bytes actual{};
  CHECK(file.read(actual.data(), actual.size()) == actual.size());
  CHECK(actual == sample() && !file.available() && store.writes == 0);
  CHECK(!YlgrPrefs::validCommon(nullptr, 299));
  // Even a full buffer reported as a failed read must not be re-used.
  store.readable = false;
  CHECK(!store.load(file) && !file.available() && !store.save(file));
  store.readable = true;
  for (size_t n = 0; n <= 300; ++n) {
    if (n == 299) continue;
    store.returned = n;
    CHECK(!store.load(file) && !file.available() && !store.save(file));
  }
  store.returned = 299;
  for (auto field : {std::array<size_t, 2>{4, 32}, {56, 16}, {88, 16}, {136, 16}, {170, 120}}) {
    store.record = sample();
    std::memset(store.record.data() + field[0], 'z', field[1]);
    CHECK(!store.load(file) && !store.save(file));
  }
  for (int offset : {0, 72, 80, 84, 104, 116, 166}) {
    store.record = sample();
    put(store.record, offset, std::numeric_limits<float>::quiet_NaN());
    CHECK(!store.load(file) && !store.save(file));
  }
  for (int offset : {40, 48}) {
    store.record = sample();
    put(store.record, offset, std::numeric_limits<double>::infinity());
    CHECK(!store.load(file) && !store.save(file));
  }
  for (int offset : {77, 78, 112, 113, 114, 115, 121, 122, 124, 125, 127,
                     130, 135, 152, 156, 161, 291, 292, 294, 295, 296, 297, 298}) {
    store.record = sample();
    store.record[offset] = 255;
    CHECK(!store.load(file) && !store.save(file));
  }
  for (int dbm = -128; dbm < 128; ++dbm) {
    store.record = sample();
    put(store.record, 76, int8_t(dbm));
    CHECK(store.load(file) == (dbm >= -9 && dbm <= 22));
  }
  store.record = sample();
  put(store.record, 116, 65.0f);
  CHECK(!store.load(file));
  store.record = sample();
  put(store.record, 72, 961.0f);
  CHECK(!store.load(file));
  YlgrPrefs::Image partial;
  partial.write(store.record.data(), 298);
  CHECK(!store.save(partial));
  partial.write(&store.record[298], 1);
  CHECK(!store.save(partial)); // invalid frequency
  YlgrPrefs::Image overflow;
  const Bytes valid = sample();
  overflow.write(valid.data(), valid.size());
  overflow.write(valid.data(), 1);
  CHECK(!store.save(overflow) && store.writes == 0);
}

void checkChanges() {
  struct Fields { char password[16], guest_password[16]; };
  for (bool guest : {false, true}) {
    Fields current{};
    Store store;
    std::memset(current.password, 'a', 8);
    std::memset(current.guest_password, 'b', 8);
    std::memcpy(store.record.data() + 56, current.password, 16);
    std::memcpy(store.record.data() + 88, current.guest_password, 16);
    const auto original = store.record;
    const auto before = current;
    auto persist = [&](Fields& next) {
      CHECK(!std::memcmp(&before, &current, sizeof(current)));
      Bytes image = original;
      std::memcpy(image.data() + 56, next.password, 16);
      std::memcpy(image.data() + 88, next.guest_password, 16);
      YlgrPrefs::Image file;
      file.write(image.data(), 56);
      file.write(image.data() + 56, image.size() - 56);
      return store.save(file);
    };
    char value[16]{};
    std::memset(value, 'c', 15);
    store.writable = false;  // e.g. recovered copy in read-only mode
    CHECK(!std::strcmp(YlgrPrefs::change(current, value, guest, persist), "Err - settings not saved"));
    CHECK(!std::memcmp(&before, &current, sizeof(current)));
    CHECK(store.record == original && store.writes == 1);
    store.writable = true;
    CHECK(!std::strcmp(YlgrPrefs::change(current, value, guest, persist), "OK"));
    Bytes expected = original;
    std::memcpy(expected.data() + (guest ? 88 : 56), value, 16);
    CHECK(store.record == expected && store.writes == 2);
    CHECK(!std::memcmp(current.password, expected.data() + 56, 16));
    CHECK(!std::memcmp(current.guest_password, expected.data() + 88, 16));
    YlgrPrefs::Image reboot;
    CHECK(store.load(reboot) && store.writes == 2);
    Bytes reloaded{};
    CHECK(reboot.read(reloaded.data(), reloaded.size()) == reloaded.size());
    CHECK(reloaded == expected);
  }
}
}  // namespace

int main() {
  checkCodec();
  checkRecords();
  checkChanges();
  std::puts("PASS hub common: 299-byte records, malformed fields, I/O errors, credential rollback");
}
