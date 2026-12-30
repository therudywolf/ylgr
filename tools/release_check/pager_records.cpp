// C++11, -I MeshCore/examples/companion_radio. All fixtures and files are in RAM.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdint.h>
#include <string>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "FAIL pager_records:%d: %s\n", __LINE__, #expr); std::exit(1); \
} } while (false)

#define MAX_CONTACTS 350
#define MAX_ANON_CONTACTS 8
#define MAX_GROUP_CHANNELS 40
#define ADV_TYPE_NONE 0
#define OUT_PATH_UNKNOWN 0xff

namespace mesh {
struct Packet {
  static bool isValidPathLen(uint8_t n) {
    return n < 192 && (n & 63) * ((n >> 6) + 1) <= 64;
  }
};
struct Identity {
  uint8_t pub_key[32];
  Identity() : pub_key{} {}
  explicit Identity(const uint8_t* key) { std::memcpy(pub_key, key, sizeof(pub_key)); }
};
struct GroupChannel { uint8_t hash[1], secret[32]; };
}
struct ContactInfo {
  mesh::Identity id;
  char name[32];
  uint8_t type, flags, out_path_len;
  bool shared_secret_valid;
  uint8_t out_path[64];
  uint32_t last_advert_timestamp, lastmod;
  int32_t gps_lat, gps_lon;
  uint32_t sync_since;
};
struct ChannelDetails { mesh::GroupChannel channel; char name[32]; };
struct DataStoreHost {
  std::vector<ContactInfo> contacts;
  std::vector<ChannelDetails> channels;
  int rejectAt = -1;
  bool getContactForSave(uint32_t i, ContactInfo& c) {
    if (i >= contacts.size()) return false;
    c = contacts.at(i);
    return true;
  }
  bool getChannelForSave(uint8_t i, ChannelDetails& ch) {
    if (i >= channels.size()) return false;
    ch = channels.at(i);
    return true;
  }
  bool onContactLoaded(const ContactInfo& c) {
    contacts.push_back(c);
    return int(contacts.size()) - 1 != rejectAt;
  }
  bool onChannelLoaded(uint8_t i, const ChannelDetails& ch) {
    CHECK(i == channels.size());
    channels.push_back(ch);
    return i != rejectAt;
  }
};

#include "YlgrRecords.h"

namespace {
using namespace ylgr::records;
using Bytes = std::vector<uint8_t>;
const std::string C = "/contacts3", H = "/channels2";
const std::string tmp = ".tmp", old = ".old", prev = ".prev";

// Model one open handle, non-overwriting rename, and cuts after each mutation.
struct Storage {
  struct Cut {};
  enum Fault { None, Full, ShortWrite, BadWrite, Truncated, Extended, Move, Install,
               Rollback, Cleanup, BadInstall, DenyVerify };
  Fault fault = None;
  int cut = 0, failRead = 0, reads = 0, writes = 0;
  bool opened = false;
  std::map<std::string, Bytes> files;
  void mutate() { if (cut > 0 && !--cut) throw Cut{}; }
  bool exists(const std::string& path) const { return files.count(path) != 0; }
  bool remove(const std::string& path) {
    CHECK(!opened);
    if (fault == Cleanup && path.find(old) != std::string::npos) return false;
    if (!files.erase(path)) return false;
    mutate();
    return true;
  }
  bool rename(const std::string& from, const std::string& to) {
    CHECK(!opened);
    if (!exists(from) || exists(to)) return false;
    const bool stage = from.find(tmp) != std::string::npos;
    if ((fault == Move && (from == H || from == C)) ||
        (fault == Install && stage) || (fault == Rollback && (to == H || to == C))) return false;
    files[to] = files.at(from);
    files.erase(from);
    if (fault == BadInstall && stage) files.at(to).back() ^= 1;
    mutate();
    return true;
  }
  struct File {
    Storage* fs;
    Bytes* bytes;
    size_t cursor;
    bool writable;
    explicit operator bool() const { return bytes != nullptr; }
    size_t size() const { return bytes->size(); }
    size_t read(uint8_t* out, size_t count) {
      CHECK(!writable && cursor <= size());
      count = std::min(count, size() - cursor);
      if (++fs->reads == fs->failRead && count) --count;
      std::memcpy(out, bytes->data() + cursor, count);
      cursor += count;
      return count;
    }
    size_t write(const uint8_t* input, size_t count) {
      CHECK(writable && count);
      if (++fs->writes == 2 && fs->fault == ShortWrite) --count;
      bytes->insert(bytes->end(), input, input + count);
      if (fs->fault == BadWrite) bytes->back() ^= 1;
      fs->mutate();
      return count;
    }
    void close() {
      CHECK(fs->opened);
      if (writable && fs->fault == Truncated && size()) bytes->pop_back();
      if (writable && fs->fault == Extended) bytes->push_back(0);
      fs->opened = false;
    }
  };
  File open(const std::string& path, const char* mode, bool) {
    CHECK(!opened);
    const bool write = mode[0] == 'w';
    if (write ? fault == Full : (!exists(path) ||
        (fault == DenyVerify && path.find(tmp) != std::string::npos)))
      return {this, nullptr, 0, write};
    opened = true;
    if (write) { files[path].clear(); mutate(); }
    return {this, &files.at(path), 0, write};
  }
};

ChannelDetails channel(uint8_t tag) {
  ChannelDetails ch{};
  ch.name[0] = static_cast<char>(tag);
  ch.name[3] = 'x';  // stale byte after NUL
  for (size_t i = 0; i < 32; ++i) ch.channel.secret[i] = tag + i;
  return ch;
}
ContactInfo contact(int i) {
  ContactInfo c{};
  c.id.pub_key[0] = uint8_t(i);
  c.id.pub_key[31] = uint8_t(i / 256 + 1);
  c.name[0] = 'A';
  c.type = 2;
  c.flags = 3;
  c.sync_since = 0x11223344;
  c.out_path_len = 0x60;  // 32 two-byte hops
  c.last_advert_timestamp = 0x1234;
  c.out_path[63] = 9;
  c.lastmod = 7;
  c.gps_lat = -12;
  c.gps_lon = 34;
  c.shared_secret_valid = true;
  return c;
}
bool includeContact(const ContactInfo& c) { return c.type != ADV_TYPE_NONE; }
Bytes legacyChannel(uint8_t tag) {
  Bytes bytes(68);
  bytes[4] = tag;
  for (size_t i = 0; i < 32; ++i) bytes[36 + i] = tag + i;
  return bytes;
}

void compatibility() {
  Storage fs;
  DataStoreHost source, loaded;
  CHECK(loadChannels(fs, &loaded) == Result::Missing && loadContacts(fs, &loaded) == Result::Missing);
  source.contacts.resize(MAX_ANON_CONTACTS);
  for (int i = 0; i < MAX_CONTACTS; ++i) source.contacts.push_back(contact(i));
  source.contacts.back().out_path_len = OUT_PATH_UNKNOWN;
  CHECK(saveContacts(fs, &source, includeContact));
  const Bytes before = fs.files.at(C);
  CHECK(before.size() == 152 * MAX_CONTACTS);
  CHECK(before[31] == 1 && before[32] == 'A' && before[64] == 2 && before[65] == 3 &&
        before[66] == 0 && before[67] == 0x44 && before[70] == 0x11 && before[71] == 0x60 &&
        before[72] == 0x34 && before[139] == 9 && before[140] == 7 &&
        before[144] == 244 && before[147] == 255 && before[148] == 34);
  CHECK(loadContacts(fs, &loaded) == Result::Live && loaded.contacts.size() == MAX_CONTACTS);
  const ContactInfo& last = loaded.contacts.back();
  CHECK(last.id.pub_key[31] == 2 && last.out_path_len == OUT_PATH_UNKNOWN &&
        last.sync_since == 0x11223344 && last.last_advert_timestamp == 0x1234 &&
        last.lastmod == 7 && last.gps_lat == -12 && last.gps_lon == 34 &&
        last.out_path[63] == 9 && !last.shared_secret_valid);
  source.contacts.push_back(contact(400));
  CHECK(!saveContacts(fs, &source, includeContact) && fs.files.at(C) == before);
  source.contacts.resize(MAX_ANON_CONTACTS);
  CHECK(saveContacts(fs, &source, includeContact) && fs.files.at(C).empty());
  DataStoreHost empty;
  CHECK(loadContacts(fs, &empty) == Result::Live && empty.contacts.empty());

  source.channels.resize(MAX_GROUP_CHANNELS);
  source.channels.back() = channel('A');
  CHECK(saveChannels(fs, &source));
  Bytes expected(68 * (MAX_GROUP_CHANNELS - 1));
  const auto tail = legacyChannel('A');
  expected.insert(expected.end(), tail.begin(), tail.end());
  CHECK(fs.files.at(H) == expected);
  CHECK(loadChannels(fs, &loaded) == Result::Live && loaded.channels.size() == MAX_GROUP_CHANNELS);
  CHECK(loaded.channels.back().channel.secret[31] == 'A' + 31);
  source.channels.push_back(channel('B'));
  CHECK(!saveChannels(fs, &source) && fs.files.at(H) == expected);
  source.channels.pop_back();
  source.channels.back().name[0] = 0;
  CHECK(saveChannels(fs, &source));
  DataStoreHost unnamed;
  CHECK(loadChannels(fs, &unnamed) == Result::Live && unnamed.channels.back().name[0] == 0 &&
        unnamed.channels.back().channel.secret[31] == 'A' + 31);
  source.channels.back() = ChannelDetails{};
  CHECK(saveChannels(fs, &source) && fs.files.at(H) == Bytes(expected.size()));
  CHECK(fs.files.size() == 2 && !fs.opened);
  CHECK(!saveChannels(fs, &empty) && fs.files.at(H) == Bytes(expected.size()));
  std::puts("PASS pager records: legacy offsets, capacity, filtering and slot deletion");
}

void malformed() {
  Storage fs;
  DataStoreHost host;
  host.contacts.push_back(contact(1));
  CHECK(saveContacts(fs, &host, nullptr));
  const Bytes good = fs.files.at(C);
  fs.files[C + old] = good;
  fs.files[H + old] = legacyChannel('A');
  for (int i = 1; i < 152; ++i) {
    fs.files[C] = good;
    fs.files[C].resize(good.size() + i);
    DataStoreHost target;
    CHECK(loadContacts(fs, &target) == Result::Backup && target.contacts.size() == 1);
  }
  for (int i = 0; i < 68; ++i) {
    fs.files[H] = i ? legacyChannel('B') : Bytes{};
    if (i) fs.files[H].resize(68 + i);
    DataStoreHost target;
    CHECK(loadChannels(fs, &target) == Result::Backup && target.channels.size() == 1 &&
          target.channels[0].name[0] == 'A');
  }
  for (int offset : {0, 32, 64, 71}) {
    Bytes bad = good;
    if (offset == 0) std::fill_n(bad.begin(), 32, 0);
    if (offset == 32) std::fill_n(bad.begin() + 32, 32, '!');
    if (offset == 64) bad[64] = ADV_TYPE_NONE;
    if (offset == 71) bad[71] = 0x61;  // path longer than 64 bytes
    fs.files[C] = good;
    fs.files[C].insert(fs.files[C].end(), bad.begin(), bad.end());
    DataStoreHost target;
    CHECK(loadContacts(fs, &target) == Result::Backup && target.contacts.size() == 1);
  }
  fs.files[C] = Bytes(152 * (MAX_CONTACTS + 1));
  fs.files[H] = Bytes(68 * (MAX_GROUP_CHANNELS + 1));
  DataStoreHost target;
  CHECK(loadContacts(fs, &target) == Result::Backup && target.contacts.size() == 1);
  CHECK(loadChannels(fs, &target) == Result::Backup && target.channels.size() == 1);
  fs.files.clear();
  fs.files[H] = Bytes(68, 'X');  // no terminator
  const auto damaged = fs.files;
  CHECK(loadChannels(fs, &target) == Result::Invalid && !saveChannels(fs, &target));
  CHECK(fs.files == damaged);
  fs.files.clear();
  fs.files[H + tmp] = legacyChannel('A');
  CHECK(loadChannels(fs, &target) == Result::Invalid && !saveChannels(fs, &target));
  CHECK(fs.files.size() == 1 && fs.exists(H + tmp));
  std::puts("PASS pager records: malformed tails, unsafe fields and orphaned staging files");
}

void partialDelivery() {
  for (int failure = 1; failure <= 5; ++failure) {
    Storage fs;
    fs.files[H] = legacyChannel('A');
    const auto next = legacyChannel('B');
    fs.files[H].insert(fs.files[H].end(), next.begin(), next.end());
    fs.files[H + old] = legacyChannel('C');
    const auto before = fs.files;
    DataStoreHost target;
    if (failure == 5) target.rejectAt = 0;
    else fs.failRead = failure;
    const auto result = loadChannels(fs, &target);
    CHECK(!fs.opened && fs.files == before && target.channels.size() == 1);
    if (failure < 4) CHECK(result == Result::Backup && target.channels[0].name[0] == 'C');
    else CHECK(result == Result::Invalid && target.channels[0].name[0] == 'A');
  }
  std::puts("PASS pager records: no backup mixing after a callback or late short read");
}

void writeFailures() {
  DataStoreHost next;
  next.channels = {channel('B'), channel('C')};
  const Bytes good = legacyChannel('A');
  for (auto fault : {Storage::Full, Storage::ShortWrite, Storage::BadWrite, Storage::Truncated,
                     Storage::Extended, Storage::Move, Storage::Install, Storage::Rollback,
                     Storage::BadInstall, Storage::DenyVerify, Storage::Cleanup}) {
    Storage fs;
    fs.files[H] = good;
    fs.fault = fault;
    CHECK(!saveChannels(fs, &next) && !fs.opened && !fs.exists(H + tmp));
    CHECK(fs.files.at((fault == Storage::Rollback || fault == Storage::Cleanup) ? H + old : H) == good);
    fs.fault = Storage::None;
    DataStoreHost target;
    CHECK(loadChannels(fs, &target) == (fault == Storage::Rollback ? Result::Backup : Result::Live));
    CHECK(target.channels[0].name[0] == (fault == Storage::Cleanup ? 'B' : 'A'));
    CHECK(saveChannels(fs, &next) && fs.files.size() == 1 && fs.exists(H));
  }
  for (int shortAt = 1; shortAt <= 5; ++shortAt) {
    Storage fs;
    fs.files[H] = good;
    fs.failRead = shortAt;  // previous, both staged rows, both installed rows
    CHECK(!saveChannels(fs, &next) && fs.files.at(H) == good && fs.files.size() == 1);
  }
  Storage damaged;
  damaged.files[H] = Bytes(3);
  damaged.files[H + old] = good;
  damaged.fault = Storage::Rollback;
  CHECK(!saveChannels(damaged, &next) && damaged.files.at(H + old) == good);
  DataStoreHost target;
  CHECK(loadChannels(damaged, &target) == Result::Backup && target.channels[0].name[0] == 'A');
  damaged.fault = Storage::None;
  CHECK(saveChannels(damaged, &next) && damaged.files.size() == 1);
  std::puts("PASS pager records: short I/O, corrupt writes, rename, rollback and cleanup failures");
}

void cuts() {
  DataStoreHost next;
  next.channels = {channel('B')};
  for (int state = 0; state < 4; ++state) {
    for (int step = 1; step <= 12; ++step) {
      Storage fs;
      fs.files[H] = state == 1 ? Bytes(1) : legacyChannel('A');
      if (state) fs.files[H + old] = legacyChannel(state == 1 ? 'A' : 'Z');
      if (state == 3) fs.files[H + prev] = legacyChannel('Y');
      fs.cut = step;
      try {
        CHECK(saveChannels(fs, &next) && fs.files.size() == 1);
        break;
      } catch (const Storage::Cut&) {}
      Storage reboot;
      reboot.files = fs.files;
      DataStoreHost loaded;
      const auto result = loadChannels(reboot, &loaded);
      CHECK(result == Result::Live || result == Result::Backup);
      CHECK(loaded.channels.size() == 1);
      const bool committed = reboot.exists(H) && reboot.files.at(H) == legacyChannel('B');
      CHECK(loaded.channels[0].name[0] == (committed ? 'B' : 'A'));
      CHECK(saveChannels(reboot, &next) && reboot.files.size() == 1 &&
            reboot.files.at(H) == legacyChannel('B'));
    }
  }
  std::puts("PASS pager records: reboot at every mutation, latest valid generation and retry");
}
}  // namespace

int main() {
  compatibility();
  malformed();
  partialDelivery();
  writeFailures();
  cuts();
  std::puts("LIMIT in-memory filesystem and synthetic host, no physical flash exercised");
}
