#pragma once

// Include after DataStore.h and BaseChatMesh.h. Only the V4 SPIFFS caller uses this.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace ylgr {
namespace records {

enum class Result { Live, Backup, Missing, Invalid };

namespace detail {
using Filter = bool (*)(const ContactInfo&);
enum class Step { End, Skip, Row, Error };
struct Paths {
  const char *live, *tmp, *old, *prev;
};
constexpr Paths contacts = {"/contacts3", "/contacts3.tmp", "/contacts3.old", "/contacts3.prev"};
constexpr Paths channels = {"/channels2", "/channels2.tmp", "/channels2.old", "/channels2.prev"};

// The original files have no header or checksum. Represent all fields as bytes
// so padding, alignment and the private fields of ContactInfo never reach disk.
inline bool encodeName(char (&dest)[32], const char (&src)[32]) {
  const char* end = static_cast<const char*>(memchr(src, 0, sizeof(src)));
  if (!end) return false;
  memcpy(dest, src, end - src);  // the remainder of the row is zero-initialized
  return true;
}

struct Contact {
  enum { Min = 0, Max = MAX_CONTACTS, Slots = MAX_CONTACTS + MAX_ANON_CONTACTS };
  uint8_t key[32];
  char name[32];
  uint8_t type, flags, unused, since[4], pathLen, advert[4], path[64], modified[4], lat[4], lon[4];

  bool valid() const {
    static const uint8_t empty[32] = {};
    return type != ADV_TYPE_NONE && type <= 15 && memcmp(key, empty, sizeof(key)) != 0 &&
           memchr(name, 0, sizeof(name)) &&
           (pathLen == OUT_PATH_UNKNOWN || mesh::Packet::isValidPathLen(pathLen));
  }
  Step fetch(DataStoreHost* host, size_t index, Filter filter) {
    ContactInfo c{};
    if (!host->getContactForSave(index, c)) return Step::End;
    if (filter && !filter(c)) return Step::Skip;
    if (!encodeName(name, c.name)) return Step::Error;
    memcpy(key, c.id.pub_key, sizeof(key));
    type = c.type;
    flags = c.flags;
    memcpy(since, &c.sync_since, 4);
    pathLen = c.out_path_len;
    memcpy(advert, &c.last_advert_timestamp, 4);
    memcpy(path, c.out_path, sizeof(path));
    memcpy(modified, &c.lastmod, 4);
    memcpy(lat, &c.gps_lat, 4);
    memcpy(lon, &c.gps_lon, 4);
    return Step::Row;
  }
  bool deliver(DataStoreHost* host, size_t) const {
    ContactInfo c{};
    c.id = mesh::Identity(key);
    memcpy(c.name, name, sizeof(name));
    c.type = type;
    c.flags = flags;
    memcpy(&c.sync_since, since, 4);
    c.out_path_len = pathLen;
    memcpy(&c.last_advert_timestamp, advert, 4);
    memcpy(c.out_path, path, sizeof(path));
    memcpy(&c.lastmod, modified, 4);
    memcpy(&c.gps_lat, lat, 4);
    memcpy(&c.gps_lon, lon, 4);
    return host->onContactLoaded(c);
  }
};

struct Channel {
  enum { Min = 1, Max = MAX_GROUP_CHANNELS, Slots = MAX_GROUP_CHANNELS };
  uint8_t unused[4];
  char name[32];
  uint8_t secret[32];

  bool valid() const { return memchr(name, 0, sizeof(name)) != nullptr; }
  Step fetch(DataStoreHost* host, size_t index, Filter) {
    ChannelDetails ch{};
    if (!host->getChannelForSave(static_cast<uint8_t>(index), ch)) return Step::End;
    if (!encodeName(name, ch.name)) return Step::Error;
    // The host owns deletion. A blank name alone must not erase a stored key.
    memcpy(secret, ch.channel.secret, sizeof(secret));
    return Step::Row;
  }
  bool deliver(DataStoreHost* host, size_t index) const {
    ChannelDetails ch{};
    memcpy(ch.name, name, sizeof(name));
    memcpy(ch.channel.secret, secret, sizeof(secret));
    return host->onChannelLoaded(static_cast<uint8_t>(index), ch);
  }
};

static_assert(sizeof(Contact) == 152 && sizeof(Channel) == 68, "Preserve MeshCore record sizes");
static_assert(MAX_GROUP_CHANNELS <= UINT8_MAX, "Channel index must fit the host API");
static_assert(sizeof(ContactInfo::out_path) == 64 && sizeof(mesh::Identity::pub_key) == 32 &&
              sizeof(mesh::GroupChannel::secret) == 32, "Check the MeshCore storage layout");

// Validate the complete file before the first callback. A failed callback may
// itself have modified the host, so never append a backup after such a failure.
template<class Row, class FS>
bool scan(FS& fs, const char* path, size_t& count, bool& touched, DataStoreHost* host = nullptr) {
  auto file = fs.open(path, "r", false);
  if (!file) return false;
  const size_t bytes = file.size();
  const size_t rows = bytes / sizeof(Row);
  bool ok = bytes % sizeof(Row) == 0 && rows >= Row::Min && rows <= Row::Max &&
            (!host || rows == count);
  count = rows;
  for (size_t i = 0; ok && i < rows; ++i) {
    Row row;
    ok = file.read(reinterpret_cast<uint8_t*>(&row), sizeof(row)) == sizeof(row) && row.valid();
    if (ok && host) {
      touched = true;
      ok = row.deliver(host, i);
    }
  }
  file.close();
  return ok;
}

template<class Row, class FS>
bool readable(FS& fs, const char* path) {
  size_t count = 0;
  bool touched = false;
  return fs.exists(path) && scan<Row>(fs, path, count, touched);
}

template<class Row, class FS>
Result load(FS& fs, const Paths& paths, DataStoreHost* host) {
  if (!host) return Result::Invalid;
  const char* candidates[] = {paths.live, paths.prev, paths.old};
  bool found = false;
  for (const char* path : candidates) {
    if (!fs.exists(path)) continue;
    found = true;
    size_t count = 0;
    bool touched = false;
    if (scan<Row>(fs, path, count, touched) && scan<Row>(fs, path, count, touched, host))
      return path == paths.live ? Result::Live : Result::Backup;
    if (touched) return Result::Invalid;
  }
  return found || fs.exists(paths.tmp) ? Result::Invalid : Result::Missing;
}

// Re-enumerate the host synchronously for readback. The save filter must be
// pure. A different count or even one changed byte prevents installation.
template<class Row, class File>
bool stream(File& file, DataStoreHost* host, Filter filter, bool verify) {
  size_t count = 0;
  for (size_t i = 0; i <= Row::Slots; ++i) {
    Row row{};
    const Step step = row.fetch(host, i, filter);
    if (step == Step::End)
      return count >= Row::Min && (!verify || file.size() == count * sizeof(Row));
    if (step == Step::Skip) continue;
    if (step != Step::Row || count >= Row::Max || !row.valid()) return false;
    if (verify) {
      Row actual;
      if (file.read(reinterpret_cast<uint8_t*>(&actual), sizeof(actual)) != sizeof(actual) ||
          memcmp(&row, &actual, sizeof(row))) return false;
    } else if (file.write(reinterpret_cast<const uint8_t*>(&row), sizeof(row)) != sizeof(row)) {
      return false;
    }
    ++count;
  }
  return false;  // even a host returning only filtered entries must terminate
}

template<class Row, class FS>
bool matches(FS& fs, const char* path, DataStoreHost* host, Filter filter) {
  auto file = fs.open(path, "r", false);
  if (!file) return false;
  const bool ok = stream<Row>(file, host, filter, true);
  file.close();
  return ok;
}

template<class FS>
bool discard(FS& fs, const char* path) {
  return !fs.exists(path) || fs.remove(path);
}

template<class Row, class FS>
bool install(FS& fs, const Paths& p, DataStoreHost* host, Filter filter) {
  const char* moved = nullptr;
  if (fs.exists(p.live)) {
    // Another interruption may have left two backups. Compact only if at
    // least one remains readable. The newer backup always takes precedence.
    if (fs.exists(p.prev) && fs.exists(p.old)) {
      if (readable<Row>(fs, p.prev)) {
        if (!fs.remove(p.old)) return false;
      } else if (!readable<Row>(fs, p.old) || !fs.remove(p.prev)) return false;
    }
    if (fs.exists(p.prev) && !fs.rename(p.prev, p.old)) return false;
    moved = fs.exists(p.old) ? p.prev : p.old;
    if (!fs.rename(p.live, moved)) return false;
  }
  if (!fs.rename(p.tmp, p.live)) {
    if (moved && !fs.exists(p.live)) fs.rename(moved, p.live);
    return false;
  }
  if (!matches<Row>(fs, p.live, host, filter)) {
    if (moved && fs.remove(p.live)) fs.rename(moved, p.live);
    return false;
  }
  // Do not retain deleted contacts or channel secrets in stale generations.
  return discard(fs, p.old) && discard(fs, p.prev);
}

template<class Row, class FS>
bool save(FS& fs, const Paths& p, DataStoreHost* host, Filter filter) {
  if (!host) return false;
  if ((fs.exists(p.live) || fs.exists(p.prev) || fs.exists(p.old) || fs.exists(p.tmp)) &&
      !readable<Row>(fs, p.live) && !readable<Row>(fs, p.prev) && !readable<Row>(fs, p.old))
    return false;  // never overwrite the only evidence of a failed load
  auto file = fs.open(p.tmp, "w", true);
  if (!file) return false;
  const bool complete = stream<Row>(file, host, filter, false);
  file.close();
  if (complete && matches<Row>(fs, p.tmp, host, filter) && install<Row>(fs, p, host, filter))
    return true;
  discard(fs, p.tmp);
  return false;
}
}  // namespace detail

template<class FS>
Result loadChannels(FS& fs, DataStoreHost* host) {
  return detail::load<detail::Channel>(fs, detail::channels, host);
}
template<class FS>
Result loadContacts(FS& fs, DataStoreHost* host) {
  return detail::load<detail::Contact>(fs, detail::contacts, host);
}
template<class FS>
bool saveChannels(FS& fs, DataStoreHost* host) {
  return detail::save<detail::Channel>(fs, detail::channels, host, nullptr);
}
template<class FS>
bool saveContacts(FS& fs, DataStoreHost* host, bool (*filter)(const ContactInfo&)) {
  return detail::save<detail::Contact>(fs, detail::contacts, host, filter);
}
}  // namespace records
}  // namespace ylgr
