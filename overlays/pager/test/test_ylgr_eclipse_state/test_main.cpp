#include <gtest/gtest.h>
#include "../../examples/companion_radio/ui-new/EclipseState.h"

TEST(EclipseState, DisabledScreenAndOtherPagesNeverPlay) {
  eclipse::Reaction r;
  EXPECT_FALSE(r.begin(0, false, true, false));
  EXPECT_FALSE(r.begin(1, true, false, false));
  EXPECT_FALSE(r.begin(2, true, true, true));
  EXPECT_EQ(UINT32_MAX, r.elapsed(500));
  EXPECT_FALSE(r.readIntent(500));
  EXPECT_TRUE(r.begin(500, true, true, false));
  EXPECT_EQ(10, eclipse::pose(r.elapsed(1220)));
  r.cancel();
  EXPECT_FALSE(r.readIntent(1300));
  EXPECT_EQ(UINT32_MAX, r.elapsed(1400));
}
TEST(EclipseState, RestartAndHoldAcrossWrap) {
  eclipse::Reaction r;
  const uint32_t base = UINT32_MAX - 1000;
  ASSERT_TRUE(r.begin(base-500, true, true, false));
  ASSERT_TRUE(r.begin(base, true, true, false));
  EXPECT_EQ(0, eclipse::pose(r.elapsed(base)));
  EXPECT_EQ(12, eclipse::pose(r.elapsed(base+1230)));
  EXPECT_EQ(1, eclipse::pose(r.elapsed(base+3759)));
  EXPECT_EQ(UINT32_MAX, r.elapsed(base+3760));
  EXPECT_TRUE(r.readIntent(base+3920));
  EXPECT_FALSE(r.readIntent(base+4000));
}
TEST(EclipseState, RollingReceiveWindowAndLongSleep) {
  eclipse::Activity a;
  a.update(0,0);
  EXPECT_EQ(UINT32_MAX,a.age(900));
  a.update(900,2);
  a.update(1100,3);
  EXPECT_EQ(3u,a.packets());
  a.update(60000,3);
  EXPECT_EQ(1u,a.packets());
  a.update(61000,3);
  EXPECT_EQ(0u,a.packets());
  a.update(900000,4);
  EXPECT_EQ(1u,a.packets());
  EXPECT_EQ(12u,a.age(912000));
  a.update(913000,0);
  EXPECT_EQ(UINT32_MAX,a.age(913000));
  EXPECT_EQ(0u,a.packets());
}
TEST(EclipseState, TrafficDuringMillisWrap) {
  eclipse::Activity a;
  a.update(UINT32_MAX-400,3);
  a.update(1120,3);
  EXPECT_EQ(1u,a.age(1120));
  EXPECT_EQ(3u,a.packets());
  a.update(62000,4);
  EXPECT_EQ(1u,a.packets());
}
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
