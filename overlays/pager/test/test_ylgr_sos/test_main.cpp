#include <gtest/gtest.h>
#include <functional>
#include "../../examples/companion_radio/YlgrSos.h"

namespace {

struct FakeQueue {
  int calls = 0;
  bool accept = true;
  bool operator()(const uint8_t* key, uint8_t round, uint32_t& ack) {
    ++calls;
    ack = 100 * (round + 1) + key[PUB_KEY_SIZE - 1];
    return accept;
  }
};

TEST(YlgrSos, NoFavouritesNeedsAQueuedChannelPacket) {
  YlgrSos sos;
  ASSERT_TRUE(sos.prepare());
  EXPECT_FALSE(sos.begin(0, false, false));
  EXPECT_FALSE(sos.channelQueued());
  EXPECT_FALSE(sos.busy());
  ASSERT_TRUE(sos.prepare());
  EXPECT_TRUE(sos.begin(10, true, false));
  EXPECT_TRUE(sos.channelQueued());
  EXPECT_FALSE(sos.active());
  EXPECT_FALSE(sos.prepare());  // TX is still pending
  EXPECT_FALSE(sos.restoreEco(11, false, false));
  EXPECT_TRUE(sos.restoreEco(12, true, false));
  EXPECT_FALSE(sos.restoreEco(13, true, false));
  EXPECT_TRUE(sos.prepare());
}

TEST(YlgrSos, FullKeysLateAckAndOnlyUnconfirmedTargetsRetried) {
  YlgrSos sos;
  uint8_t key[PUB_KEY_SIZE] = {};
  for (uint8_t i = 1; i <= 4; ++i) {
    key[PUB_KEY_SIZE - 1] = i;
    sos.addTarget(key);
  }
  ASSERT_EQ(3, sos.total());
  ASSERT_TRUE(sos.begin(0, true, false));
  FakeQueue queue;
  EXPECT_EQ(3, sos.sendRound(0, std::ref(queue)));
  EXPECT_TRUE(sos.takeAck(101, 100));
  EXPECT_FALSE(sos.takeAck(101, 101));
  EXPECT_FALSE(sos.prepare());
  EXPECT_FALSE(sos.restoreEco(1000, true, false));
  EXPECT_EQ(0, sos.sendRound(29999, std::ref(queue)));
  EXPECT_EQ(2, sos.sendRound(30000, std::ref(queue)));
  EXPECT_FALSE(sos.takeAck(201, 30000));
  EXPECT_TRUE(sos.takeAck(102, 30000));
  EXPECT_FALSE(sos.takeAck(202, 30000));
  EXPECT_TRUE(sos.takeAck(203, 30000));
  EXPECT_EQ(3, sos.acked());
  EXPECT_FALSE(sos.active());
  EXPECT_FALSE(sos.prepare());
  EXPECT_TRUE(sos.restoreEco(30001, true, false));
  EXPECT_FALSE(sos.takeAck(103, 30001));
  EXPECT_FALSE(sos.finishIfExpired(90000));
  EXPECT_EQ(5, queue.calls);
}

TEST(YlgrSos, FailedFirstQueueRetriesAcrossClockWrapAndTimesOutOnce) {
  YlgrSos sos;
  uint8_t key[PUB_KEY_SIZE] = {};
  sos.addTarget(key);
  const uint32_t start = UINT32_MAX - 10000;
  ASSERT_TRUE(sos.begin(start, false, false));
  FakeQueue queue;
  queue.accept = false;
  EXPECT_EQ(0, sos.sendRound(start, std::ref(queue)));
  EXPECT_FALSE(sos.channelQueued());
  EXPECT_FALSE(sos.directQueued());
  EXPECT_TRUE(sos.active());
  EXPECT_FALSE(sos.takeAck(100, start));
  EXPECT_FALSE(sos.takeAck(0, start));
  EXPECT_FALSE(sos.prepare());
  queue.accept = true;
  EXPECT_EQ(1, sos.sendRound(start + 30000, std::ref(queue)));
  EXPECT_TRUE(sos.directQueued());
  EXPECT_EQ(1, sos.sendRound(start + 60000, std::ref(queue)));
  EXPECT_FALSE(sos.finishIfExpired(start + 89999));
  EXPECT_FALSE(sos.takeAck(200, start + 90000));
  EXPECT_TRUE(sos.finishIfExpired(start + 90000));
  EXPECT_FALSE(sos.finishIfExpired(start + 90001));
  EXPECT_FALSE(sos.takeAck(200, start + 90001));
  EXPECT_FALSE(sos.restoreEco(start + 149999, false, false));
  EXPECT_TRUE(sos.restoreEco(start + 150000, false, false));
  EXPECT_FALSE(sos.busy());
  EXPECT_EQ(3, queue.calls);
}

TEST(YlgrSos, EveryQueueAttemptFails) {
  YlgrSos sos;
  uint8_t key[PUB_KEY_SIZE] = {};
  sos.addTarget(key);
  ASSERT_TRUE(sos.begin(0, false, false));
  FakeQueue queue;
  queue.accept = false;
  for (uint32_t t = 0; t <= 90000; t += 30000) EXPECT_EQ(0, sos.sendRound(t, std::ref(queue)));
  EXPECT_EQ(3, queue.calls);
  EXPECT_TRUE(sos.finishIfExpired(90000));
  EXPECT_FALSE(sos.directQueued());
  EXPECT_TRUE(sos.restoreEco(90000, true, false));
}

TEST(YlgrSos, ExistingAndNewTurboPreferenceSurviveImmediateAck) {
  for (bool turbo : {false, true}) {
    YlgrSos sos;
    uint8_t key[PUB_KEY_SIZE] = {};
    sos.addTarget(key);
    EXPECT_EQ(!turbo, sos.begin(0, false, turbo));
    EXPECT_EQ(1, sos.sendRound(0, FakeQueue()));
    ASSERT_TRUE(sos.takeAck(100, 1));
    EXPECT_FALSE(sos.restoreEco(1, true, true));
    EXPECT_FALSE(sos.busy());
    EXPECT_EQ(0, sos.sendRound(30000, FakeQueue()));
    ASSERT_TRUE(sos.prepare());
    EXPECT_EQ(0, sos.total());
    EXPECT_EQ(0, sos.acked());
    EXPECT_FALSE(sos.directQueued());
  }
}

TEST(YlgrSos, ZeroAndAmbiguousAcksNeverConfirmDelivery) {
  YlgrSos sos;
  uint8_t key[PUB_KEY_SIZE] = {};
  sos.addTarget(key);
  key[0] = 1;
  sos.addTarget(key);
  sos.begin(0, true, true);
  EXPECT_EQ(2, sos.sendRound(0, FakeQueue()));
  EXPECT_FALSE(sos.takeAck(100, 1));
  EXPECT_EQ(2, sos.sendRound(30000, [](const uint8_t*, uint8_t, uint32_t&) { return true; }));
  EXPECT_FALSE(sos.takeAck(0, 30001));
  EXPECT_EQ(0, sos.acked());
}

TEST(YlgrSos, ChannelOnlyTurboStillWaitsForTxAndReleasesAtTheBound) {
  YlgrSos sos;
  EXPECT_FALSE(sos.begin(0, true, true));
  EXPECT_FALSE(sos.prepare());
  EXPECT_FALSE(sos.restoreEco(100, false, true));
  EXPECT_FALSE(sos.prepare());
  EXPECT_FALSE(sos.restoreEco(101, true, true));
  EXPECT_TRUE(sos.prepare());
  ASSERT_TRUE(sos.begin(0, true, false));
  EXPECT_FALSE(sos.restoreEco(149999, false, false));
  EXPECT_TRUE(sos.restoreEco(150000, false, false));
  EXPECT_TRUE(sos.prepare());
}

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
