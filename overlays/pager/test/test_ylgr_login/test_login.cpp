#include <gtest/gtest.h>
#include "../../examples/companion_radio/YlgrPendingRequest.h"

namespace {
using Pending = YlgrPendingRequest;
constexpr uint8_t hub[PUB_KEY_SIZE] = {1, 2, 3, 4, 5, 6, 7};
constexpr uint8_t other[PUB_KEY_SIZE] = {1, 2, 3, 4, 5, 6, 8};
constexpr uint32_t first = 0x01234567, retry = 0x11234567;
constexpr uint8_t admin[31] = {42, 0, 0, 0, 0, 0, 1, 3, 0x67, 0x45, 0x23, 0x01, 2, 'Y', 'L', 1};
constexpr uint8_t guest[31] = {43, 0, 0, 0, 0, 0, 0, 0, 0x67, 0x45, 0x23, 0x11, 2, 'Y', 'L', 1};
constexpr uint8_t legacy[29] = {44, 0, 0, 0, 0, 0, 1, 3, 9, 8, 7, 6, 2};
constexpr uint8_t ok[22] = {45, 0, 0, 0, 'O', 'K'};

TEST(YlgrLogin, LateAdminCannotGrantAccessOrConsumeGuestRetry) {
  Pending p;
  p.beginRepeaterLogin(hub, first, 0, 500);
  p.beginRepeaterLogin(hub, retry, 1, 500);
  EXPECT_EQ(Pending::None, p.take(hub, 42, admin, 16, 2));
  EXPECT_EQ(Pending::None, p.take(hub, 44, legacy, 13, 3));
  EXPECT_EQ(Pending::None, p.take(hub, 45, ok, 6, 4));
  EXPECT_EQ(Pending::None, p.take(other, 43, guest, 16, 5));
  EXPECT_EQ(Pending::None, p.take(hub, 43, guest, 16, 6, true));
  EXPECT_EQ(Pending::Login, p.take(hub, 43, guest, 31, 7));
  EXPECT_EQ(Pending::None, p.take(hub, 43, guest, 31, 8));
}

TEST(YlgrLogin, SingleLegacyLoginAcceptsZeroToFifteenPaddingBytes) {
  for (int pad = 0; pad <= 15; ++pad) {
    Pending p;
    p.beginRepeaterLogin(hub, first, 0, 500);
    EXPECT_EQ(Pending::None, p.take(hub, 44, legacy, 29, 1));
    EXPECT_EQ(Pending::Login, p.take(hub, 44, legacy, 13 + pad, 2));
    p.beginRepeaterLogin(other, retry, 3, 500);
    EXPECT_EQ(Pending::None, p.take(other, 45, ok, 22, 4));
    EXPECT_EQ(Pending::Login, p.take(other, 45, ok, 6 + pad, 5));
  }
}

TEST(YlgrLogin, DuplicateLegacyAdminDoesNotConsumeNextLogin) {
  Pending p;
  p.beginRepeaterLogin(hub, first, 0, 500);
  ASSERT_EQ(Pending::Login, p.take(hub, 44, legacy, 13, 1));
  p.beginRepeaterLogin(hub, retry, 2, 500);
  EXPECT_EQ(Pending::None, p.take(hub, 44, legacy, 13, 3));
  EXPECT_EQ(Pending::Login, p.take(hub, 45, ok, 6, 4));
}

TEST(YlgrLogin, TaggedPeerCannotDowngradeEvenAfterAnotherPeerAndAMinute) {
  Pending p;
  p.beginRepeaterLogin(hub, first, 0, 500);
  ASSERT_EQ(Pending::Login, p.take(hub, 42, admin, 16, 1));
  p.beginRepeaterLogin(other, first, 2, 500);
  EXPECT_EQ(Pending::Login, p.take(other, 44, legacy, 13, 3));
  p.beginRepeaterLogin(hub, retry, 61000, 500);
  EXPECT_EQ(Pending::None, p.take(hub, 44, legacy, 13, 61001));
  EXPECT_EQ(Pending::None, p.take(hub, 45, ok, 6, 61002));
  EXPECT_EQ(Pending::Login, p.take(hub, 43, guest, 16, 61003));
}

TEST(YlgrLogin, MalformedTagAndPaddingLeaveLoginPending) {
  Pending p;
  p.beginRepeaterLogin(hub, first, 0, 500);
  uint8_t data[32] = {};
  memcpy(data, admin, sizeof(admin));
  for (int len : {14, 15, 32}) EXPECT_EQ(Pending::None, p.take(hub, 42, data, len, 1));
  for (int i : {4, 5, 6, 13, 14, 15, 30}) {
    data[i] ^= 0x80;
    EXPECT_EQ(Pending::None, p.take(hub, 42, data, 31, 2)) << i;
    data[i] ^= 0x80;
  }
  data[7] = 0;
  EXPECT_EQ(Pending::None, p.take(hub, 42, data, 16, 3));
  data[7] = 3;
  data[12] = 3;  // A later firmware level does not change the echo format.
  EXPECT_EQ(Pending::Login, p.take(hub, 42, data, 16, 4));
}

TEST(YlgrLogin, TimeoutAcrossWrapSuppressesLegacyEvenWithoutPolling) {
  for (bool poll : {false, true}) {
    Pending p;
    p.beginRepeaterLogin(hub, first, UINT32_MAX - 9, 20);
    if (poll) {
      EXPECT_EQ(Pending::None, p.take(hub, 42, admin, 16, 10));
    }
    p.beginRepeaterLogin(hub, retry, 11, 500);
    EXPECT_EQ(Pending::None, p.take(hub, 44, legacy, 13, 12));
    EXPECT_EQ(Pending::Login, p.take(hub, 43, guest, 16, 13));
  }
}

TEST(YlgrLogin, CancelRetainsHistoryButDoesNotBlockLegacyForever) {
  for (const uint8_t* key : {hub, static_cast<const uint8_t*>(nullptr)}) {
    Pending p;
    p.beginRepeaterLogin(hub, first, 0, 500);
    p.cancelLogin(key);
    EXPECT_EQ(Pending::None, p.take(hub, 42, admin, 16, 1));
    p.beginRepeaterLogin(hub, retry, 2, 500);
    EXPECT_EQ(Pending::None, p.take(hub, 45, ok, 6, 3));
    p.cancelLogin();
    p.beginRepeaterLogin(hub, retry + 1, 61000, 500);
    EXPECT_EQ(Pending::Login, p.take(hub, 45, ok, 6, 61001));
  }
}

TEST(YlgrLogin, SwitchingPeersPreservesEachUnansweredLogin) {
  Pending p;
  p.beginRepeaterLogin(hub, first, 0, 500);
  p.beginRepeaterLogin(other, first, 1, 500);
  p.beginRepeaterLogin(hub, retry, 2, 500);
  p.cancelLogin(other);
  EXPECT_EQ(Pending::None, p.take(hub, 44, legacy, 13, 3));
  EXPECT_EQ(Pending::Login, p.take(hub, 43, guest, 16, 4));
}

TEST(YlgrLogin, ServerClockCollisionDoesNotReplaceOtherCommandsOrForgetLogin) {
  const uint8_t response[64] = {42};
  for (auto kind : {Pending::Status, Pending::Telemetry, Pending::Binary}) {
    Pending p;
    p.beginRepeaterLogin(hub, first, 0, 500);
    p.begin(kind, hub, 42, 1, 500);
    p.cancelLogin(hub);
    EXPECT_EQ(Pending::None, p.take(hub, 42, admin, 16, 2));
    EXPECT_EQ(Pending::None, p.take(hub, 42, admin, 15, 3));
    EXPECT_EQ(kind, p.take(hub, 42, response, sizeof(response), 4));
    p.beginRepeaterLogin(hub, retry, 5, 500);
    EXPECT_EQ(Pending::None, p.take(hub, 44, legacy, 13, 6));
    EXPECT_EQ(Pending::Login, p.take(hub, 43, guest, 16, 7));
  }
}
TEST(YlgrLogin, LegacyClockMayRestartAfterQuietInterval) {
  Pending p;
  p.beginRepeaterLogin(hub, first, 100, 500);
  EXPECT_EQ(Pending::Login, p.take(hub, 100000, legacy, 13, 110));
  p.beginRepeaterLogin(hub, retry, 60100, 500);
  EXPECT_EQ(Pending::Login, p.take(hub, 161, legacy, 13, 60110));
}

TEST(YlgrLogin, BinaryOwnerNameWithLettersDoesNotMatchLogin) {
  Pending p;
  const uint8_t owner[16] = {42,0,0,0,0,0x23,1,0x6B,'1','2','3','4','5','Y','L','\n'};
  p.begin(Pending::Binary, hub, 42, 0, 100);
  EXPECT_EQ(Pending::Binary, p.take(hub, 42, owner, sizeof(owner), 1));
}
}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
