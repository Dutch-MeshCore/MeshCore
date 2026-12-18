#include <gtest/gtest.h>

#include <string>

// Header-only daily budget behind `filter whitelist limit`: the per-byte
// counting, the daily check and its guards against clock corrections.
#include "../../examples/simple_repeater/ChannelBudget.h"

namespace {

const uint32_t HOUR = 3600;
const uint32_t HOUR_MS = 3600UL * 1000UL;
// 11 Jan 2026 00:00 UTC: a set clock, exactly on a midnight.
const uint32_t MIDNIGHT = 1767225600UL + 10UL * 86400UL;

// A budget with a clock and an uptime that move together unless a test makes
// the clock jump.
struct Sim {
  ChannelBudget b;
  uint32_t ms = 5000;
  uint32_t epoch;
  uint8_t hour = 0;
  uint16_t limit = 3;

  explicit Sim(uint32_t start_epoch) : epoch(start_epoch) { b.start(ms, epoch); }

  // Moves both clocks on; true when a check ran on the way (ticked every 10 min).
  bool advance(uint32_t hours) {
    bool ran = false;
    for (uint32_t i = 0; i < hours * 6; i++) {
      ms += 600UL * 1000UL;
      if (epoch != 0) epoch += 600;
      if (b.tick(ms, epoch, hour, limit)) ran = true;
    }
    return ran;
  }

  bool send(uint8_t h) {
    b.tick(ms, epoch, hour, limit);
    return b.allow(h, limit);
  }

  void sendN(uint8_t h, int n) {
    for (int i = 0; i < n; i++) send(h);
  }
};

}  // namespace

TEST(ChannelBudget, RelaysUpToTheLimitThenBlocks) {
  Sim s(MIDNIGHT + 10 * HOUR);
  EXPECT_TRUE(s.send(0x5A));
  EXPECT_TRUE(s.send(0x5A));
  EXPECT_TRUE(s.send(0x5A));
  EXPECT_FALSE(s.send(0x5A)) << "the 4th of a 3-a-day budget";
  EXPECT_FALSE(s.send(0x5A));
  EXPECT_EQ(5, s.b.count(0x5A));
  EXPECT_TRUE(s.b.blocked(0x5A, 3));
  EXPECT_FALSE(s.b.isHeld(0x5A)) << "over this period, not held from the last one";
}

TEST(ChannelBudget, EachHashByteHasItsOwnBudget) {
  Sim s(MIDNIGHT + 10 * HOUR);
  s.sendN(0x5A, 4);
  EXPECT_FALSE(s.send(0x5A));
  EXPECT_TRUE(s.send(0x5B));
  EXPECT_EQ(1, s.b.blockedCount(3));
}

TEST(ChannelBudget, CheckGivesAByteUnderTheLimitAFreshBudget) {
  Sim s(MIDNIGHT + 10 * HOUR);
  s.sendN(0x10, 3);   // used up, not over
  EXPECT_TRUE(s.advance(14)) << "the check at 00 UTC";
  EXPECT_EQ(0, s.b.count(0x10));
  EXPECT_TRUE(s.send(0x10));
  EXPECT_FALSE(s.b.isHeld(0x10));
}

TEST(ChannelBudget, OverStaysBlockedOneMorePeriodThenIsReleased) {
  Sim s(MIDNIGHT + 10 * HOUR);
  s.sendN(0x5A, 4);
  EXPECT_TRUE(s.advance(14));   // 00 UTC: went over -> held for the whole next day
  EXPECT_TRUE(s.b.isHeld(0x5A));
  EXPECT_FALSE(s.send(0x5A)) << "held even for its first packet of the day";
  EXPECT_TRUE(s.advance(24));   // quiet day (1 packet, under the limit)
  EXPECT_FALSE(s.b.isHeld(0x5A));
  EXPECT_TRUE(s.send(0x5A));
}

TEST(ChannelBudget, KeepsBeingBlockedWhileItKeepsGoingOver) {
  Sim s(MIDNIGHT + 10 * HOUR);
  s.sendN(0x5A, 10);
  for (int day = 0; day < 3; day++) {
    EXPECT_TRUE(s.advance(24 - (day == 0 ? 10 : 0)));
    EXPECT_TRUE(s.b.isHeld(0x5A)) << "day " << day;
    s.sendN(0x5A, 10);   // still flooding while blocked
  }
  EXPECT_TRUE(s.advance(24));
  EXPECT_TRUE(s.b.isHeld(0x5A));
  EXPECT_TRUE(s.advance(24));   // finally quiet
  EXPECT_FALSE(s.b.isHeld(0x5A));
}

TEST(ChannelBudget, ChecksAtTheSetHourEveryDay) {
  Sim s(MIDNIGHT + 10 * HOUR);
  s.hour = 4;
  EXPECT_FALSE(s.advance(17)) << "until 03:00";
  EXPECT_TRUE(s.advance(1)) << "04:00";
  EXPECT_FALSE(s.advance(23));
  EXPECT_TRUE(s.advance(1));
  EXPECT_EQ(2u, s.b.stats().checks);
}

TEST(ChannelBudget, FirstCheckAfterStartIsNotHeldBackByTheMinimumGap) {
  // Started an hour before the check hour: nothing is held yet, so the first
  // check runs on time and the period after it is a full day.
  Sim s(MIDNIGHT + 23 * HOUR);
  EXPECT_TRUE(s.advance(1));
  EXPECT_FALSE(s.advance(23));
  EXPECT_TRUE(s.advance(1));
}

TEST(ChannelBudget, ClockJumpingAheadNeverReleasesEarly) {
  Sim s(MIDNIGHT + 10 * HOUR);
  s.sendN(0x5A, 4);
  EXPECT_TRUE(s.advance(14));   // 00 UTC: 0x5A held
  ASSERT_TRUE(s.b.isHeld(0x5A));
  s.advance(1);
  s.epoch += 3 * 86400;         // a correction three days ahead
  // Every check hour has "passed", but less than 20 h of uptime since the check.
  for (int h = 1; h < 19; h++) {
    EXPECT_FALSE(s.advance(1)) << h + 1 << " h after the check";
    EXPECT_TRUE(s.b.isHeld(0x5A));
  }
  EXPECT_TRUE(s.advance(1)) << "20 h after the check";
  EXPECT_FALSE(s.b.isHeld(0x5A));
}

TEST(ChannelBudget, ClockSwingingOverTheCheckHourRunsOneCheck) {
  Sim s(MIDNIGHT + 23 * HOUR);
  EXPECT_TRUE(s.advance(1));   // 00 UTC
  for (int i = 0; i < 6; i++) {
    s.epoch -= 2 * HOUR;       // back before the hour ...
    EXPECT_FALSE(s.advance(1));
    s.epoch += 2 * HOUR;       // ... and over it again
    EXPECT_FALSE(s.advance(1));
  }
  EXPECT_EQ(1u, s.b.stats().checks);
}

TEST(ChannelBudget, CheckHourSkippedByAJumpBackIsCaughtUp) {
  Sim s(MIDNIGHT + 23 * HOUR);
  EXPECT_TRUE(s.advance(1));   // check at 00 UTC
  s.advance(1);
  s.epoch -= 6 * HOUR;         // back to 19:00 the day before: 00 UTC "already done"
  EXPECT_FALSE(s.advance(24)) << "25 h of uptime since the check";
  EXPECT_TRUE(s.advance(1)) << "forced at 26 h";
  EXPECT_EQ(2u, s.b.stats().checks);
}

TEST(ChannelBudget, WithoutAClockChecksEvery24HoursOfUptime) {
  Sim s(0);
  s.sendN(0x5A, 4);
  EXPECT_FALSE(s.advance(23));
  EXPECT_TRUE(s.advance(1));
  EXPECT_TRUE(s.b.isHeld(0x5A));
  EXPECT_FALSE(s.advance(23));
  EXPECT_TRUE(s.advance(1));
  EXPECT_FALSE(s.b.isHeld(0x5A));
}

TEST(ChannelBudget, ClockSetLaterIsNoCheckByItself) {
  Sim s(0);
  s.advance(2);
  s.epoch = MIDNIGHT + 30 * 60;   // set to 00:30, just past the check hour
  EXPECT_FALSE(s.advance(1)) << "setting the clock is not passing a check hour";
  EXPECT_FALSE(s.advance(22));
  EXPECT_TRUE(s.advance(1)) << "the next 00 UTC";
}

TEST(ChannelBudget, UptimeWrapIsHandled) {
  Sim s(MIDNIGHT + 23 * HOUR);
  s.ms = 0xFFFFFFFFu - HOUR_MS / 2;
  s.b.start(s.ms, s.epoch);
  EXPECT_TRUE(s.advance(1)) << "00 UTC, across the millis() wrap";
  EXPECT_FALSE(s.advance(23));
  EXPECT_TRUE(s.advance(1));
}

TEST(ChannelBudget, ChangingTheHourMovesTheCheck) {
  Sim s(MIDNIGHT + 1 * HOUR);
  s.hour = 6;
  EXPECT_FALSE(s.advance(4));
  EXPECT_TRUE(s.advance(1)) << "06:00";
}

TEST(ChannelBudget, ClearCountsReleasesEverythingButKeepsTheSchedule) {
  Sim s(MIDNIGHT + 10 * HOUR);
  s.sendN(0x5A, 4);
  EXPECT_TRUE(s.advance(14));
  ASSERT_TRUE(s.b.isHeld(0x5A));
  s.b.clearCounts();
  EXPECT_FALSE(s.b.isHeld(0x5A));
  EXPECT_TRUE(s.send(0x5A));
  EXPECT_FALSE(s.advance(23));
  EXPECT_TRUE(s.advance(1));
}

TEST(ChannelBudget, CountsSaturate) {
  ChannelBudget b;
  for (int i = 0; i < 70000; i++) b.allow(0x01, 5);
  EXPECT_EQ(0xFFFF, b.count(0x01));
  EXPECT_TRUE(b.blocked(0x01, 5));
  b.check(BUDGET_LIMIT_MAX);
  EXPECT_TRUE(b.isHeld(0x01)) << "65535 is over even the largest limit";
}

TEST(ChannelBudget, StatsCountPassedAndOver) {
  ChannelBudget b;
  for (int i = 0; i < 5; i++) b.allow(0x01, 2);
  EXPECT_EQ(2u, b.stats().passed);
  EXPECT_EQ(3u, b.stats().over);
  b.resetStats();
  EXPECT_EQ(0u, b.stats().passed);
}

TEST(ChannelBudget, ListShowsBlockedFirstThenCounts) {
  Sim s(MIDNIGHT + 10 * HOUR);
  char out[160];
  s.b.formatList(out, sizeof(out), s.limit);
  EXPECT_STREQ("None", out);

  s.sendN(0xC3, 4);
  EXPECT_TRUE(s.advance(14));   // C3 held
  s.sendN(0xC3, 1);
  s.sendN(0x7F, 2);
  s.sendN(0x5A, 6);             // over today
  s.sendN(0x01, 1);
  s.b.formatList(out, sizeof(out), s.limit);
  EXPECT_STREQ("5A:6 over, C3:1 held, 7F:2, 01:1", out);
}

TEST(ChannelBudget, ListIsClipped) {
  ChannelBudget b;
  for (int h = 0; h < 256; h++) b.allow((uint8_t)h, 5);
  char out[60];
  b.formatList(out, sizeof(out), 5);
  std::string s(out);
  EXPECT_LT(s.size(), sizeof(out));
  EXPECT_EQ("..", s.substr(s.size() - 2));
}

TEST(ChannelBudget, NextCheckEstimate) {
  Sim s(MIDNIGHT + 10 * HOUR);
  EXPECT_EQ(14 * HOUR, s.b.secsToNextCheck(s.ms, s.epoch, 0));
  Sim n(0);
  n.advance(4);
  EXPECT_EQ(20 * HOUR, n.b.secsToNextCheck(n.ms, n.epoch, 0));
}

TEST(ChannelBudget, CheckDayTurnsAtTheHour) {
  EXPECT_EQ(ChannelBudget::checkDay(MIDNIGHT + 4 * HOUR - 1, 4) + 1, ChannelBudget::checkDay(MIDNIGHT + 4 * HOUR, 4));
  EXPECT_EQ(0u, ChannelBudget::checkDay(100, 23));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
