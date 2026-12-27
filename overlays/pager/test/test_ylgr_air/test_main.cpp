#include <gtest/gtest.h>
#include "../../examples/companion_radio/YlgrAir.h"
#include "../../examples/companion_radio/YlgrTrace.h"

TEST(YlgrAir, MowAndTransportKeepOnlyEnvelopeMetadata) {
  YlgrAir air;
  uint8_t flood[] = {(PAYLOAD_TYPE_GRP_TXT << PH_TYPE_SHIFT) | ROUTE_TYPE_FLOOD,
                     0x42, 0x12, 0x34, 0x56, 0x78, 0x01};
  EXPECT_EQ(nullptr, air.get());
  ASSERT_TRUE(air.push(flood, sizeof(flood), -1.25f, -105.5f, UINT32_MAX - 900));
  memset(flood, 0, sizeof(flood));
  const auto* r = air.get();
  EXPECT_FALSE(r->direct());
  EXPECT_EQ(2, r->hops);
  EXPECT_EQ(2, r->hashBytes);
  EXPECT_STREQ("GROUP", r->name());
  EXPECT_FLOAT_EQ(-1.25f, r->snr);
  EXPECT_FLOAT_EQ(-105.5f, r->rssi);
  EXPECT_EQ(1U, r->age(100));
  uint8_t scoped[] = {ROUTE_TYPE_TRANSPORT_FLOOD, 0xFF, 0, 0, 0, 0x81, 1, 2, 3, 4};
  ASSERT_TRUE(air.push(scoped, sizeof(scoped), 4, -93, 0));
  EXPECT_EQ(1, air.get()->hops);
  EXPECT_EQ(3, air.get()->hashBytes);
  scoped[0] = ROUTE_TYPE_TRANSPORT_DIRECT;
  ASSERT_TRUE(air.push(scoped, sizeof(scoped), 1, -104, 2));
  EXPECT_TRUE(air.get()->direct());
  EXPECT_EQ(0, air.get()->hops);
  EXPECT_EQ(0, air.get()->hashBytes);
  const uint8_t direct[] = {ROUTE_TYPE_DIRECT, 1, 7, 8};
  ASSERT_TRUE(air.push(direct, sizeof(direct), 1, -100, 4));
  EXPECT_TRUE(air.get()->direct());
  EXPECT_EQ(0, air.get()->hops);
}

TEST(YlgrAir, DiscardInvalidEnvelopesBeforeInsertion) {
  YlgrAir air;
  uint8_t raw[MAX_TRANS_UNIT] = {ROUTE_TYPE_TRANSPORT_FLOOD, 0, 0, 0, 0, 0x42};
  EXPECT_FALSE(air.push(nullptr, 20, 0, 0, 0));
  for (int n = -1; n <= 10; ++n) EXPECT_FALSE(air.push(raw, n, 0, 0, 0));
  raw[0] = ROUTE_TYPE_FLOOD | (PAYLOAD_VER_2 << PH_VER_SHIFT);
  EXPECT_FALSE(air.push(raw, 4, 0, 0, 0));
  raw[0] = ROUTE_TYPE_FLOOD;
  raw[1] = 0xc0;
  EXPECT_FALSE(air.push(raw, 4, 0, 0, 0));
  raw[1] = 0x61;  // 33 two-byte hashes
  EXPECT_FALSE(air.push(raw, 69, 0, 0, 0));
  raw[1] = 0x60;  // 32 two-byte hashes
  EXPECT_FALSE(air.push(raw, 66 + MAX_PACKET_PAYLOAD + 1, 0, 0, 0));
  EXPECT_EQ(0, air.size());
  ASSERT_TRUE(air.push(raw, 66 + MAX_PACKET_PAYLOAD, 0, 0, 0));
  EXPECT_EQ(32, air.get()->hops);
}

TEST(YlgrAir, CursorFollowsSelectionUntilRingOverwritesIt) {
  YlgrAir air;
  YlgrAir::Cursor cursor;
  cursor.open(air);
  cursor.next(air);
  cursor.enter(air);
  EXPECT_FALSE(cursor.details);
  const uint8_t raw[] = {ROUTE_TYPE_FLOOD, 0, 1};
  for (unsigned i = 1; i <= 32; ++i) air.push(raw, sizeof(raw), 0, -93, i);
  cursor.open(air);
  cursor.next(air);
  cursor.enter(air);
  EXPECT_TRUE(cursor.details);
  air.push(raw, sizeof(raw), 0, -93, 33);
  EXPECT_EQ(32, air.size());
  EXPECT_EQ(33U, air.get()->at);
  EXPECT_EQ(2U, air.get(31)->at);
  EXPECT_EQ(nullptr, air.get(32));
  EXPECT_EQ(31U, air.get(cursor.index(air))->at);
  for (int i = 0; i < 30; ++i) cursor.next(air);
  EXPECT_EQ(0, cursor.index(air));
  for (unsigned i = 34; i <= 65; ++i) air.push(raw, sizeof(raw), 0, -93, i);
  EXPECT_EQ(65U, air.get(cursor.index(air))->at);
  cursor.enter(air);
  EXPECT_FALSE(cursor.details);
}

TEST(YlgrAir, TraceRetryKeepsContactIdentityAndDiscoveryWidth) {
  ylgr::TraceTarget t;
  uint8_t original[PUB_KEY_SIZE] = {1, 2, 3, 4, 5, 6, 7, 8};
  uint8_t replacement[PUB_KEY_SIZE] = {1, 2, 3, 4, 5, 6, 7, 8};
  replacement[PUB_KEY_SIZE-1] = 9;
  ASSERT_TRUE(t.select(original, sizeof(original)));
  ASSERT_TRUE(t.select(t.key, t.length));
  EXPECT_EQ(PUB_KEY_SIZE, t.length);
  EXPECT_TRUE(t.canSend(original));
  EXPECT_FALSE(t.matches(replacement));
  EXPECT_FALSE(t.canSend(replacement));
  EXPECT_FALSE(t.canSend(nullptr));
  ASSERT_TRUE(t.select(original, 8));
  ASSERT_TRUE(t.select(t.key, t.length));
  EXPECT_EQ(8, t.length);
  EXPECT_TRUE(t.canSend(nullptr));
  EXPECT_TRUE(t.matches(original));
  replacement[7] = 0;
  EXPECT_FALSE(t.matches(replacement));
  EXPECT_FALSE(t.select(original, 6));
  EXPECT_FALSE(t.canSend(nullptr));
  EXPECT_FALSE(t.canSend(original));
}

TEST(YlgrAir, TraceReversesWholeHashesAndRejectsUnsupportedRoutes) {
  uint8_t out[MAX_PATH_SIZE] = {};
  const uint8_t path[] = {0xAB, 0xCD, 0x12, 0x34};
  const uint8_t target[] = {0xEF, 0x56};
  const uint8_t expected[] = {0xAB, 0xCD, 0x12, 0x34, 0xEF, 0x56, 0x12, 0x34, 0xAB, 0xCD};
  ASSERT_EQ(sizeof(expected), ylgr::traceRoundTrip(out, path, 0x42, target));
  EXPECT_EQ(0, memcmp(expected, out, sizeof(expected)));
  ASSERT_EQ(4, ylgr::traceRoundTrip(out, path, 0x02, nullptr));
  EXPECT_EQ(0xCD, out[2]);
  EXPECT_EQ(0xAB, out[3]);
  EXPECT_EQ(0, ylgr::traceRoundTrip(out, path, 0x81, target));
  EXPECT_EQ(0, ylgr::traceRoundTrip(out, path, 0xFF, target));
  EXPECT_EQ(0, ylgr::traceRoundTrip(out, path, 0x49, target));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
