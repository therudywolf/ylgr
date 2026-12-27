#include <gtest/gtest.h>
#include "../../examples/companion_radio/ui-new/PagerModes.h"
#include "../../examples/companion_radio/YlgrTrace.h"

using namespace ylgr;

TEST(PagerModes, EveryProfileCyclesOnceThroughAllSevenPages) {
  for (uint8_t raw = 0; raw < ProfileCount; ++raw) {
    auto mode = profile(raw);
    bool seen[Count] = {};
    auto current = FIRST;
    for (uint8_t i = 0; i < PageCount; ++i) {
      ASSERT_LT(current, Count);
      ASSERT_FALSE(seen[current]);
      seen[current] = true;
      EXPECT_EQ(i, positionOf(mode, current));
      current = nextPage(mode, current);
    }
    EXPECT_EQ(FIRST, current);
    EXPECT_EQ(MENU, pageAt(mode, PageCount - 1));
    EXPECT_FALSE(seen[HUB]);
    EXPECT_FALSE(seen[SYS]);
    EXPECT_EQ(TOOLS, nextPage(mode, HUB));
    EXPECT_EQ(MENU, nextPage(mode, SYS));
  }
}

TEST(PagerModes, PrioritiesAndInvalidSettings) {
  EXPECT_EQ(Phone, profile(0xff));
  EXPECT_EQ(Phone, profile(ProfileCount));
  EXPECT_EQ(CHANNELS, pageAt(Phone, 2));
  EXPECT_EQ(CONTACTS, pageAt(Standalone, 2));
  EXPECT_EQ(AIR, nextPage(Coverage, FIRST));
  EXPECT_EQ(TOOLS, nextPage(Coverage, AIR));
  for (auto mode : {Phone, Standalone, Coverage}) {
    EXPECT_EQ(Shortcut::Read, shortcut(mode, true, true));
    EXPECT_EQ(Shortcut::Read, shortcut(mode, true, false));
  }
  EXPECT_EQ(Shortcut::Contacts, shortcut(Standalone, false, false));
  EXPECT_EQ(Shortcut::Hub, shortcut(Phone, false, true));
  EXPECT_EQ(Shortcut::Walk, shortcut(Coverage, false, true));
  EXPECT_EQ(Shortcut::Pin, shortcut(Coverage, false, false));
  EXPECT_EQ(Shortcut::Pin, shortcut(Phone, false, false));
}

TEST(PagerModes, ProbeNeedsOwnTagAndLiveWindowAcrossUptimeWrap) {
  EXPECT_FALSE(traceMatches(22, 23, 100, 110));
  EXPECT_TRUE(traceMatches(22, 22, 100, 7100));
  EXPECT_FALSE(traceMatches(22, 22, 100, 7101));
  EXPECT_TRUE(traceMatches(22, 22, UINT32_MAX - 100, 6899));
  EXPECT_FALSE(traceMatches(22, 22, UINT32_MAX - 100, 6900));
}

int main(int argc, char **argv) {
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
