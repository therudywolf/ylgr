// Host regression for the pager persistence path. All records are synthetic.
#include "NodePrefs.h"
#include "../repeater_bench/stubs/PrefsFS.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(test) do { if (!(test)) { \
  std::fprintf(stderr, "FAIL pager_prefs:%d: %s\n", __LINE__, #test); std::exit(1); \
} } while (false)

// Keep the real serializers. The native Arduino mock has no numeric printers,
// and the full radio CLI is board-specific.
namespace ylgr { namespace prefs { namespace detail {
class Stream : public ::Stream {
public:
  using ::Stream::print;
  size_t print(unsigned int v, int = DEC) override { return integer(v); }
  size_t print(int v, int = DEC) override { return integer(v); }
  size_t print(unsigned long v, int = DEC) override { return integer(v); }
  size_t print(long v, int = DEC) override { return integer(v); }
  size_t print(double v, int digits = 2) override {
    char tmp[64];
    int n = std::snprintf(tmp, sizeof(tmp), "%.*f", digits, v);
    CHECK(n > 0 && size_t(n) < sizeof(tmp));
    return write(reinterpret_cast<const uint8_t*>(tmp), n);
  }
private:
  size_t integer(long long v) {
    std::string text = std::to_string(v);
    return write(reinterpret_cast<const uint8_t*>(text.data()), text.size());
  }
};
}}}

bool CommonRadioPrefs::setByKey(const char*, const char*) { return false; }
bool CommonRadioPrefs::getByKey(const char*, char*, size_t) { return false; }

#include "YlgrPrefs.h"

namespace {
using namespace ylgr::settings;
using ylgr::prefs::Result;
using ylgr::prefs::LegacyPath;
using ylgr::prefs::load;
using ylgr::prefs::save;

struct TestFS : PrefsFS {
  const char* unreadable = "";
  const char* immovable = "";
  bool noRollback = false;
  bool noRotation = false;
  Handle open(const char* path, const char* mode = "r", bool create = false) {
    if (*mode == 'r' && !std::strcmp(path, unreadable)) return {this, nullptr};
    return PrefsFS::open(path, mode, create);
  }
  bool rename(const char* from, const char* to) {
    if (!std::strcmp(from, immovable) || (noRollback && !std::strcmp(from, Backup))) return false;
    return PrefsFS::rename(from, to);
  }
  bool remove(const char* path) {
    if (noRotation && !std::strcmp(path, Backup)) return false;
    return PrefsFS::remove(path);
  }
};

void example(NodePrefs& p, const char* name) {
  std::strcpy(p.node_name, name);
  p.freq = 915;
  p.bw = 125;
  p.sf = 9;
  p.cr = 6;
  p.tx_power_dbm = -3;
  p.gps_interval = 3600;
  p.radio_fem_txgain = 2;
  p.setRepeatEn(true);
  std::strcpy(p.default_scope_name, "lab");
  p.default_scope_key[15] = 0x5a;
}

void checkRead(TestFS& fs, Result expected, const char* name) {
  const auto snapshot = fs.files;
  NodePrefs data;
  example(data, "unchanged");
  data.freq = 902;
  data.default_scope_key[15] = 0x33;
  CHECK(load(fs, data) == expected);
  CHECK(!fs.opened && fs.files == snapshot);
  CHECK(!std::strcmp(data.node_name, name));
  if (expected == Result::Invalid || expected == Result::Missing) {
    CHECK(data.freq == 902 && data.default_scope_key[15] == 0x33);
  } else {
    CHECK(data.freq == 915 && data.default_scope_key[15] == 0x5a);
    CHECK(data.bw == 125 && data.sf == 9 && data.cr == 6 && data.tx_power_dbm == -3);
    CHECK(data.gps_interval == 3600 && data.isRepeatEn());
    data.getRadioPrefs()->setFreq(917);
    CHECK(data.freq == 917);
  }
}

std::string generation(const char* name) {
  TestFS fs;
  NodePrefs p;
  example(p, name);
  CHECK(save(fs, p));
  CHECK(!fs.opened && fs.files.size() == 1);
  checkRead(fs, Result::Live, name);
  return fs.files.at(Live);
}

void corruption(const std::string& good, const std::string& next) {
  NodePrefs replacement;
  example(replacement, "next");
  TestFS fs;
  checkRead(fs, Result::Missing, "unchanged");
  for (size_t n = 0; n < good.size(); ++n) {
    fs.files[Live] = good.substr(0, n);
    checkRead(fs, Result::Invalid, "unchanged");
  }
  auto badKey = good;
  badKey.at(badKey.find("defs_key:\"") + std::strlen("defs_key:\"")) = 'X';
  auto embedded = good;
  embedded.at(embedded.find("old")) = 0;
  for (const std::string& damaged : {std::string("{}"), std::string(" "), std::string("{name:\"other\"}"),
                                    good + "{}", badKey, embedded, good.substr(0, good.size() - 3),
                                    std::string(4096, 'x')}) {
    fs.files = {{Live, damaged}, {Pending, next}};
    checkRead(fs, Result::Invalid, "unchanged");
    auto snapshot = fs.files;
    CHECK(!save(fs, replacement) && fs.files == snapshot);
    fs.files[Backup] = good;
    checkRead(fs, Result::Backup, "old");
    snapshot = fs.files;
    CHECK(!save(fs, replacement) && fs.files == snapshot);
  }
  fs.files = {{Live, good}, {Backup, next}};
  fs.unreadable = Live;
  checkRead(fs, Result::Backup, "next");
  const auto snapshot = fs.files;
  CHECK(!save(fs, replacement) && fs.files == snapshot);
  fs.unreadable = "";
  checkRead(fs, Result::Live, "old");
  auto previous = good;
  previous.erase(previous.find(",led_dnd:"), previous.find('}', previous.find(",led_dnd:")) - previous.find(",led_dnd:"));
  fs.files = {{Live, " \n" + previous + "\t"}};
  checkRead(fs, Result::Live, "old");
  std::puts("PASS pager rejects partial and malformed records without mutating defaults or files");
}

void transactions(const std::string& old, const std::string& next) {
  NodePrefs p;
  example(p, "next");
  for (int step = 1; step <= 3; ++step) {
    TestFS fs;
    fs.files = {{Live, old}, {Backup, next}};
    fs.cutAfter = step;
    try { save(fs, p); CHECK(false); } catch (const PrefsFS::PowerCut&) {}
    TestFS reboot;
    reboot.files = fs.files;
    checkRead(reboot, step == 2 ? Result::Backup : Result::Live, step < 3 ? "old" : "next");
    CHECK(save(reboot, p));
    checkRead(reboot, Result::Live, "next");
  }
  for (auto fault : {PrefsFS::NoSpace, PrefsFS::ShortWrite, PrefsFS::BadWrite, PrefsFS::ShortRead}) {
    TestFS fs;
    fs.files[Live] = old;
    fs.fault = fault;
    CHECK(!save(fs, p));
    fs.fault = PrefsFS::None;
    checkRead(fs, Result::Live, "old");
  }
  for (int fault = 0; fault < 5; ++fault) {
    TestFS fs;
    fs.files = {{Live, old}, {Backup, next}};
    if (fault == 0) fs.immovable = Live;
    if (fault == 1) fs.unreadable = Pending;
    if (fault == 2) fs.noRotation = true;
    if (fault >= 3) fs.immovable = Pending;
    if (fault == 4) fs.noRollback = true;
    CHECK(!save(fs, p));
    checkRead(fs, fault == 4 ? Result::Backup : Result::Live, "old");
  }
  TestFS fs;
  fs.files = {{Pending, old}};
  checkRead(fs, Result::Pending, "old");
  CHECK(save(fs, p) && fs.files.at(Backup) == old && fs.files.at(Live) == next);
  fs.files = {{Backup, old}, {Pending, next}};
  checkRead(fs, Result::Backup, "old");
  CHECK(save(fs, p) && fs.files.at(Backup) == old && fs.files.at(Live) == next);
  const auto snapshot = fs.files;
  std::memset(p.node_name, 'x', sizeof(p.node_name));
  CHECK(!save(fs, p) && fs.files == snapshot);
  std::puts("PASS pager committed generation survives power loss, short I/O, failed rotation and rollback");
}

void migration() {
  NodePrefs p;
  example(p, "next");
  std::string record(140, '\0');
  std::memcpy(&record[4], "legacy", 6);
  std::memcpy(&record[56], &p.freq, 4);
  record[60] = p.sf;
  record[61] = p.cr;
  record[62] = 1;
  std::memcpy(&record[64], &p.bw, 4);
  record[68] = p.tx_power_dbm;
  std::memcpy(&record[86], &p.gps_interval, 4);
  record[139] = 0x5a;
  TestFS fs;
  for (size_t n = 0; n < record.size(); ++n) {
    fs.files[LegacyPath] = record.substr(0, n);
    checkRead(fs, Result::Invalid, "unchanged");
    CHECK(!save(fs, p) && fs.files.size() == 1 && fs.files.at(LegacyPath).size() == n);
  }
  fs.files[LegacyPath] = record;
  checkRead(fs, Result::Legacy, "legacy");
  CHECK(save(fs, p) && fs.files.at(LegacyPath) == record);
  checkRead(fs, Result::Live, "next");
  std::puts("PASS pager binary migration keeps the source and rejects truncated records");
}
}  // namespace

int main() {
  const auto old = generation("old");
  const auto next = generation("next");
  generation("line\n\\\"{name:0}");
  TestFS upgraded;
  upgraded.files[Live] = old;
  CHECK(ylgr::prefs::ensureBackup(upgraded));
  CHECK(upgraded.files.at(Live) == old && upgraded.files.at(Backup) == old);
  upgraded.fault = PrefsFS::NoSpace;
  CHECK(ylgr::prefs::ensureBackup(upgraded));
  upgraded.fault = PrefsFS::None;
  upgraded.files[Live].resize(1);
  checkRead(upgraded, Result::Backup, "old");
  for (auto fault : {PrefsFS::NoSpace, PrefsFS::ShortWrite, PrefsFS::BadWrite, PrefsFS::ShortRead}) {
    TestFS full;
    full.files[Live] = old;
    full.fault = fault;
    CHECK(!ylgr::prefs::ensureBackup(full) && full.files.at(Live) == old && !full.exists(Backup));
  }
  std::puts("PASS pager upgrade seeds a verified settings reserve without rewriting the primary");
  corruption(old, next);
  transactions(old, next);
  migration();
}
