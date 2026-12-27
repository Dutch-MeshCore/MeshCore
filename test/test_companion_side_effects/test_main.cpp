#include <gtest/gtest.h>
#include "../../examples/companion_radio/CompanionSideEffects.h"

TEST(SideEffects, OthersGetAnExistingPush) {
  EXPECT_EQ(0x80, companionPushForOthers(9, false));
  EXPECT_EQ(0x81, companionPushForOthers(9, true));
  EXPECT_EQ(0x81, companionPushForOthers(13, true));
  EXPECT_EQ(0x8F, companionPushForOthers(15, true));
  for (int c : {8, 11, 12, 14, 18, 24, 32, 38}) EXPECT_EQ(0, companionPushForOthers(c, true)) << c;
}

TEST(SideEffects, RunningListStepsBack) {
  EXPECT_EQ(4, companionListStepAfter(15, 5));
  EXPECT_EQ(0, companionListStepAfter(15, 0));
  EXPECT_EQ(0, companionListStepAfter(24, 5));
  EXPECT_EQ(5, companionListStepAfter(9, 5));
}

TEST(SideEffects, SlotOfACommandThatSendsToAChannel) {
  const uint8_t text[] = {3, 0, 12, 1, 2, 3, 4};
  const uint8_t data[] = {62, 7, 0xFF, 1, 0};
  const uint8_t other[] = {32, 7, 0};
  EXPECT_EQ(12, companionSendsToSlot(text, sizeof(text)));
  EXPECT_EQ(7, companionSendsToSlot(data, sizeof(data)));
  EXPECT_EQ(-1, companionSendsToSlot(other, sizeof(other)));
  EXPECT_EQ(-1, companionSendsToSlot(text, 2));
  EXPECT_EQ(-1, companionSendsToSlot(data, 1));
  EXPECT_EQ(-1, companionSendsToSlot(text, 0));
}

TEST(SideEffects, ChangedSlotIsRefusedUntilReadAgain) {
  CompanionChannelGuard<4, 40> g;
  g.changed(39, 0);
  EXPECT_FALSE(g.stale(0, 39)); EXPECT_TRUE(g.stale(1, 39)); EXPECT_FALSE(g.stale(1, 38));
  g.known(1, 39); EXPECT_FALSE(g.stale(1, 39));
  g.changed(3, 0); g.forget(1); EXPECT_FALSE(g.stale(1, 3));
  EXPECT_FALSE(g.stale(1, 200));
}

TEST(SideEffects, SettingASlotYourselfEndsTheRefusal) {
  CompanionChannelGuard<4, 40> g;
  g.changed(5, 0);
  g.changed(5, 1);
  EXPECT_TRUE(g.stale(0, 5)); EXPECT_FALSE(g.stale(1, 5)); EXPECT_TRUE(g.stale(2, 5));
  g.forget(2);
  EXPECT_FALSE(g.stale(2, 5)); EXPECT_TRUE(g.stale(0, 5)); EXPECT_TRUE(g.stale(3, 5));
}

TEST(SideEffects, GuardIgnoresWhatIsOutsideItsRange) {
  CompanionChannelGuard<2, 8> g;
  g.changed(-1, 0); g.changed(8, 0); g.known(-1, 0); g.known(0, 8); g.forget(2);
  EXPECT_FALSE(g.stale(1, -1)); EXPECT_FALSE(g.stale(1, 8)); EXPECT_FALSE(g.stale(2, 0));
  EXPECT_FALSE(g.stale(-1, 0));
  g.changed(0, -1);                            // changed by no client: stale for all
  EXPECT_TRUE(g.stale(0, 0)); EXPECT_TRUE(g.stale(1, 0));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
