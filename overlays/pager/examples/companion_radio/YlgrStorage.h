#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace ylgr {
namespace storage {

enum class Fault { None, Mount, Identity, Settings, Contacts, Channels, Empty, Write };
inline const char* label(Fault f) {
  switch (f) {
    case Fault::Mount: return "SPIFFS";
    case Fault::Identity: return "KEY";
    case Fault::Settings: return "PREFS";
    case Fault::Contacts: return "CONTACTS";
    case Fault::Channels: return "CHANNELS";
    case Fault::Empty: return "EMPTY";
    case Fault::Write: return "WRITE";
    default: return "OK";
  }
}

// A failed mount is never evidence that this is a new board.
template<class FS>
bool mount(FS& fs) {
  return fs.begin(false) || fs.begin(false);
}

// Require a release, a deliberate hold and another release. A button held
// during boot or a stuck input cannot authorize a new identity.
struct Consent {
  bool armed = false, down = false;
  uint32_t start = 0;
  bool update(bool pressed, uint32_t now) {
    if (!pressed) {
      bool confirmed = down && now - start >= 5000U;
      down = false;
      armed = true;
      return confirmed;
    }
    if (armed && !down) { down = true; start = now; }
    return false;
  }
};

constexpr const char* Primary = "/identity/_main.id";
constexpr const char* Mirror = "/identity/_main.bak";
constexpr const char* Previous = "/identity/_main.old";
constexpr const char* Stage = "/identity/_main.tmp";
constexpr size_t KeyBytes = 96;

// Keep the legacy stream order (public first). The in-memory identity API
// uses the opposite order. Never print or return serialized keys to a host.
struct Key {
  uint8_t bytes[KeyBytes + 4] = {};
  ~Key() { volatile uint8_t* p = bytes; for (size_t i = 0; i < sizeof(bytes); ++i) p[i] = 0; }
  void seal() {
    uint32_t crc = 0xffffffffU;
    for (size_t i = 0; i < KeyBytes; ++i) {
      crc ^= bytes[i];
      for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320U : 0U);
    }
    crc = ~crc;
    memcpy(bytes + KeyBytes, &crc, 4);
  }
  template<class Identity>
  bool encode(Identity& id) {
    memcpy(bytes, id.pub_key, 32);
    if (id.writeTo(bytes + 32, 64) != 64) return false;
    seal();
    return true;
  }
  template<class Identity>
  bool decode(Identity& id) const {
    // Use MeshCore's own import checks and derive the public half again.
    if (!Identity::validatePrivateKey(bytes + 32)) return false;
    id.readFrom(bytes + 32, 64);
    return memcmp(id.pub_key, bytes, 32) == 0;
  }
};

template<class FS>
bool readKey(FS& fs, const char* path, Key& key, bool sealed = false) {
  auto file = fs.open(path, "r");
  if (!file) return false;
  const size_t n = sealed ? sizeof(key.bytes) : KeyBytes;
  bool ok = file.size() == n && file.read(key.bytes, n) == n;
  file.close();
  if (!ok) return false;
  uint8_t stored[4];
  memcpy(stored, key.bytes + KeyBytes, 4);
  key.seal();
  return !sealed || !memcmp(stored, key.bytes + KeyBytes, 4);
}

enum class Source { Invalid, Main, Reserve, Interrupted };
template<class FS, class Identity>
Source load(FS& fs, Identity& id) {
  Key main, mirror;
  const bool have = readKey(fs, Primary, main);
  const bool saved = readKey(fs, Mirror, mirror, true);
  if (have && main.decode(id)) {
    // Two different valid identities need human review, never guess.
    if (saved && memcmp(main.bytes, mirror.bytes, KeyBytes)) return Source::Invalid;
    return Source::Main;
  }
  if (saved && mirror.decode(id)) return Source::Reserve;
  // Only an interrupted rename may use .old. Never promote uncommitted .tmp.
  if (!have && !fs.exists(Primary) && fs.exists(Stage) &&
      readKey(fs, Previous, main) && main.decode(id)) return Source::Interrupted;
  return Source::Invalid;
}

template<class FS>
bool stage(FS& fs, const Key& key, bool sealed) {
  const size_t n = sealed ? sizeof(key.bytes) : KeyBytes;
  auto file = fs.open(Stage, "w", true);
  if (!file) return false;
  bool ok = file.write(key.bytes, n) == n;
  file.close();
  Key check;
  return ok && readKey(fs, Stage, check, sealed) && !memcmp(key.bytes, check.bytes, n);
}

// A mirror stays in the same private partition. Back up only after all
// mandatory files passed validation. A normal reboot makes no new writes.
template<class FS, class Identity>
bool ensureMirror(FS& fs, Identity& id) {
  Key main, check;
  if (!main.encode(id) || !readKey(fs, Primary, check) ||
      memcmp(main.bytes, check.bytes, KeyBytes)) return false;
  if (fs.exists(Mirror)) return readKey(fs, Mirror, check, true) &&
      !memcmp(main.bytes, check.bytes, KeyBytes);
  if (fs.exists(Previous) || fs.exists(Stage)) return false;
  if (stage(fs, main, true) && fs.rename(Stage, Mirror)) return true;
  fs.remove(Stage);
  return false;
}

// A deliberate import or a confirmed first start is the only writer.
// Remove an obsolete mirror only while the matching primary is intact.
template<class FS, class Identity>
bool store(FS& fs, Identity& id, bool fresh) {
  Key next, verify;
  Identity test;
  if (!next.encode(id) || !next.decode(test)) return false;
  if (fresh) {
    if (fs.exists(Primary) || fs.exists(Mirror) || fs.exists(Previous) || fs.exists(Stage))
      return false;
  } else {
    if (load(fs, test) != Source::Main || fs.exists(Previous)) return false;
  }
  if (!stage(fs, next, false)) {
    fs.remove(Stage);
    return false;
  }
  if (!fresh) {
    if ((fs.exists(Mirror) && !fs.remove(Mirror)) || !fs.rename(Primary, Previous)) {
      fs.remove(Stage);
      return false;
    }
  }
  if (!fs.rename(Stage, Primary)) {
    if (!fresh && !fs.exists(Primary) && fs.rename(Previous, Primary)) fs.remove(Stage);
    return false;
  }
  if (!readKey(fs, Primary, verify) || memcmp(next.bytes, verify.bytes, KeyBytes)) {
    if (!fresh && fs.rename(Primary, Stage)) fs.rename(Previous, Primary);
    return false;
  }
  if (!fresh) fs.remove(Previous);
  return true;
}
}  // namespace storage
}  // namespace ylgr
