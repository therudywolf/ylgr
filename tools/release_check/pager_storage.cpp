// Filesystem and identity codec doubles. Only synthetic bytes are used.
#include "YlgrStorage.h"
#include "../repeater_bench/stubs/PrefsFS.h"
#include <cassert>
#include <cstdio>

using namespace ylgr::storage;

struct State : PrefsFS {
  int tries = 0, succeed = 1;
  bool blockInstall = false, blockRollback = false;
  bool begin(bool format) { assert(!format); return ++tries == succeed; }
  bool rename(const char* from, const char* to) {
    if (blockInstall && !strcmp(from, Stage)) return false;
    if (blockRollback && !strcmp(from, Previous)) return false;
    return PrefsFS::rename(from, to);
  }
};

struct SyntheticIdentity {
  uint8_t pub_key[32] = {};
  uint8_t opaque[64] = {};
  explicit SyntheticIdentity(uint8_t tag = 0) {
    memset(pub_key, tag, 32);
    memset(opaque, tag + 1, 64);
  }
  static bool validatePrivateKey(const uint8_t* p) {
    return p[0] > 1 && p[0] != 255;
  }
  size_t writeTo(uint8_t* p, size_t n) {
    assert(n == 64);
    memcpy(p, opaque, n);
    return n;
  }
  void readFrom(const uint8_t* p, size_t n) {
    assert(n == 64);
    memcpy(opaque, p, n);
    memset(pub_key, p[0] - 1, 32);
  }
};

static void checkLoad(State& fs, Source expected, uint8_t tag = 0) {
  const auto stable = fs.files;
  SyntheticIdentity id;
  assert(load(fs, id) == expected && !fs.opened && stable == fs.files);
  if (expected != Source::Invalid) assert(id.pub_key[0] == tag);
}

static State legacy(SyntheticIdentity& id) {
  State fs;
  fs.files[Primary] = std::string(32, id.pub_key[0]) + std::string(64, id.opaque[0]);
  return fs;
}

int main() {
  State none;
  none.succeed = 0;
  assert(!mount(none) && none.tries == 2);
  State transient;
  transient.succeed = 2;
  assert(mount(transient) && transient.tries == 2);
  checkLoad(none, Source::Invalid);
  Consent button;
  assert(!button.update(true, 0) && !button.update(false, 6000));
  assert(!button.update(true, 6100) && !button.update(false, 11099));
  assert(!button.update(true, UINT32_MAX-4000U));
  assert(!button.update(true, 1500) && button.update(false, 1510));
  assert(!button.update(false, 1520));
  puts("PASS mount retry without formatting, stuck button, short press and clock wrap");

  SyntheticIdentity a(21), b(35);
  State fs = legacy(a);
  checkLoad(fs, Source::Main, 21);
  assert(!store(fs, b, true));
  for (size_t n = 0; n < 96; n++) {
    State truncated = fs;
    truncated.files[Primary].resize(n);
    checkLoad(truncated, Source::Invalid);
  }
  State bad = fs;
  bad.files[Primary][17] ^= 1;
  checkLoad(bad, Source::Invalid);
  bad = fs;
  bad.files[Primary].push_back('x');
  checkLoad(bad, Source::Invalid);
  bad = fs;
  bad.fault = PrefsFS::ShortRead;
  checkLoad(bad, Source::Invalid);
  assert(ensureMirror(fs, a));
  const auto stable = fs.files;
  assert(ensureMirror(fs, a) && stable == fs.files);
  checkLoad(fs, Source::Main, 21);
  State torn = fs;
  torn.files[Primary].resize(4);
  checkLoad(torn, Source::Reserve, 21);
  assert(!store(torn, b, false) && !ensureMirror(torn, a));
  torn.files.erase(Primary);
  checkLoad(torn, Source::Reserve, 21);
  for (int i = 0; i < 100; ++i) {
    State damaged = torn;
    damaged.files[Mirror][i] ^= 1;
    checkLoad(damaged, Source::Invalid);
  }
  State conflict = fs;
  conflict.files[Primary] = legacy(b).files.at(Primary);
  checkLoad(conflict, Source::Invalid);
  assert(!store(conflict, b, false));
  puts("PASS 96 truncations, wrong pair, short reads, checked mirror, 100 corruptions and conflicts");

  for (auto fault : {PrefsFS::NoSpace, PrefsFS::ShortWrite, PrefsFS::BadWrite, PrefsFS::ShortRead}) {
    State faulty = fs;
    faulty.fault = fault;
    assert(!store(faulty, b, false));
    assert(faulty.files.at(Primary) == stable.at(Primary));
  }
  for (bool rollback : {false,true}) {
    State fault = fs;
    fault.blockInstall = true;
    fault.blockRollback = rollback;
    assert(!store(fault, b, false));
    checkLoad(fault, rollback ? Source::Interrupted : Source::Main, 21);
  }
  for (int k = 1; k <= 3; ++k) {
    State cut = fs;
    cut.cutAfter = k;
    try { store(cut, b, false); assert(false); }
    catch (const State::PowerCut&) {}
    State reboot;
    reboot.files = cut.files;
    checkLoad(reboot, k == 2 ? Source::Interrupted : Source::Main, k == 3 ? 35 : 21);
  }
  State factory;
  assert(!store(factory, a, false));
  assert(store(factory, a, true));
  assert(ensureMirror(factory, a));
  assert(store(factory, b, false));
  assert(ensureMirror(factory, b));
  checkLoad(factory, Source::Main, 35);
  assert(factory.files.size() == 2);
  assert(factory.files.at(Mirror).substr(0,96) == factory.files.at(Primary));
  puts("PASS first start, key imports, failed writes, failed rollback and power cuts at every rename");
}
