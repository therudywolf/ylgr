#include <gtest/gtest.h>
#include <vector>
#include <map>
#include <string>
#include "../../examples/companion_radio/YlgrMail.h"

namespace {
using Mail = ylgr::MailArchive<200>;
static_assert(sizeof(Mail::Entry) == 288 && sizeof(Mail::Header) == 12, "Legacy inbox layout");

struct MemoryFile {
  std::vector<uint8_t> bytes;
  explicit operator bool() const { return true; }
  size_t cursor = 0;
  size_t available() const { return bytes.size() - cursor; }
  size_t read(uint8_t* out, size_t n) {
    if (available() < n) return 0;
    memcpy(out, bytes.data() + cursor, n);
    cursor += n;
    return n;
  }
  size_t write(const uint8_t* src, size_t n) {
    bytes.insert(bytes.end(), src, src + n);
    return n;
  }
  template<class T> void append(const T& item) { write((const uint8_t*)&item, sizeof(item)); }
};

struct MemoryFS {
  std::map<std::string, MemoryFile> files;
  bool exists(const char* name) const { return files.count(name) != 0; }
  MemoryFile open(const char* name, const char* mode) {
    EXPECT_STREQ("r", mode);
    return files.at(name);
  }
};

TEST(YlgrMail, OldRingWrapsAtSixteenEvenAfterExpansion) {
  MemoryFile file;
  file.append(Mail::Header{0x574F4C46, 1, 3, 0, sizeof(Mail::Entry)});
  for (int i = 0; i < 16; ++i) {
    Mail::Entry e{};
    e.timestamp = i;
    e.is_direct = true;
    e.pub_prefix[0] = 7;
    file.append(e);
  }
  Mail m;
  ASSERT_TRUE(m.load(file));
  ASSERT_EQ(3, m.count);
  EXPECT_EQ(0u, m.entries[m.index(0)].timestamp);
  EXPECT_EQ(15u, m.entries[m.index(1)].timestamp);
  EXPECT_EQ(14u, m.entries[m.index(2)].timestamp);
  EXPECT_EQ(7, m.entries[m.index(0)].pub_prefix[0]);
  EXPECT_TRUE(m.replyAllowed(0));
  EXPECT_FALSE(m.bindings[m.head].present());
  EXPECT_EQ(0u, m.reads.bits);
  m.push();
  EXPECT_EQ(14u, m.entries[m.index(3)].timestamp);
}

TEST(YlgrMail, LegacyCompactWithOrWithoutBinding) {
  MemoryFile file;
  file.append(Mail::Header{0x574F4C46, 2, 1, 0, sizeof(Mail::Entry)});
  Mail::Entry e{};
  e.channel_idx = 39;
  file.append(e);
  Mail m;
  ASSERT_TRUE(m.load(file));
  EXPECT_FALSE(m.bindings[0].present());
  file.append(uint32_t(0x59424931UL));
  file.append(ylgr::Binding{{8}});
  file.cursor = 0;
  ASSERT_TRUE(m.load(file));
  EXPECT_EQ(8, m.bindings[0].id[0]);
  EXPECT_EQ(39, m.entries[0].channel_idx);
  EXPECT_EQ(0u, m.reads.bits);
}

TEST(YlgrMail, LocalReadStateFollowsRecordsAndSurvivesReboot) {
  Mail m;
  for (int i = 1; i <= 33; ++i) {
    int j = m.push();
    m.entries[j].timestamp = i;
    m.bindings[j].id[0] = i;
  }
  ASSERT_EQ(32, m.count);
  ASSERT_TRUE(m.reads.open(0));
  EXPECT_FALSE(m.reads.open(0));
  EXPECT_TRUE(m.reads.open(31));
  EXPECT_EQ(1, m.reads.first(m.count));
  MemoryFile file;
  ASSERT_TRUE(m.save(file));
  EXPECT_EQ(m.savedSize(), file.bytes.size());
  EXPECT_FALSE(m.reads.open(32));
  Mail restored;
  ASSERT_TRUE(restored.load(file));
  EXPECT_EQ(0x7FFFFFFEu, restored.reads.bits);
  for (int i = 0; i < restored.count; ++i) {
    EXPECT_EQ(33 - i, restored.entries[restored.index(i)].timestamp);
    EXPECT_EQ(33 - i, restored.bindings[restored.index(i)].id[0]);
  }
  restored.push();
  EXPECT_EQ(0xFFFFFFFDu, restored.reads.bits);
  file.bytes.pop_back();
  file.cursor = 0;
  Mail partial;
  ASSERT_TRUE(partial.load(file));
  EXPECT_EQ(32, partial.count);
  EXPECT_FALSE(partial.replyAllowed(0));
  EXPECT_FALSE(partial.replyAllowed(31));
}

TEST(YlgrMail, BrokenLegacyBindingsKeepTextButNeverFallBackToPrefix) {
  MemoryFS fs;
  auto& legacy = fs.files["/wolf_inbox.bin"];
  legacy.append(Mail::Header{0x574F4C46, 2, 1, 0, sizeof(Mail::Entry)});
  Mail::Entry e{};
  e.is_direct = true;
  e.pub_prefix[0] = 9;
  strcpy(e.msg, "keep this");
  legacy.append(e);
  Mail clean;
  clean.restore(fs);
  EXPECT_TRUE(clean.replyAllowed(0));
  legacy.append(uint32_t(0x59424931UL));
  legacy.append(uint8_t(9));
  const auto original = legacy.bytes;
  Mail m;
  m.restore(fs);
  ASSERT_EQ(1, m.count);
  EXPECT_STREQ("keep this", m.entries[m.head].msg);
  EXPECT_FALSE(m.replyAllowed(0));
  EXPECT_FALSE(m.bindings[m.head].present());
  m.push();
  ASSERT_TRUE(m.save(fs.files[Mail::path()]));
  EXPECT_EQ(original, legacy.bytes);
  Mail next;
  next.restore(fs);
  ASSERT_EQ(2, next.count);
  EXPECT_TRUE(next.replyAllowed(0));
  EXPECT_FALSE(next.replyAllowed(1));
  EXPECT_STREQ("keep this", next.entries[next.index(1)].msg);
}

TEST(YlgrMail, CompleteSpareWinsOverTruncatedModernOrLegacyPrimary) {
  MemoryFS fs;
  Mail m;
  m.push();
  strcpy(m.entries[m.head].msg, "spare");
  ASSERT_TRUE(m.save(fs.files[Mail::tempPath()]));
  auto& primary = fs.files[Mail::path()];
  primary = fs.files[Mail::tempPath()];
  primary.bytes.resize(sizeof(Mail::Header) + sizeof(Mail::Entry));
  Mail partial;
  ASSERT_TRUE(partial.load(primary));
  EXPECT_FALSE(partial.replyAllowed(0));
  primary.cursor = 0;
  Mail next;
  next.restore(fs);
  EXPECT_TRUE(next.staged);
  EXPECT_TRUE(next.replyAllowed(0));
  EXPECT_FALSE(next.recovered);
  fs.files["/wolf_inbox.bin"] = primary;
  fs.files["/wolf_inbox.tmp"] = fs.files[Mail::tempPath()];
  fs.files.erase(Mail::path());
  fs.files.erase(Mail::tempPath());
  Mail legacy;
  legacy.restore(fs);
  EXPECT_FALSE(legacy.staged);
  EXPECT_TRUE(legacy.replyAllowed(0));
}

TEST(YlgrMail, InvalidNewGenerationNeverOverwritesOrResurrectsLegacy) {
  MemoryFS fs;
  Mail old;
  old.push();
  ASSERT_TRUE(old.save(fs.files["/wolf_inbox.bin"]));
  fs.files[Mail::tempPath()].append(uint8_t(0));
  Mail broken;
  broken.restore(fs);
  EXPECT_EQ(0, broken.count);
  EXPECT_TRUE(broken.writesBlocked);
  broken.push();
  EXPECT_FALSE(broken.save(fs.files[Mail::tempPath()]));
  EXPECT_EQ(1u, fs.files[Mail::tempPath()].bytes.size());
  EXPECT_FALSE(fs.exists(Mail::path()));
  MemoryFS empty;
  Mail fresh;
  fresh.restore(empty);
  EXPECT_FALSE(fresh.writesBlocked);
}

TEST(YlgrMail, WritesAreBoundedAcrossWrapAndFailure) {
  ylgr::ArchiveWrites w;
  uint32_t t = UINT32_MAX - 1000;
  EXPECT_FALSE(w.due(t, true));
  w.changed(true);
  EXPECT_TRUE(w.due(t, false));
  w.finish(t, true);
  w.changed(false);
  EXPECT_FALSE(w.due(t + 59999, false));
  EXPECT_TRUE(w.due(t + 60000, false));
  EXPECT_TRUE(w.due(t, true));
  w.changed(true);
  EXPECT_FALSE(w.due(t + 14999, false));
  EXPECT_TRUE(w.due(t + 15000, false));
  w.finish(t + 15000, false);
  EXPECT_FALSE(w.due(t + 15001, false));
  EXPECT_TRUE(w.due(t + 30000, false));
}

TEST(YlgrMail, SharedHistoryChecksSlotAndIdentityAndOnlyMarksViewedItem) {
  ylgr::ChannelHistory<12> h;
  ylgr::Binding a{{1}}, b{{2}};
  uint8_t indices[64];
  EXPECT_EQ(-1, h.push(39, {}, 0, "empty", false));
  h.push(39, a, 1, "Привет", false);
  h.push(39, a, 2, "reply", true);
  h.push(39, b, 3, "new", false);
  h.push(0, a, 4, "public", false);
  EXPECT_EQ(1, h.find(39, a));
  ASSERT_EQ(2, h.find(39, a, indices));
  EXPECT_TRUE(h.posts[indices[0]].mine);
  EXPECT_STREQ("Приве", h.posts[indices[1]].text);
  h.posts[indices[1]].unread = false;
  EXPECT_EQ(0, h.find(39, a));
  EXPECT_EQ(1, h.find(39, b));
  for (int i = 0; i < 62; ++i) h.push(0, a, 5 + i, "msg", false);
  EXPECT_EQ(64, h.count);
  EXPECT_EQ(0, h.find(39, a, indices));
  EXPECT_EQ(63, h.find(0, a));
  EXPECT_EQ(1, h.find(39, b));
}
} // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
