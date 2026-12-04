#include <gtest/gtest.h>

// Mesh clock sync: sample filtering, per-origin dedupe, median/quorum/majority
// agreement, ownership (never override a clock set elsewhere) and drift re-sync.
#include <helpers/MeshClock.h>
#include "../../examples/simple_repeater/MessageAge.h"

static const uint32_t BUILD = 1796083200;     // 1 Dec 2026, stands in for the build time
static const uint32_t UNSET = 1715770351;     // 15 May 2024: the clock a clockless node boots with
static const uint32_t REAL = BUILD + 3 * 86400;   // "true" UTC at uptime 0 in these tests

static void key(uint8_t* k, uint32_t n) {
  memset(k, 0, MESH_CLOCK_KEY_LEN);
  k[0] = (uint8_t)(n >> 24);
  k[1] = (uint8_t)(n >> 16);
  k[2] = (uint8_t)(n >> 8);
  k[3] = (uint8_t)n;
}

// origin n heard at `uptime`, its advert stamped `skew` seconds off true time
static bool hear(MeshClock& mc, uint32_t n, uint32_t uptime, int32_t skew = 0) {
  uint8_t k[MESH_CLOCK_KEY_LEN];
  key(k, n);
  return mc.addSample(k, REAL + uptime + skew, uptime);
}

static MeshClock enabled() {
  MeshClock mc(BUILD);
  mc.setEnabled(true);
  return mc;
}

// ---- configuration ------------------------------------------------------------

TEST(MeshClock, OffByDefaultIgnoresEverything) {
  MeshClock mc(BUILD);
  EXPECT_FALSE(mc.isEnabled());
  EXPECT_EQ(MeshClock::OFF, mc.getState());
  for (uint32_t i = 1; i <= 10; i++) EXPECT_FALSE(hear(mc, i, 100));
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(UNSET, 100, &t));
  EXPECT_EQ(0, mc.getSourceCount());
}

TEST(MeshClock, DefaultsAndRanges) {
  MeshClock mc(BUILD);
  EXPECT_EQ(5, mc.getQuorum());
  EXPECT_EQ(300, mc.getWindow());
  EXPECT_EQ(360, mc.getTimeout());
  EXPECT_FALSE(mc.setQuorum(2));
  EXPECT_FALSE(mc.setQuorum(MESH_CLOCK_MAX_SOURCES + 1));
  EXPECT_TRUE(mc.setQuorum(3));
  EXPECT_EQ(3, mc.getQuorum());
  EXPECT_FALSE(mc.setWindow(9));
  EXPECT_FALSE(mc.setWindow(3601));
  EXPECT_TRUE(mc.setWindow(60));
  EXPECT_FALSE(mc.setTimeout(9));
  EXPECT_FALSE(mc.setTimeout(1441));
  EXPECT_TRUE(mc.setTimeout(30));
  EXPECT_EQ(30, mc.getTimeout());
}

// ---- sample filtering ---------------------------------------------------------

TEST(MeshClock, RejectsStampsBeforeBuildOrFarInFuture) {
  MeshClock mc = enabled();
  uint8_t k[MESH_CLOCK_KEY_LEN];
  key(k, 1);
  EXPECT_FALSE(mc.addSample(k, UNSET, 10));        // another clockless node
  EXPECT_FALSE(mc.addSample(k, BUILD - 1, 10));
  EXPECT_FALSE(mc.addSample(k, BUILD + MeshClock::FUTURE_SPAN_SECS + 1, 10));
  EXPECT_EQ(3u, mc.getRejectedCount());
  EXPECT_TRUE(mc.addSample(k, BUILD, 10));
  EXPECT_EQ(1, mc.getSourceCount());
}

TEST(MeshClock, DedupesByOrigin) {
  MeshClock mc = enabled();
  for (int i = 0; i < 10; i++) EXPECT_TRUE(hear(mc, 7, 100 + i));
  EXPECT_EQ(1, mc.getSourceCount());
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(UNSET, 200, &t));   // one origin repeating itself is no quorum
}

TEST(MeshClock, SamplesExpireAfterTimeout) {
  MeshClock mc = enabled();
  mc.setTimeout(10);
  for (uint32_t i = 1; i <= 4; i++) hear(mc, i, 0);
  hear(mc, 5, 601);   // the first four are now older than 10 minutes
  EXPECT_EQ(1, mc.getSourceCount());
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(UNSET, 601, &t));
}

TEST(MeshClock, FullBatchReplacesOldest) {
  MeshClock mc = enabled();
  for (uint32_t i = 1; i <= MESH_CLOCK_MAX_SOURCES + 4; i++) EXPECT_TRUE(hear(mc, i, i));
  EXPECT_EQ(MESH_CLOCK_MAX_SOURCES, mc.getSourceCount());
}

// ---- agreement ---------------------------------------------------------------

TEST(MeshClock, SyncsAtQuorumToMedian) {
  MeshClock mc = enabled();
  uint32_t t = 0;
  const int32_t skews[] = { -40, 10, 0, 25, -5 };
  for (uint32_t i = 0; i < 4; i++) {
    hear(mc, i + 1, 100, skews[i]);
    EXPECT_FALSE(mc.poll(UNSET, 100, &t)) << "synced with only " << (i + 1) << " sources";
  }
  hear(mc, 5, 100, skews[4]);
  ASSERT_TRUE(mc.poll(UNSET, 100, &t));
  EXPECT_EQ(REAL + 100, t);   // median of {-40,-5,0,10,25} is 0
  EXPECT_EQ(MeshClock::SYNCED, mc.getState());
  EXPECT_EQ(1u, mc.getSyncCount());
  EXPECT_EQ((int64_t)(REAL + 100) - (int64_t)UNSET, mc.getLastStep());
  EXPECT_EQ(REAL + 100, mc.getLastSyncTime());
  EXPECT_EQ(0, mc.getSourceCount());   // batch consumed
}

TEST(MeshClock, AccountsForTimeSpentInBatch) {
  MeshClock mc = enabled();
  for (uint32_t i = 1; i <= 5; i++) hear(mc, i, i * 600);   // one source every 10 minutes
  uint32_t t = 0;
  ASSERT_TRUE(mc.poll(UNSET, 4000, &t));
  EXPECT_EQ(REAL + 4000, t);   // stamps are carried forward by our uptime
}

TEST(MeshClock, OutliersDoNotMoveTheResult) {
  MeshClock mc = enabled();
  hear(mc, 1, 100, 0);
  hear(mc, 2, 100, 5);
  hear(mc, 3, 100, -5);
  hear(mc, 4, 100, 3 * 86400);   // a week-ahead liar
  hear(mc, 5, 100, 2);
  hear(mc, 6, 100, -1);
  hear(mc, 7, 100, 400 * 86400);
  uint32_t t = 0;
  ASSERT_TRUE(mc.poll(UNSET, 100, &t));   // 5 of 7 agree: quorum and majority
  EXPECT_EQ(REAL + 100, t);
}

TEST(MeshClock, NoSyncWithoutAgreement) {
  MeshClock mc = enabled();
  for (uint32_t i = 1; i <= 8; i++) hear(mc, i, 100, (int32_t)i * 3600);   // all an hour apart
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(UNSET, 100, &t));
  EXPECT_EQ(MeshClock::WAITING, mc.getState());
}

TEST(MeshClock, AgreeingGroupMustBeMajority) {
  MeshClock mc = enabled();
  mc.setQuorum(3);
  for (uint32_t i = 1; i <= 3; i++) hear(mc, i, 100, 0);
  for (uint32_t i = 4; i <= 6; i++) hear(mc, i, 100, 7200);   // as many agree on another time
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(UNSET, 100, &t));   // 3 of 6 is no majority
  hear(mc, 7, 100, 10);
  ASSERT_TRUE(mc.poll(UNSET, 100, &t));   // 4 of 7
  EXPECT_NEAR((double)(REAL + 100), (double)t, 10.0);
}

TEST(MeshClock, WindowControlsAgreement) {
  MeshClock mc = enabled();
  mc.setWindow(60);
  const int32_t skews[] = { 0, 90, -90, 180, -180 };
  for (uint32_t i = 0; i < 5; i++) hear(mc, i + 1, 100, skews[i]);
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(UNSET, 100, &t));   // only 1 within 60 s of the median
  mc.setWindow(300);
  ASSERT_TRUE(mc.poll(UNSET, 100, &t));
  EXPECT_EQ(REAL + 100, t);
}

// ---- ownership -----------------------------------------------------------------

TEST(MeshClock, NeverOverridesClockSetAtBoot) {
  MeshClock mc = enabled();
  for (uint32_t i = 1; i <= 5; i++) hear(mc, i, 100, 3600);
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(REAL + 100, 100, &t));   // RTC already holds a valid time
  EXPECT_EQ(MeshClock::STANDBY, mc.getState());
  EXPECT_EQ(MeshClock::SRC_PRESET, mc.getSource());
  for (uint32_t i = 6; i <= 12; i++) EXPECT_FALSE(hear(mc, i, 200, 3600));
  EXPECT_FALSE(mc.poll(UNSET, 200, &t));
}

TEST(MeshClock, AdminOrGpsTakesOver) {
  MeshClock mc = enabled();
  mc.markExternal(MeshClock::SRC_ADMIN);
  EXPECT_EQ(MeshClock::STANDBY, mc.getState());
  EXPECT_EQ(MeshClock::SRC_ADMIN, mc.getSource());
  for (uint32_t i = 1; i <= 5; i++) hear(mc, i, 100);
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(UNSET, 100, &t));

  MeshClock gps = enabled();
  for (uint32_t i = 1; i <= 5; i++) hear(gps, i, 100);
  ASSERT_TRUE(gps.poll(UNSET, 100, &t));
  gps.markExternal(MeshClock::SRC_GPS);   // GPS later gets a fix
  EXPECT_EQ(MeshClock::STANDBY, gps.getState());
  EXPECT_EQ(MeshClock::SRC_GPS, gps.getSource());
}

TEST(MeshClock, TurningOffAndOnReconsidersOwnership) {
  MeshClock mc = enabled();
  mc.markExternal(MeshClock::SRC_ADMIN);
  mc.setEnabled(true);   // already on: stays in standby
  EXPECT_EQ(MeshClock::STANDBY, mc.getState());
  mc.setEnabled(false);
  mc.setEnabled(true);
  EXPECT_EQ(MeshClock::WAITING, mc.getState());
}

// ---- after our own sync ---------------------------------------------------------

static void syncAt(MeshClock& mc, uint32_t uptime) {
  for (uint32_t i = 1; i <= 5; i++) hear(mc, 100 + i, uptime);
  uint32_t t = 0;
  ASSERT_TRUE(mc.poll(UNSET, uptime, &t));
  ASSERT_EQ(REAL + uptime, t);
}

TEST(MeshClock, DetectsClockSetElsewhere) {
  MeshClock mc = enabled();
  syncAt(mc, 100);
  uint32_t t = 0;
  EXPECT_FALSE(mc.poll(REAL + 1100, 1100, &t));   // still where we put it
  EXPECT_EQ(MeshClock::SYNCED, mc.getState());
  EXPECT_FALSE(mc.poll(REAL + 1200 + 3600, 1200, &t));   // jumped an hour: not us
  EXPECT_EQ(MeshClock::STANDBY, mc.getState());
  EXPECT_EQ(MeshClock::SRC_OTHER, mc.getSource());
}

TEST(MeshClock, ResyncsDriftAfterInterval) {
  MeshClock mc = enabled();
  syncAt(mc, 100);
  uint32_t t = 0;
  uint32_t later = 100 + MeshClock::RESYNC_INTERVAL_SECS;
  // the mesh now says we are 2 minutes slow, but the interval has not passed
  for (uint32_t i = 1; i <= 5; i++) hear(mc, i, later - 10, 120);
  EXPECT_FALSE(mc.poll(REAL + later - 10, later - 10, &t));
  ASSERT_TRUE(mc.poll(REAL + later, later, &t));
  EXPECT_EQ(REAL + later + 120, t);
  EXPECT_EQ(120, mc.getLastStep());
  EXPECT_EQ(2u, mc.getSyncCount());
}

TEST(MeshClock, ResyncIgnoresSmallAndRefusesLargeSteps) {
  MeshClock mc = enabled();
  syncAt(mc, 100);
  uint32_t t = 0;
  uint32_t later = 100 + MeshClock::RESYNC_INTERVAL_SECS;
  for (uint32_t i = 1; i <= 5; i++) hear(mc, i, later, 10);   // 10 s: within tolerance
  EXPECT_FALSE(mc.poll(REAL + later, later, &t));
  EXPECT_EQ(1u, mc.getSyncCount());
  EXPECT_EQ(MeshClock::SYNCED, mc.getState());

  uint32_t much_later = later + MeshClock::RESYNC_INTERVAL_SECS;
  for (uint32_t i = 1; i <= 5; i++) hear(mc, i, much_later, 3600);   // an hour off: suspect
  EXPECT_FALSE(mc.poll(REAL + much_later, much_later, &t));
  EXPECT_EQ(1u, mc.getRefusedCount());
  EXPECT_EQ(1u, mc.getSyncCount());
  EXPECT_EQ(MeshClock::SYNCED, mc.getState());
}

// ---- the protections it exists for ----------------------------------------------

TEST(MeshClock, SyncActivatesMessageAgeChecks) {
  MeshClock mc = enabled();
  const uint32_t msg_ts = REAL + 100 - 2 * 3600;   // a message stamped two hours ago
  EXPECT_FALSE(MessageAge::clockSet(UNSET));
  EXPECT_FALSE(MessageAge::outsideLimit(msg_ts, UNSET, 60));   // inactive on an unset clock
  EXPECT_FALSE(MessageAge::implausible(REAL - 30 * 86400, UNSET));

  for (uint32_t i = 1; i <= 5; i++) hear(mc, i, 100);
  uint32_t now = 0;
  ASSERT_TRUE(mc.poll(UNSET, 100, &now));
  EXPECT_TRUE(MessageAge::clockSet(now));
  EXPECT_TRUE(MessageAge::outsideLimit(msg_ts, now, 60));   // `filter age 60` now drops it
  EXPECT_TRUE(MessageAge::implausible(REAL - 30 * 86400, now));   // malformed check active
  EXPECT_FALSE(MessageAge::implausible(now - 60, now));
}

TEST(MeshClock, AnyAcceptedSampleIsPastClockSetThreshold) {
  // the plausibility floor is the build time, which is later than the
  // threshold the age checks use, so every mesh sync turns them on
  MeshClock mc(BUILD);
  EXPECT_FALSE(mc.plausible(MessageAge::CLOCK_SET_AFTER - 1));
  EXPECT_GE(BUILD, MessageAge::CLOCK_SET_AFTER);
}

// ---- status formatting ------------------------------------------------------------

TEST(MeshClock, FormatsSteps) {
  char buf[24];
  MeshClock::formatStep(45, buf, sizeof(buf));
  EXPECT_STREQ("+45s", buf);
  MeshClock::formatStep(-125, buf, sizeof(buf));
  EXPECT_STREQ("-2m5s", buf);
  MeshClock::formatStep(3 * 3600 + 120, buf, sizeof(buf));
  EXPECT_STREQ("+3h2m", buf);
  MeshClock::formatStep(2 * 86400 + 5 * 3600, buf, sizeof(buf));
  EXPECT_STREQ("+2d5h", buf);
  MeshClock::formatStep((int64_t)(REAL + 100) - UNSET, buf, sizeof(buf));
  EXPECT_STREQ("+2y202d", buf);
  MeshClock::formatStep(0, buf, sizeof(buf));
  EXPECT_STREQ("+0s", buf);
}

int main(int argc, char **argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
