#include <gtest/gtest.h>
#include "../../examples/companion_radio/YlgrPendingRequest.h"

namespace {
using Pending = YlgrPendingRequest;
const uint8_t hub[PUB_KEY_SIZE] = {1, 2, 3, 4, 5, 6, 7};
const uint8_t other[PUB_KEY_SIZE] = {1, 2, 3, 4, 5, 6, 8};
const uint8_t status[64] = {};

class FrozenClock : public mesh::RTCClock {
public:
  uint32_t getCurrentTime() override { return 100; }
  void setCurrentTime(uint32_t) override {}
};

TEST(YlgrRequests, ConcurrentStatusInOneRtcSecond) {
  FrozenClock clock;
  Pending pending;
  const auto phone = clock.getCurrentTimeUnique();
  const auto ui = clock.getCurrentTimeUnique();
  ASSERT_NE(phone, ui);
  pending.begin(Pending::Status, hub, phone, 0, 1000);
  EXPECT_EQ(Pending::None, pending.take(hub, phone, status, 16, 50));  // late login
  EXPECT_EQ(Pending::None, pending.take(hub, ui, status, sizeof(status), 100));
  EXPECT_EQ(Pending::None, pending.take(other, phone, status, sizeof(status), 150));
  EXPECT_EQ(Pending::None, pending.take(hub, phone, status, sizeof(status), 170, true));
  EXPECT_EQ(Pending::Status, pending.take(hub, phone, status, sizeof(status), 200));
  EXPECT_EQ(Pending::None, pending.take(hub, phone, status, sizeof(status), 300));
  EXPECT_EQ(Pending::None, pending.take(hub, ui, status, sizeof(status), 400));
}

TEST(YlgrRequests, ReplacedExpiredAndWrappedRequests) {
  Pending pending;
  pending.begin(Pending::Status, hub, 9, 0, 500);
  pending.begin(Pending::Status, hub, 10, 10, 500);
  EXPECT_EQ(Pending::None, pending.take(hub, 9, status, sizeof(status), 20));
  EXPECT_EQ(Pending::None, pending.take(hub, 10, status, sizeof(status), 510));
  pending.begin(Pending::Status, hub, 11, UINT32_MAX - 5, 10);
  EXPECT_EQ(Pending::Status, pending.take(hub, 11, status, sizeof(status), 3));
}

TEST(YlgrRequests, LoginUsesServerClockAndRejectsStatusAndProbe) {
  Pending pending;
  const uint8_t login[28] = {54, 0, 0, 0, 0, 0, 2, 0, 1, 2, 3, 4, 1};
  const uint8_t probe[16] = {0, 0, 0, 0, 1, 116};
  const uint8_t legacy[6] = {0, 0, 0, 0, 'O', 'K'};
  pending.begin(Pending::Login, hub, 0, 0, 500);
  EXPECT_EQ(Pending::None, pending.take(other, 50, login, sizeof(login), 1));
  EXPECT_EQ(Pending::None, pending.take(hub, 51, status, sizeof(status), 2));
  EXPECT_EQ(Pending::None, pending.take(hub, 52, probe, sizeof(probe), 3));
  EXPECT_EQ(Pending::None, pending.take(hub, 53, login, 7, 4));
  EXPECT_EQ(Pending::Login, pending.take(hub, 54, login, sizeof(login), 5));
  pending.begin(Pending::Login, hub, 0, 10, 500);
  EXPECT_EQ(Pending::Login, pending.take(hub, 55, legacy, sizeof(legacy), 11));
}

TEST(YlgrRequests, RejectsInvalidLoginWithoutConsumingTheRequest) {
  Pending pending;
  uint8_t data[16] = {};
  pending.begin(Pending::Login, hub, 0, 0, 500);
  EXPECT_EQ(Pending::None, pending.take(hub, 1, data, 12, 1));
  data[4] = 3;
  EXPECT_EQ(Pending::None, pending.take(hub, 2, data, 16, 2));
  data[4] = 0;
  data[6] = 3;
  EXPECT_EQ(Pending::None, pending.take(hub, 3, data, 16, 3));
  data[6] = 1;
  data[13] = 42;
  EXPECT_EQ(Pending::None, pending.take(hub, 4, data, 16, 4));
  data[13] = 0;
  EXPECT_EQ(Pending::Login, pending.take(hub, 5, data, 16, 5));
}

TEST(YlgrRequests, ZeroTagIsNotAnIdleMatchAndDiscoveryRequiresPath) {
  Pending pending;
  EXPECT_EQ(Pending::None, pending.take(hub, 0, status, sizeof(status), 1));
  for (auto kind : {Pending::Telemetry, Pending::Binary, Pending::Discovery}) {
    bool path = kind == Pending::Discovery;
    pending.begin(kind, hub, 0, 0, 500);
    EXPECT_EQ(Pending::None, pending.take(hub, 1, status, sizeof(status), 2, path));
    EXPECT_EQ(Pending::None, pending.take(other, 0, status, sizeof(status), 3, path));
    EXPECT_EQ(Pending::None, pending.take(hub, 0, status, sizeof(status), 4, !path));
    EXPECT_EQ(Pending::None, pending.take(hub, 0, status, 4, 5, path));
    EXPECT_EQ(kind, pending.take(hub, 0, status, sizeof(status), 6, path));
  }
}
}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
