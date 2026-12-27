#include <gtest/gtest.h>
#include "../../examples/companion_radio/YlgrHub.h"
#include "../../examples/companion_radio/YlgrPendingRequest.h"

namespace {
using namespace ylgr;
const uint8_t hub[PUB_KEY_SIZE] = {1, 2, 3, 4, 5, 6, 7};
const uint8_t other[PUB_KEY_SIZE] = {1, 2, 3, 4, 5, 6, 8};
const uint8_t admin[13] = {1, 0, 0, 0, 0, 0, 1, 3, 2, 3, 4, 5, 8};

TEST(YlgrHub, BuildAndExplicitNoneAreDifferentAcrossBoots) {
  HubPin saved, loaded;
  uint8_t bytes[HubPin::Size];
  EXPECT_EQ(HubPin::Build, saved.mode);
  for (auto mode : {HubPin::Selected, HubPin::None, HubPin::Build}) {
    saved.mode = mode;
    saved.key = {};
    if (mode == HubPin::Selected) memcpy(saved.key.id, hub, PUB_KEY_SIZE);
    saved.encode(bytes);
    ASSERT_TRUE(loaded.decode(bytes, sizeof(bytes)));
    EXPECT_EQ(mode, loaded.mode);
    EXPECT_EQ(mode == HubPin::Selected, loaded.key.matches(hub));
    EXPECT_FALSE(loaded.key.matches(other));
  }
}

TEST(YlgrHub, CorruptPinDoesNotSelectTheDefaultOrAnotherContact) {
  HubPin pin;
  uint8_t bytes[HubPin::Size];
  pin.mode = HubPin::Selected;
  pin.encode(bytes);
  EXPECT_FALSE(pin.decode(bytes, sizeof(bytes))); // zero identity
  pin.mode = HubPin::Selected;
  memcpy(pin.key.id, hub, PUB_KEY_SIZE);
  pin.encode(bytes);
  EXPECT_FALSE(pin.decode(bytes, sizeof(bytes) - 1));
  for (auto& b : bytes) {
    b ^= 1;
    EXPECT_FALSE(pin.decode(bytes, sizeof(bytes)));
    EXPECT_EQ(HubPin::None, pin.mode);
    EXPECT_FALSE(pin.key.present());
    b ^= 1;
  }
}

TEST(YlgrHub, AdminOnlyForMatchingConfirmedLoginUntilLogoutOrRetry) {
  HubAccess access;
  YlgrPendingRequest request;
  using P = YlgrPendingRequest;
  auto receive = [&](const uint8_t* key, const uint8_t* data, uint8_t len, uint32_t now) {
    if (request.take(key, 1, data, len, now) == P::Login) access.matched(key, data, len);
  };
  EXPECT_EQ(HubAccess::Unknown, access.forPeer(hub));
  access.begin(hub);
  request.begin(P::Login, hub, 0, 1, 100);
  receive(other, admin, sizeof(admin), 10);
  receive(hub, admin, 8, 20);
  EXPECT_EQ(HubAccess::Unknown, access.forPeer(hub));
  receive(hub, admin, sizeof(admin), 30);
  EXPECT_EQ(HubAccess::Admin, access.forPeer(hub));
  EXPECT_EQ(HubAccess::Unknown, access.forPeer(other));
  access.begin(hub);
  request.begin(P::Login, hub, 0, 100, 100);
  receive(hub, admin, sizeof(admin), 200);
  EXPECT_EQ(HubAccess::Unknown, access.forPeer(hub));
  access.begin(hub);
  request.begin(P::Login, hub, 0, 201, 100);
  access.revoke(hub);
  receive(hub, admin, sizeof(admin), 210);
  EXPECT_EQ(HubAccess::Unknown, access.forPeer(hub));
}

TEST(YlgrHub, GuestLegacyAndInconsistentPermissionsCannotUseCLI) {
  HubAccess access;
  uint8_t guest[13] = {};
  const uint8_t legacy[6] = {0, 0, 0, 0, 'O', 'K'};
  access.begin(hub);
  access.matched(hub, guest, sizeof(guest));
  EXPECT_EQ(HubAccess::Guest, access.forPeer(hub));
  guest[6] = 1;
  access.begin(hub);
  access.matched(hub, guest, sizeof(guest));
  EXPECT_NE(HubAccess::Admin, access.forPeer(hub));
  access.begin(hub);
  access.matched(hub, legacy, sizeof(legacy));
  EXPECT_NE(HubAccess::Admin, access.forPeer(hub));
}

TEST(YlgrHub, CoverageUsesOnlyLocalSamplesAndFreezesAfterStop) {
  CoverageWalk walk;
  walk.begin(0);
  walk.sentAt(0);
  walk.reply(5, CoverageWalk::localRSSI(0));
  EXPECT_EQ(1, walk.replies);
  EXPECT_EQ(0, walk.weakest);
  EXPECT_EQ(0, CoverageWalk::localRSSI(-999));
  EXPECT_EQ(0, CoverageWalk::localRSSI(1));
  for (int i = 1; i < 3; ++i) {
    walk.sentAt(15000*i);
    walk.reply(15000*i + 10, CoverageWalk::localRSSI(-85 - 5*i));
  }
  walk.sentAt(45000);
  walk.stop(true);
  walk.reply(45100, -60);
  EXPECT_TRUE(walk.interrupted);
  EXPECT_EQ(4, walk.sent);
  EXPECT_EQ(3, walk.replies);
  EXPECT_EQ(-95, walk.weakest);
  EXPECT_EQ(-90, walk.strongest);
  EXPECT_FALSE(walk.due(60000));
}

TEST(YlgrHub, IntervalAndHardDeadlineSurviveClockWrap) {
  CoverageWalk walk;
  const uint32_t start = UINT32_MAX - 10000;
  walk.begin(start);
  walk.sentAt(start);
  EXPECT_FALSE(walk.due(start + 14999));
  for (unsigned i = 1; i < 120; ++i) {
    const uint32_t now = start + i*15000;
    ASSERT_TRUE(walk.due(now));
    walk.sentAt(now);
  }
  EXPECT_FALSE(walk.due(start + 1800000));
  EXPECT_TRUE(walk.expired(start + 1800000));
  walk.reply(start + 1800000, -85);
  walk.stop(false);
  EXPECT_EQ(120, walk.sent);
  EXPECT_EQ(0, walk.replies);
  walk.begin(42);
  EXPECT_EQ(0, walk.sent);
  EXPECT_FALSE(walk.interrupted);
}
}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
