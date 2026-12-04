#include <gtest/gtest.h>
#include "../../examples/simple_repeater/BatteryGate.h"

// Unit tests for the repeater battery gate: the hysteresis + debounce state
// machine that decides when the repeater stops relaying other nodes' traffic
// on a low battery and when it starts again. Readings and time are injected,
// so these need no board or radio.

static const uint16_t CUT = 3400;
static const uint16_t RESUME = 3600;
static const uint8_t N = BatteryGate::DEBOUNCE_SAMPLES;

// Feeds `count` identical readings, one second apart, starting at `t`.
// Returns the time after the last sample.
static uint32_t feed(BatteryGate& g, uint16_t mv, int count, uint32_t t = 0) {
  for (int i = 0; i < count; i++) g.sample(mv, CUT, RESUME, t++);
  return t;
}

TEST(BatteryGate, StartsForwarding) {
  BatteryGate g;
  EXPECT_FALSE(g.isSuspended());
  EXPECT_EQ(g.suspendCount(), 0u);
  EXPECT_EQ(g.blockedCount(), 0u);
  EXPECT_FALSE(g.hasReading());
}

TEST(BatteryGate, GoodBatteryNeverSuspends) {
  BatteryGate g;
  feed(g, 4100, 100);
  EXPECT_FALSE(g.isSuspended());
  EXPECT_TRUE(g.hasReading());
  EXPECT_EQ(g.lastMilliVolts(), 4100);
}

TEST(BatteryGate, SuspendsOnlyAfterDebounceSamplesBelowCut) {
  BatteryGate g;
  uint32_t t = 0;
  for (int i = 0; i < N - 1; i++) {
    EXPECT_EQ(g.sample(3300, CUT, RESUME, t++), BatteryGate::NO_CHANGE);
    EXPECT_FALSE(g.isSuspended()) << "suspended after only " << (i + 1) << " low readings";
  }
  EXPECT_EQ(g.sample(3300, CUT, RESUME, t++), BatteryGate::SUSPENDED);
  EXPECT_TRUE(g.isSuspended());
  EXPECT_EQ(g.suspendCount(), 1u);
}

TEST(BatteryGate, ReadingExactlyAtCutIsNotLow) {
  BatteryGate g;
  feed(g, CUT, 100);
  EXPECT_FALSE(g.isSuspended());
}

// A TX sag or load dip: a short run of low readings followed by a normal one
// must restart the count, however often it happens.
TEST(BatteryGate, ShortDipsDoNotSuspend) {
  BatteryGate g;
  uint32_t t = 0;
  for (int round = 0; round < 50; round++) {
    t = feed(g, 3200, N - 1, t);
    t = feed(g, 3900, 1, t);
  }
  EXPECT_FALSE(g.isSuspended());
  EXPECT_EQ(g.suspendCount(), 0u);
}

TEST(BatteryGate, ReadingInsideHysteresisBandResetsLowCount) {
  BatteryGate g;
  uint32_t t = feed(g, 3300, N - 1);
  t = feed(g, 3500, 1, t);           // between cut and resume
  t = feed(g, 3300, N - 1, t);
  EXPECT_FALSE(g.isSuspended());
  feed(g, 3300, 1, t);
  EXPECT_TRUE(g.isSuspended());
}

TEST(BatteryGate, StaysSuspendedInsideHysteresisBand) {
  BatteryGate g;
  uint32_t t = feed(g, 3300, N);
  ASSERT_TRUE(g.isSuspended());
  feed(g, 3550, 1000, t);            // above cut but below resume
  EXPECT_TRUE(g.isSuspended());
}

TEST(BatteryGate, ResumesOnlyAfterDebounceSamplesAtOrAboveResume) {
  BatteryGate g;
  uint32_t t = feed(g, 3300, N);
  ASSERT_TRUE(g.isSuspended());
  for (int i = 0; i < N - 1; i++) {
    EXPECT_EQ(g.sample(RESUME, CUT, RESUME, t++), BatteryGate::NO_CHANGE);
    EXPECT_TRUE(g.isSuspended());
  }
  EXPECT_EQ(g.sample(RESUME, CUT, RESUME, t++), BatteryGate::RESUMED);
  EXPECT_FALSE(g.isSuspended());
}

// Charging spikes (e.g. a solar panel lifting the terminal voltage for a moment)
// must not resume the repeater either.
TEST(BatteryGate, ShortRecoveryDoesNotResume) {
  BatteryGate g;
  uint32_t t = feed(g, 3300, N);
  for (int round = 0; round < 50; round++) {
    t = feed(g, 3800, N - 1, t);
    t = feed(g, 3500, 1, t);
  }
  EXPECT_TRUE(g.isSuspended());
}

TEST(BatteryGate, CountsEverySuspension) {
  BatteryGate g;
  uint32_t t = 0;
  for (int i = 0; i < 3; i++) {
    t = feed(g, 3300, N, t);
    t = feed(g, 3700, N, t);
  }
  EXPECT_FALSE(g.isSuspended());
  EXPECT_EQ(g.suspendCount(), 3u);
}

// A board without a battery reading reports 0 mV (or noise). It must never
// suspend, however long it runs.
TEST(BatteryGate, NoReadingNeverSuspends) {
  BatteryGate g;
  feed(g, 0, 1000);
  EXPECT_FALSE(g.isSuspended());
  EXPECT_FALSE(g.hasReading());
  feed(g, BatteryGate::MIN_VALID_MV - 1, 1000);
  EXPECT_FALSE(g.isSuspended());
  EXPECT_FALSE(g.hasReading());
}

TEST(BatteryGate, InvalidReadingBreaksLowRun) {
  BatteryGate g;
  uint32_t t = feed(g, 3300, N - 1);
  t = feed(g, 0, 1, t);
  feed(g, 3300, N - 1, t);
  EXPECT_FALSE(g.isSuspended());
}

// If the reading disappears while suspended the gate fails open: a repeater
// must not stay deaf because its battery sense line broke.
TEST(BatteryGate, LostReadingWhileSuspendedResumes) {
  BatteryGate g;
  uint32_t t = feed(g, 3300, N);
  ASSERT_TRUE(g.isSuspended());
  t = feed(g, 0, N - 1, t);
  EXPECT_TRUE(g.isSuspended());
  feed(g, 0, 1, t);
  EXPECT_FALSE(g.isSuspended());
}

TEST(BatteryGate, TimeInStateRestartsOnEachTransition) {
  BatteryGate g;
  g.reset(100);
  EXPECT_EQ(g.secondsInState(160), 60u);
  uint32_t t = feed(g, 3300, N, 200);      // suspends at t = 200 + N - 1
  EXPECT_EQ(g.secondsInState(t + 9), 10u);
  t = feed(g, 3700, N, t + 100);
  EXPECT_EQ(g.secondsInState(t - 1), 0u);  // resumed on that last sample
}

TEST(BatteryGate, BlockedCountsOnlyWhileSuspended) {
  BatteryGate g;
  EXPECT_TRUE(g.allowForward());
  EXPECT_EQ(g.blockedCount(), 0u);
  feed(g, 3300, N);
  EXPECT_FALSE(g.allowForward());
  EXPECT_FALSE(g.allowForward());
  EXPECT_EQ(g.blockedCount(), 2u);
}

TEST(BatteryGate, ResetLiftsTheGateButClearStatsKeepsState) {
  BatteryGate g;
  feed(g, 3300, N);
  g.allowForward();
  g.clearStats();
  EXPECT_TRUE(g.isSuspended());
  EXPECT_EQ(g.blockedCount(), 0u);
  EXPECT_EQ(g.suspendCount(), 0u);
  g.reset(0);
  EXPECT_FALSE(g.isSuspended());
  EXPECT_TRUE(g.allowForward());
}

// Thresholds are read per sample, so changing them takes effect on the next
// reading without resetting the debounce.
TEST(BatteryGate, ThresholdsAreTakenFromEachSample) {
  BatteryGate g;
  uint32_t t = 0;
  for (int i = 0; i < N; i++) g.sample(3500, 3600, 3800, t++);
  EXPECT_TRUE(g.isSuspended());
  for (int i = 0; i < N; i++) g.sample(3500, 3000, 3400, t++);
  EXPECT_FALSE(g.isSuspended());
}

TEST(BatteryGate, ValidThresholds) {
  EXPECT_TRUE(BatteryGate::validThresholds(3400, 3600));
  EXPECT_FALSE(BatteryGate::validThresholds(3600, 3600));
  EXPECT_FALSE(BatteryGate::validThresholds(3700, 3600));
  EXPECT_FALSE(BatteryGate::validThresholds(BatteryGate::MIN_CUT_MV - 1, 3600));
  EXPECT_FALSE(BatteryGate::validThresholds(3400, BatteryGate::MAX_RESUME_MV + 1));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
