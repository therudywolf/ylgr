#pragma once

#include "NodePrefs.h"
#include "YlgrSettings.h"
#include <math.h>
#include <memory>
#include <new>

namespace ylgr {
namespace prefs {
enum class Result : uint8_t { Missing, Live, Backup, Pending, Legacy, Invalid };
constexpr const char* LegacyPath = "/new_prefs";

namespace detail {
// A complete NodePrefs record including escaped strings, custom options and
// optional Wi-Fi fields fits in this bound. Keep the buffer off the task stack.
constexpr size_t Capacity = 2048;

class Buffer : public Stream {
  size_t cursor = 0;
public:
  std::unique_ptr<uint8_t[]> bytes{new (std::nothrow) uint8_t[Capacity]};
  size_t length = 0;
  bool complete = true;
  void rewind() { cursor = 0; }
  int available() override { return length - cursor; }
  int peek() override { return available() ? bytes[cursor] : -1; }
  int read() override { return available() ? bytes[cursor++] : -1; }
  void flush() override {}
  size_t write(uint8_t value) override { return write(&value, 1); }
  size_t write(const uint8_t* src, size_t count) override {
    if (!bytes || count > Capacity - length) {
      complete = false;
      return 0;
    }
    memcpy(bytes.get() + length, src, count);
    length += count;
    return count;
  }

  template<class Storage>
  bool fetch(Storage& fs, const char* path) {
    if (!bytes) return false;
    auto file = fs.open(path);
    if (!file) return false;
    length = file.size();
    const bool ok = length && length <= Capacity && file.read(bytes.get(), length) == length;
    file.close();
    cursor = 0;
    if (!ok) length = 0;
    return ok;
  }
};

inline bool radioValid(const NodePrefs& p) {
  return p.freq >= 150 && p.freq <= 2500 && p.bw >= 7 && p.bw <= 500 &&
         p.sf >= 5 && p.sf <= 12 && p.cr >= 5 && p.cr <= 8 &&
         isfinite(p.node_lat) && isfinite(p.node_lon) && isfinite(p.airtime_factor) &&
         isfinite(p.rx_delay_base) && isfinite(p.tx_delay_factor) && isfinite(p.direct_tx_delay_factor);
}

// ConfigSerializer accepts empty input and silently zeroes malformed hex
// strings. Check the envelope and the non-reconstructible fields first.
class Envelope {
  const uint8_t* pos;
  const uint8_t* end;
  bool name = false, pin = false, scope = false, key = false;
  bool take(char c) {
    if (pos == end || *pos != c) return false;
    ++pos;
    return true;
  }
  void spaces() {
    while (take(' ') || take('\n') || take('\r') || take('\t')) {}
  }
  bool object(bool root, bool companion) {
    if (!take('{')) return false;
    spaces();
    if (take('}')) return true;
    do {
      spaces();
      const uint8_t* start = pos;
      while (pos != end && *pos != ':' && size_t(pos - start) < CONFIG_MAX_KEYLEN) ++pos;
      const size_t n = pos - start;
      if (!n || n >= CONFIG_MAX_KEYLEN || !take(':')) return false;
      const auto field = [start, n](const char* s) { return strlen(s) == n && !memcmp(start, s, n); };
      spaces();
      if (root && (field("radio") || field("comp") || field("gps") || field("repeat") ||
                   field("custom") || field("wifi"))) {
        if (!object(false, field("comp"))) return false;
      } else if (take('"')) {
        const uint8_t* text = pos;
        size_t chars = 0;
        while (pos != end && *pos != '"') {
          if (take('\\') && pos == end) return false;
          ++pos;
          ++chars;
        }
        if (!take('"')) return false;
        if (root && field("name")) {
          if (name || chars >= sizeof(NodePrefs::node_name)) return false;
          name = true;
        } else if (companion && field("defs_nm")) {
          if (scope || chars >= sizeof(NodePrefs::default_scope_name)) return false;
          scope = true;
        } else if (companion && field("defs_key")) {
          if (key || chars != 2 * sizeof(NodePrefs::default_scope_key) || size_t(pos - text) != chars + 1)
            return false;
          for (size_t i = 0; i < chars; ++i) {
            const uint8_t c = text[i];
            if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f') && !(c >= 'A' && c <= 'F')) return false;
          }
          key = true;
        } else if (companion && field("pin")) return false;
      } else {
        if ((root && field("name")) || (companion && (field("defs_nm") || field("defs_key")))) return false;
        const uint8_t* number = pos;
        const bool negative = take('-');
        if (pos == end || *pos < '0' || *pos > '9') return false;
        while (pos != end && *pos >= '0' && *pos <= '9') ++pos;
        if (companion && field("pin")) {
          if (pin || negative || pos - number > 6) return false;
          pin = true;
        } else if (take('.')) {
          if (pos == end || *pos < '0' || *pos > '9') return false;
          while (pos != end && *pos >= '0' && *pos <= '9') ++pos;
        }
      }
      spaces();
    } while (take(','));
    return take('}');
  }
public:
  explicit Envelope(const Buffer& b) : pos(b.bytes.get()), end(pos + b.length) {}
  bool valid() {
    spaces();
    if (!object(true, false)) return false;
    spaces();
    return pos == end && name && pin && scope && key;
  }
};

inline bool decode(Buffer& data, NodePrefs* target) {
  if (!data.bytes || !data.length || memchr(data.bytes.get(), 0, data.length) || !Envelope(data).valid()) return false;
  NodePrefs trial;
  data.rewind();
  if (!trial.loadSerial(data) || data.available() || !radioValid(trial)) return false;
  if (!target) return true;
  // NodePrefs contains pointers to its own subobjects. Assignment would leave
  // them pointing at trial. Replay exactly the checked bytes over board defaults.
  data.rewind();
  return target->loadSerial(data) && !data.available();
}

// Binary companion migration layout. The interval occupies four bytes at
// offset 86. Never accept a short record or a partial final scope key.
inline bool legacy(const Buffer& data, NodePrefs* target) {
  static_assert(sizeof(float) == 4 && sizeof(double) == 8 && sizeof(NodePrefs::node_name) == 32 &&
                sizeof(NodePrefs::default_scope_name) == 31 && sizeof(NodePrefs::default_scope_key) == 16,
                "Unexpected legacy field sizes");
  if (data.length != 140) return false;
  const auto* bytes = data.bytes.get();
  const auto unpack = [bytes](NodePrefs& p) {
    memcpy(&p.airtime_factor, bytes, 4);
    memcpy(p.node_name, bytes + 4, sizeof(p.node_name));
    memcpy(&p.node_lat, bytes + 40, 8);
    memcpy(&p.node_lon, bytes + 48, 8);
    memcpy(&p.freq, bytes + 56, 4);
    p.sf = bytes[60];
    p.cr = bytes[61];
    p._client_repeat = bytes[62];
    p.setRepeatEn(p._client_repeat != 0);
    p.manual_add_contacts = bytes[63];
    memcpy(&p.bw, bytes + 64, 4);
    p.tx_power_dbm = static_cast<int8_t>(bytes[68]);
    p.telemetry_mode_base = bytes[69];
    p.telemetry_mode_loc = bytes[70];
    p.telemetry_mode_env = bytes[71];
    memcpy(&p.rx_delay_base, bytes + 72, 4);
    p.advert_loc_policy = bytes[76];
    p.multi_acks = bytes[77];
    p.path_hash_mode = bytes[78];
    memcpy(&p.ble_pin, bytes + 80, 4);
    p.buzzer_quiet = bytes[84];
    p.gps_enabled = bytes[85];
    memcpy(&p.gps_interval, bytes + 86, 4);
    p.autoadd_config = bytes[90];
    p.autoadd_max_hops = bytes[91];
    p.rx_boosted_gain = bytes[92];
    memcpy(p.default_scope_name, bytes + 93, sizeof(p.default_scope_name));
    memcpy(p.default_scope_key, bytes + 124, sizeof(p.default_scope_key));
  };
  NodePrefs trial;
  unpack(trial);
  if (!radioValid(trial) || !memchr(trial.node_name, 0, sizeof(trial.node_name)) ||
      !memchr(trial.default_scope_name, 0, sizeof(trial.default_scope_name))) return false;
  if (target) unpack(*target);
  return true;
}

template<class Storage>
Result select(Storage& fs, Buffer& data, NodePrefs* target) {
  using namespace settings;
  const bool live = fs.exists(Live);
  const bool backup = fs.exists(Backup);
  if (live && data.fetch(fs, Live) && decode(data, target)) return Result::Live;
  if (backup && data.fetch(fs, Backup) && decode(data, target)) return Result::Backup;
  // A stale migration file or uncommitted write cannot replace a damaged
  // committed generation. Leave every file intact for manual recovery.
  if (live || backup) return Result::Invalid;
  if (fs.exists(LegacyPath))
    return data.fetch(fs, LegacyPath) && legacy(data, target) ? Result::Legacy : Result::Invalid;
  if (fs.exists(Pending))
    return data.fetch(fs, Pending) && decode(data, target) ? Result::Pending : Result::Invalid;
  return Result::Missing;
}
}  // namespace detail

template<class Storage>
Result load(Storage& fs, NodePrefs& prefs) {
  detail::Buffer data;
  return data.bytes ? detail::select(fs, data, &prefs) : Result::Invalid;
}

// Seed the rollback generation on upgrade without rewriting the legacy
// primary. No pending or ambiguous generation is reused during startup.
template<class Storage>
bool ensureBackup(Storage& fs) {
  using namespace settings;
  detail::Buffer data;
  if (fs.exists(Backup))
    return data.fetch(fs, Backup) && detail::decode(data, nullptr);
  if (fs.exists(Pending) || !data.fetch(fs, Live) || !detail::decode(data, nullptr))
    return false;
  auto file = fs.open(Pending, "w", true);
  if (!file) return false;
  const bool complete = file.write(data.bytes.get(), data.length) == data.length;
  file.close();
  detail::Buffer check;
  const bool ok = complete && check.fetch(fs, Pending) && check.length == data.length &&
                  memcmp(check.bytes.get(), data.bytes.get(), data.length) == 0;
  if (ok && fs.rename(Pending, Backup)) return true;
  fs.remove(Pending);
  return false;
}

template<class Storage>
bool save(Storage& fs, NodePrefs& prefs) {
  using namespace settings;
  detail::Buffer data;
  if (!data.bytes || !memchr(prefs.node_name, 0, sizeof(prefs.node_name)) ||
      !memchr(prefs.default_scope_name, 0, sizeof(prefs.default_scope_name))) return false;
#ifdef ENABLE_WIFI_INTERFACE
  if (!memchr(prefs.wifi_ssid, 0, sizeof(prefs.wifi_ssid)) ||
      !memchr(prefs.wifi_pwd, 0, sizeof(prefs.wifi_pwd))) return false;
#endif
  const Result current = detail::select(fs, data, nullptr);
  if (current == Result::Invalid || (current == Result::Backup && fs.exists(Live))) return false;
  data.length = 0;
  data.rewind();
  if (!prefs.saveSerial(data) || !data.complete || !detail::decode(data, nullptr)) return false;
  if (current == Result::Pending && !fs.rename(Pending, Live)) return false;
  if (current == Result::Legacy && fs.exists(Pending) && !fs.remove(Pending)) return false;
  return replace(fs, data.bytes.get(), data.length);
}
}  // namespace prefs
}  // namespace ylgr
