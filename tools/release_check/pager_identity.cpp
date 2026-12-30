// Check the real MeshCore stream codec against the storage guard.
// Nothing from a device, identity file or backup enters this test.
#include <Identity.h>
#include "YlgrStorage.h"
#include "../repeater_bench/stubs/PrefsFS.h"
#include <cassert>
#include <cstdio>

struct Fixture : mesh::RNG {
  uint8_t tag = 1;
  void random(uint8_t* out, size_t n) override {
    for (size_t i = 0; i < n; ++i) out[i] = tag++;
  }
};

struct MemoryStream : Stream {
  std::string bytes;
  size_t cursor = 0;
  size_t write(uint8_t b) override { bytes.push_back(char(b)); return 1; }
  size_t write(const uint8_t* p, size_t n) override {
    bytes.append(reinterpret_cast<const char*>(p), n);
    return n;
  }
  size_t readBytes(uint8_t* p, size_t n) override {
    if (cursor + n > bytes.size()) return 0;
    memcpy(p, bytes.data() + cursor, n);
    cursor += n;
    return n;
  }
};

int main() {
  using namespace ylgr::storage;
  Fixture rng;
  PrefsFS fs;
  mesh::LocalIdentity first(&rng), next(&rng), restored;
  MemoryStream old;
  assert(first.writeTo(old) && old.bytes.size() == KeyBytes);
  fs.files[Primary] = old.bytes;
  assert(load(fs, restored) == Source::Main && first.matches(restored));
  assert(ensureMirror(fs, restored));
  fs.files.erase(Primary);
  assert(load(fs, restored) == Source::Reserve);
  MemoryStream copy;
  assert(restored.writeTo(copy) && copy.bytes == old.bytes);
  fs.files[Primary] = old.bytes;
  assert(store(fs, next, false));
  MemoryStream saved;
  saved.bytes = fs.files.at(Primary);
  assert(restored.readFrom(saved) && restored.matches(next) && !restored.matches(first));
  assert(load(fs, restored) == Source::Main && restored.matches(next));
  fs.files[Primary][2] ^= 1;
  assert(load(fs, restored) == Source::Invalid);
  puts("PASS MeshCore stream format, verified key copy, fallback, import and mismatched public half");
}
