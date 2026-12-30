#include <gtest/gtest.h>
#include "../../examples/companion_radio/YlgrDelivery.h"
#include "../../examples/companion_radio/YlgrPendingRequest.h"

namespace {
using ylgr::AckWindow;
using ylgr::Binding;
using ylgr::HubRequest;

TEST(YlgrDelivery, IncomingRecordsDoNotOwnTheDraft) {
  Binding slot = {{1,2,3,4,5,6,7}};
  const Binding first = slot;
  ylgr::ReplyTarget draft;
  draft.select(true, 0, slot);
  slot.id[6]++;  // ring slot reused, even with the same six-byte prefix
  EXPECT_TRUE(draft.direct);
  EXPECT_TRUE(draft.binding.matches(first.id));
  EXPECT_FALSE(draft.binding.matches(slot.id));
  EXPECT_FALSE(draft.channelMatches(0, first));
}

TEST(YlgrDelivery, SlotNumberAloneIsNotAChannelIdentity) {
  Binding stamp = {{1,2,3,4}};
  ylgr::ReplyTarget draft;
  draft.select(false, 2, stamp);
  EXPECT_TRUE(draft.channelMatches(2, stamp));
  EXPECT_FALSE(draft.channelMatches(1, stamp));
  stamp.id[31] ^= 1;
  EXPECT_FALSE(draft.channelMatches(2, stamp));
  draft.select(false, 0, Binding{});
  EXPECT_FALSE(draft.channelMatches(0, Binding{}));
}

TEST(YlgrDelivery, ZeroAndUnrelatedTokensNeverConfirm) {
  AckWindow tx;
  ASSERT_TRUE(tx.begin(0, 100, 3500));
  EXPECT_EQ(AckWindow::Missing, tx.state);
  EXPECT_FALSE(tx.receive(0, 150));
  ASSERT_TRUE(tx.begin(19, 200, 4000));
  EXPECT_FALSE(tx.begin(20, 300, 4000));
  EXPECT_FALSE(tx.receive(20, 400));
  EXPECT_TRUE(tx.receive(19, 480));
  EXPECT_EQ(280u, tx.rtt);
  EXPECT_FALSE(tx.receive(19, 481));
}

TEST(YlgrDelivery, LateFirstOrSecondAckCompletesOnceAcrossWrap) {
  for (auto ack : {11u, 22u}) {
    AckWindow tx;
    const uint32_t base = UINT32_MAX - 1000;
    tx.begin(11, base, 3100);
    EXPECT_FALSE(tx.expired(base + 3099));
    ASSERT_TRUE(tx.expired(base + 3100));
    tx.retried(22, base + 3100, 4000);
    EXPECT_FALSE(tx.begin(33, base + 3200, 0));
    EXPECT_TRUE(tx.receive(ack, base + 3700));
    EXPECT_EQ(3700u, tx.rtt);
    EXPECT_EQ(AckWindow::Delivered, tx.state);
    EXPECT_FALSE(tx.receive(ack == 11 ? 22 : 11, base + 3800));
  }
}

TEST(YlgrDelivery, FailedRetryKeepsOriginalUntilDeadline) {
  AckWindow tx;
  tx.begin(88, 0, 0);
  ASSERT_TRUE(tx.expired(6000));
  tx.retried(0, 6000, 0);
  EXPECT_FALSE(tx.receive(0, 6200));
  EXPECT_TRUE(tx.receive(88, 6300));
  tx.begin(33, 6400, 0);
  tx.retried(44, 12400, 0);
  EXPECT_FALSE(tx.receive(33, 19400));
  EXPECT_EQ(AckWindow::Missing, tx.state);
  EXPECT_FALSE(tx.busy());
}

TEST(YlgrDelivery, LocalTrafficCannotEvictPhoneOrReuseItsContactSlot) {
  ylgr::AckLedger<8> phone;
  ylgr::AckLedger<12> pager;
  Binding dest = {{0x12}};
  uint32_t elapsed = 0;
  phone.record(1, UINT32_MAX - 20, dest.id);
  EXPECT_TRUE(phone.contains(1));
  EXPECT_FALSE(pager.contains(1));
  dest.id[0] = 0x34;
  for (int i = 0; i < 18; ++i) pager.record(i + 10, i, dest.id);
  EXPECT_FALSE(phone.take(0, 5, elapsed));
  EXPECT_FALSE(phone.take(20, 5, elapsed));
  EXPECT_FALSE(pager.take(1, 5, elapsed));
  auto key = phone.take(1, 5, elapsed);
  ASSERT_TRUE(key != nullptr);
  EXPECT_EQ(0x12, key[0]);
  EXPECT_EQ(26u, elapsed);
  EXPECT_FALSE(phone.contains(1));
  EXPECT_FALSE(phone.take(1, 6, elapsed));
}

TEST(YlgrDelivery, StatusInEitherOrderWithPhoneAndPager) {
  using Request = YlgrPendingRequest;
  Binding peer = {{1,2,3,4,5,6,7}}, other = peer;
  other.id[31] = 1;
  uint8_t bytes[56] = {};
  for (bool phoneFirst : {true, false}) {
    Request phone;
    HubRequest screen;
    phone.begin(Request::Status, peer.id, 100, 10, 6000);
    screen.start(peer.id, 101, 10);
    EXPECT_FALSE(screen.accept(other.id, 101, 15, 6000));
    EXPECT_FALSE(screen.accept(peer.id, 100, 15, 6000));
    for (uint32_t tag : {phoneFirst ? 100u : 101u, phoneFirst ? 101u : 100u}) {
      auto matched = phone.take(peer.id, tag, bytes, sizeof(bytes), 50);
      if (tag == 100) EXPECT_EQ(Request::Status, matched);
      else {
        EXPECT_EQ(Request::None, matched);
        EXPECT_TRUE(screen.accept(peer.id, tag, 50, 6000));
      }
    }
    EXPECT_FALSE(screen.pending);
    EXPECT_FALSE(screen.accept(peer.id, 101, 80, 6000));
  }
}

TEST(YlgrDelivery, RecentRepliesStayBoundAcrossPinChanges) {
  HubRequest screen;
  Binding a = {{1}}, b = a, stranger = a;
  b.id[31] = 2;
  stranger.id[31] = 3;
  const uint32_t t = UINT32_MAX - 100;
  screen.start(a.id, 12, t);
  screen.pending = false;
  screen.start(b.id, 12, t + 200);
  EXPECT_TRUE(screen.owns(a.id, 12, t + 201));
  EXPECT_FALSE(screen.owns(stranger.id, 12, t + 201));
  EXPECT_FALSE(screen.accept(a.id, 12, t + 201, 6000));
  EXPECT_TRUE(screen.accept(b.id, 12, t + 202, 6000));
  screen.start(a.id, 13, t + 300);
  screen.start(b.id, 14, t + 400);
  EXPECT_TRUE(screen.owns(a.id, 12, t + 59999));
  EXPECT_FALSE(screen.owns(a.id, 12, t + 60000));
  EXPECT_TRUE(screen.owns(b.id, 12, t + 60000));
  screen.start(a.id, 15, t + 60001);
  EXPECT_FALSE(screen.owns(a.id, 12, t + 60002));
  EXPECT_TRUE(screen.owns(b.id, 12, t + 60002));
}

TEST(YlgrDelivery, OnlyTheCurrentCliReplyCanCompleteTheRequest) {
  HubRequest command;
  Binding peer = {{5}}, other = {{6}};
  const uint32_t t = UINT32_MAX - 100;
  const uint16_t token = ylgr::cliToken(117);
  const char reply[] = {char(token >> 8), char(token), '|', 'O', 'K', 0};
  command.start(peer.id, token, t);
  for (auto text : {"", "X", "ZZ", "OK", "01|OK"}) {
    EXPECT_FALSE(command.accept(peer.id, ylgr::replyToken(text), t + 5, 8000));
  }
  EXPECT_FALSE(command.accept(other.id, token, t + 10, 8000));
  EXPECT_FALSE(command.accept(peer.id, ylgr::cliToken(116), t + 10, 8000));
  EXPECT_TRUE(command.accept(peer.id, ylgr::replyToken(reply), t + 200, 8000));
  EXPECT_FALSE(command.accept(peer.id, token, t + 201, 8000));
  command.start(peer.id, token, t);
  EXPECT_FALSE(command.accept(peer.id, token, t + 8000, 8000));
  command.start(peer.id, token + 1, t + 8100);
  EXPECT_TRUE(command.owns(peer.id, token, t + 8200));
  EXPECT_FALSE(command.owns(other.id, token, t + 8200));
  EXPECT_FALSE(command.owns(peer.id, token, t + 60000));
  EXPECT_FALSE(command.accept(peer.id, token, t + 8200, 8000));
  EXPECT_TRUE(command.accept(peer.id, token + 1, t + 8200, 8000));
}
} // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
