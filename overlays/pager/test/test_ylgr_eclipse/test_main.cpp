#include <gtest/gtest.h>
#include "../../examples/companion_radio/ui-new/EclipseMotion.h"

namespace {

TEST(YlgrEclipse, TurnsFromC3ToC4AndRevealsText) {
  EXPECT_EQ(0, eclipse::pose(0));
  EXPECT_EQ(90u, eclipse::nextFrame(0));
  for (uint8_t i = 1; i <= 9; ++i) {
    const uint32_t start = 90 + (i - 1) * 70;
    EXPECT_EQ(i - 1, eclipse::pose(start - 1));
    EXPECT_EQ(1u, eclipse::nextFrame(start - 1));
    EXPECT_EQ(i, eclipse::pose(start));
    EXPECT_EQ(70u, eclipse::nextFrame(start));
  }
  EXPECT_EQ(1u, eclipse::nextFrame(229));
  EXPECT_EQ(1u, eclipse::nextFrame(439));
  EXPECT_EQ(10, eclipse::pose(720));
  EXPECT_EQ(450u, eclipse::nextFrame(720));
}

TEST(YlgrEclipse, BlinkAndEarTwitchCanBeSampledAfterMissedFrames) {
  EXPECT_EQ(10, eclipse::pose(1169));
  EXPECT_EQ(11, eclipse::pose(1170));
  EXPECT_EQ(60u, eclipse::nextFrame(1170));
  EXPECT_EQ(12, eclipse::pose(1230));
  EXPECT_EQ(1u, eclipse::nextFrame(1309));
  EXPECT_EQ(11, eclipse::pose(1310));
  EXPECT_EQ(60u, eclipse::nextFrame(1310));
  EXPECT_EQ(10, eclipse::pose(1370));
  EXPECT_EQ(470u, eclipse::nextFrame(1370));
  EXPECT_EQ(13, eclipse::pose(1840));
  EXPECT_EQ(13, eclipse::pose(1939));
  EXPECT_EQ(1u, eclipse::nextFrame(1939));
  EXPECT_EQ(10, eclipse::pose(1940));
}

TEST(YlgrEclipse, RestoresHomeTextBeforeTurningBackToC3) {
  EXPECT_EQ(980u, eclipse::nextFrame(1940));
  EXPECT_EQ(1u, eclipse::nextFrame(2919));
  EXPECT_EQ(10, eclipse::pose(2920));
  EXPECT_EQ(120u, eclipse::nextFrame(2920));
  EXPECT_EQ(10, eclipse::pose(3039));
  for (uint8_t i = 0; i < 9; ++i) {
    const uint32_t start = 3040 + i * 80;
    EXPECT_EQ(9 - i, eclipse::pose(start));
    EXPECT_EQ(80u, eclipse::nextFrame(start));
    EXPECT_EQ(9 - i, eclipse::pose(start + 79));
    EXPECT_EQ(1u, eclipse::nextFrame(start + 79));
  }
  EXPECT_EQ(0, eclipse::pose(3760));
  EXPECT_EQ(0u, eclipse::nextFrame(3760));
  EXPECT_EQ(0, eclipse::pose(UINT32_MAX));
  EXPECT_EQ(0u, eclipse::nextFrame(UINT32_MAX));
}

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
