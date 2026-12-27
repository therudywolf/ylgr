#pragma once

#include "YlgrDelivery.h"

namespace ylgr {

// Bit zero denotes the newest record. Shifting automatically drops the
// oldest unread flag when the ring wraps. BLE queue state never enters here.
struct LocalReads {
  uint32_t bits = 0;
  void received() { bits = (bits << 1) | 1u; }
  bool unread(int offset) const { return (unsigned)offset < 32u && ((bits >> offset) & 1u); }
  bool open(int offset) {
    if (!unread(offset)) return false;
    bits &= ~(uint32_t(1) << offset);
    return true;
  }
  int first(int count) const {
    for (int i = 0; i < count; ++i) if (unread(i)) return i;
    return 0;
  }
};

struct ArchiveWrites {
  bool dirty = false, incoming = false, attempted = false;
  uint32_t last = 0;
  void changed(bool received) { dirty = true; incoming |= received; }
  bool due(uint32_t now, bool force) const {
    return dirty && (force || (incoming && !attempted) ||
                    now - last >= (incoming ? 15000u : 60000u));
  }
  void finish(uint32_t now, bool ok) {
    attempted = true;
    last = now;
    if (ok) dirty = incoming = false;
  }
};

template<int TextSize>
struct MailArchive {
  // Keep the original ESP32 entry layout including padding.
  struct Entry {
    uint32_t timestamp;
    uint8_t is_direct;
    uint8_t pub_prefix[6];
    uint8_t channel_idx;
    char sender_label[28];
    char origin[48];
    char msg[TextSize];
  };
  struct Header {
    uint32_t magic;
    uint16_t version;
    int16_t count, head;
    uint16_t entry_size;
  };
  enum { Capacity = 32, LegacyCapacity = 16 };
  static constexpr uint32_t BindingMagic = 0x59424931UL;
  static constexpr uint32_t ReadMagic = 0x594D5231UL;
  Entry entries[Capacity] = {};
  Binding bindings[Capacity] = {};
  int count = 0, head = Capacity - 1;
  LocalReads reads;
  uint32_t noReply = 0;  // same newest-first order as the read flags
  bool recovered = false, writesBlocked = false, staged = false;

  static const char* path() { return "/ylgr_inbox.bin"; }
  static const char* tempPath() { return "/ylgr_inbox.tmp"; }
  bool replyAllowed(int offset) const {
    return offset >= 0 && offset < count && !(noReply & (uint32_t(1) << offset));
  }

  int index(int offset) const { return (head - offset + Capacity) % Capacity; }
  int push() {
    head = (head + 1) % Capacity;
    if (count < Capacity) ++count;
    reads.received();
    noReply <<= 1;
    entries[head] = {};
    bindings[head] = {};
    return head;
  }

  template<class File> bool load(File& f) {
    Header h{};
    if (f.read((uint8_t*)&h, sizeof(h)) != sizeof(h) || h.magic != 0x574F4C46UL ||
        h.entry_size != sizeof(Entry) || h.count < 0 || h.count > Capacity) return false;
    if (h.version == 1) {
      if (h.count > LegacyCapacity || h.head < 0 || h.head >= LegacyCapacity) return false;
      // Linearize the old physical ring without allocating a second copy.
      for (int i = 0; i < LegacyCapacity; ++i) {
        int age = (h.head - i + LegacyCapacity) % LegacyCapacity;
        Entry temp;
        if (f.read((uint8_t*)&temp, sizeof(temp)) != sizeof(temp)) return false;
        if (age < h.count) entries[h.count - 1 - age] = temp;
      }
    } else if (h.version == 2 || h.version == 3) {
      const size_t n = h.count * sizeof(Entry);
      if (n && f.read((uint8_t*)entries, n) != n) return false;
    } else return false;
    for (int i = 0; i < h.count; ++i) {
      auto& e = entries[i];
      if (e.is_direct > 1) return false;
      e.sender_label[sizeof(e.sender_label)-1] = 0;
      e.origin[sizeof(e.origin)-1] = e.msg[TextSize-1] = 0;
    }
    memset(bindings, 0, sizeof(bindings));
    reads.bits = 0;
    noReply = 0;
    count = h.count;
    head = count ? count - 1 : Capacity - 1;
    recovered = h.version != 1 && !loadTrailer(f, h.version);
    if (recovered) {
      // Do not turn a torn full-key record into a prefix-only legacy reply.
      memset(bindings, 0, sizeof(bindings));
      reads.bits = 0;
      noReply = count == Capacity ? UINT32_MAX : (uint32_t(1) << count) - 1;
    }
    return true;
  }

  template<class File> bool loadTrailer(File& f, uint16_t version) {
    if (version == 2 && !f.available()) return true;  // original compact v2
    uint32_t magic;
    const size_t n = count * sizeof(Binding);
    if (f.read((uint8_t*)&magic, sizeof(magic)) != sizeof(magic) || magic != BindingMagic ||
        (n && f.read((uint8_t*)bindings, n) != n)) return false;
    if (version == 2 && !f.available()) return true;
    if (f.read((uint8_t*)&magic, sizeof(magic)) != sizeof(magic) || magic != ReadMagic ||
        f.read((uint8_t*)&reads.bits, sizeof(reads.bits)) != sizeof(reads.bits)) return false;
    if (version == 3 && f.read((uint8_t*)&noReply, sizeof(noReply)) != sizeof(noReply)) return false;
    return !f.available();
  }

  // Only import the old generation on first use. Neither legacy file is
  // opened for writing, including when its temp file wins recovery.
  template<class FS> void restore(FS& fs) {
    const bool legacy = !fs.exists(path()) && !fs.exists(tempPath());
    const char* primary = legacy ? "/wolf_inbox.bin" : path();
    const char* spare = legacy ? "/wolf_inbox.tmp" : tempPath();
    const bool hasPrimary = fs.exists(primary), hasSpare = fs.exists(spare);
    writesBlocked = staged = false;
    if (!hasPrimary && !hasSpare) return;
    auto read = [&](const char* name) {
      auto file = fs.open(name, "r");
      return file && load(file);
    };
    const bool usable = hasPrimary && read(primary);
    if (usable && (!recovered || !hasSpare)) return;
    if (hasSpare && read(spare) && (!recovered || !usable)) {
      staged = !legacy;
      return;
    }
    // Reading the spare used the same storage. Restore the primary text
    // if both tails are damaged, without a second 10 KiB array on the stack.
    if (usable && read(primary)) return;
    count = 0;
    head = Capacity - 1;
    reads.bits = noReply = 0;
    writesBlocked = true;
  }

  size_t savedSize() const {
    return sizeof(Header) + count * (sizeof(Entry) + sizeof(Binding)) + 4 * sizeof(uint32_t);
  }

  template<class File> bool save(File& f) const {
    if (writesBlocked) return false;
    // v3 requires a complete trailer, even if power failed exactly after the entries.
    Header h{0x574F4C46UL, 3, (int16_t)count, (int16_t)(count ? count - 1 : 0), sizeof(Entry)};
    if (f.write((const uint8_t*)&h, sizeof(h)) != sizeof(h)) return false;
    for (int i = count - 1; i >= 0; --i)
      if (f.write((const uint8_t*)&entries[index(i)], sizeof(Entry)) != sizeof(Entry)) return false;
    const uint32_t stamp = BindingMagic;
    if (f.write((const uint8_t*)&stamp, sizeof(stamp)) != sizeof(stamp)) return false;
    for (int i = count - 1; i >= 0; --i)
      if (f.write((const uint8_t*)&bindings[index(i)], sizeof(Binding)) != sizeof(Binding)) return false;
    const uint32_t tail[3] = {ReadMagic, reads.bits, noReply};
    return f.write((const uint8_t*)tail, sizeof(tail)) == sizeof(tail);
  }
};

// All channels share a bounded RAM history. Even a reused slot with an
// identical display name must match the original full binding.
template<int TextSize>
struct ChannelHistory {
  enum { Capacity = 64 };
  struct Post {
    Binding binding;
    uint32_t timestamp;
    uint8_t slot;
    bool unread, mine;
    char text[TextSize];
  };
  Post posts[Capacity] = {};
  int head = Capacity - 1, count = 0;
  int push(uint8_t slot, const Binding& id, uint32_t time, const char* text, bool mine) {
    if (!id.present()) return -1;
    head = (head + 1) % Capacity;
    if (count < Capacity) ++count;
    Post& p = posts[head];
    p.binding = id;
    p.timestamp = time;
    p.slot = slot;
    p.mine = mine;
    p.unread = !mine;
    size_t n = strnlen(text, TextSize - 1);
    while (n && ((uint8_t)text[n] & 0xC0) == 0x80) --n;
    memcpy(p.text, text, n);
    p.text[n] = 0;
    return head;
  }
  // Return physical indices in newest-first order, or just count the badges.
  int find(uint8_t slot, const Binding& id, uint8_t* indices = nullptr) const {
    int n = 0;
    for (int i = 0; i < count; ++i) {
      const int j = (head - i + Capacity) % Capacity;
      const Post& p = posts[j];
      if (p.slot != slot || !id.matches(p.binding.id)) continue;
      if (indices) indices[n++] = j;
      else if (p.unread) ++n;
    }
    return n;
  }
};

} // namespace ylgr
