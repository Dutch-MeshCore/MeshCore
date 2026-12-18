#include <gtest/gtest.h>

#include "../../examples/simple_repeater/FlowLimiter.h"

// The per-flow limiter on its own: buckets, refill, eviction, overflow, the
// ACL multiplier and the machine-made cadence check. No firmware involved.

namespace {

FlowRule rule(uint8_t burst, uint16_t secs) {
  FlowRule r = {};
  r.burst = burst;
  r.secs = secs;
  return r;
}

// All four classes set to the same rule, so a test can use any class.
void configureAll(FlowLimiter& fl, uint8_t burst, uint16_t secs) {
  FlowRule rules[FLOW_CLASS_COUNT];
  for (int i = 0; i < FLOW_CLASS_COUNT; i++) rules[i] = rule(burst, secs);
  fl.configure(rules);
}

// Sends `n` packets at `now` and returns how many passed.
int burst(FlowLimiter& fl, uint8_t cls, uint32_t key, int n, uint32_t now, uint8_t mult = 1) {
  int passed = 0;
  for (int i = 0; i < n; i++) passed += fl.allow(cls, key, mult, now) ? 1 : 0;
  return passed;
}

}  // namespace

// ---- buckets and refill ------------------------------------------------------

TEST(FlowLimiter, BurstThenDrop) {
  FlowLimiter fl;
  configureAll(fl, 3, 60);
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 10, 1000), 3);
  EXPECT_EQ(fl.drops(FLOW_REQ), 7u);
}

TEST(FlowLimiter, FlowsAreIndependent) {
  FlowLimiter fl;
  configureAll(fl, 3, 60);
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 10, 1000), 3);
  // a different flow, and the same key in another class, still have their budget
  EXPECT_EQ(burst(fl, FLOW_REQ, 2, 3, 1000), 3);
  EXPECT_EQ(burst(fl, FLOW_CONV, 1, 3, 1000), 3);
}

TEST(FlowLimiter, RefillsAtBurstPerPeriod) {
  FlowLimiter fl;
  configureAll(fl, 3, 60);   // one token per 20 s
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 3, 0), 3);
  EXPECT_FALSE(fl.allow(FLOW_REQ, 1, 1, 19999));
  EXPECT_TRUE(fl.allow(FLOW_REQ, 1, 1, 20000 + 1));
  EXPECT_FALSE(fl.allow(FLOW_REQ, 1, 1, 20002));
}

TEST(FlowLimiter, RefillIsNotLostToFrequentPackets) {
  // A drop every 100 ms must not eat the refill: tokens are micro-units, so
  // each packet loses under one micro-token to rounding (here 0.1% in all).
  FlowLimiter fl;
  configureAll(fl, 1, 150);   // one token per 150 s
  EXPECT_TRUE(fl.allow(FLOW_ANON, 9, 1, 0));
  int passed = 0;
  for (uint32_t t = 100; t < 149000; t += 100) passed += fl.allow(FLOW_ANON, 9, 1, t) ? 1 : 0;
  EXPECT_EQ(passed, 0);
  for (uint32_t t = 149000; t <= 151000; t += 100) passed += fl.allow(FLOW_ANON, 9, 1, t) ? 1 : 0;
  EXPECT_EQ(passed, 1);
}

TEST(FlowLimiter, RefillCapsAtBucket) {
  FlowLimiter fl;
  configureAll(fl, 3, 60);
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 3, 0), 3);
  // an hour later the bucket holds 3, not 180
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 10, 3600000), 3);
}

TEST(FlowLimiter, ZeroBurstLeavesClassUnlimited) {
  FlowLimiter fl;
  FlowRule rules[FLOW_CLASS_COUNT] = { rule(0, 60), rule(1, 60), rule(1, 60), rule(1, 60) };
  fl.configure(rules);
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 50, 0), 50);
  EXPECT_EQ(fl.tracked(0), 0);
}

TEST(FlowLimiter, UnknownClassPasses) {
  FlowLimiter fl;
  EXPECT_TRUE(fl.allow(FLOW_NONE, 1, 1, 0));
}

TEST(FlowLimiter, MillisWrapIsHarmless) {
  FlowLimiter fl;
  configureAll(fl, 3, 60);
  uint32_t t0 = 0xFFFFFFFFu - 5000;
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 3, t0), 3);
  EXPECT_FALSE(fl.allow(FLOW_REQ, 1, 1, t0 + 1000));
  // 20 s later, across the wrap: exactly one token back
  uint32_t t1 = t0 + 21000;   // wraps
  EXPECT_LT(t1, t0);
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 3, t1), 1);
}

// ---- overflow ------------------------------------------------------------------

TEST(FlowLimiter, LargestBucketFits32Bits) {
  uint32_t cap = FlowLimiter::capacity(FLOW_BURST_MAX, FLOW_ACL_MAX);
  EXPECT_EQ(cap, (uint32_t)FLOW_BURST_MAX * FLOW_ACL_MAX * FLOW_UNIT);
  // out-of-range inputs clamp instead of wrapping
  EXPECT_EQ(FlowLimiter::capacity(255, 200), cap);
  EXPECT_EQ(FlowLimiter::capacity(1, 0), FLOW_UNIT);
}

TEST(FlowLimiter, RefillNeverExceedsBucket) {
  const uint32_t cap = FlowLimiter::capacity(255, 16);
  const uint32_t gaps[] = { 0, 1, 999, 3599999, 3600000, 7199999, 0x7FFFFFFFu, 0xFFFFFFFFu };
  for (uint32_t g : gaps) {
    for (bool machine : { false, true }) {
      uint32_t add = FlowLimiter::refill(g, 255, FLOW_SECS_MAX, 16, machine);
      EXPECT_LE(add, cap) << g;
    }
  }
  // just short of the full period: almost, but not quite, the whole bucket
  uint32_t near = FlowLimiter::refill(3599999, 255, 3600, 16, false);
  EXPECT_LT(near, cap);
  EXPECT_GT(near, cap - FLOW_UNIT);
  EXPECT_EQ(FlowLimiter::refill(0xFFFFFFFFu, 255, 3600, 16, false), cap);
  // a period beyond the maximum is clamped, not multiplied out
  EXPECT_EQ(FlowLimiter::refill(3600000, 1, 65535, 1, false), FLOW_UNIT);
}

TEST(FlowLimiter, MaxBucketDrainsAndRefillsWithoutWrapping) {
  FlowLimiter fl;
  configureAll(fl, FLOW_BURST_MAX, FLOW_SECS_MAX);
  const int full = FLOW_BURST_MAX * FLOW_ACL_MAX;
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, full + 10, 0, FLOW_ACL_MAX), full);
  // a gap far longer than the period: back to exactly one full bucket
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, full + 10, 0x80000000u, FLOW_ACL_MAX), full);
}

TEST(FlowLimiter, ShrinkingMultiplierClampsTokens) {
  FlowLimiter fl;
  configureAll(fl, 2, 60);
  EXPECT_TRUE(fl.allow(FLOW_REQ, 1, 16, 0));   // bucket of 32, 31 left
  // the same flow without the multiplier: bucket of 2, so 2 left, not 31
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 10, 1, 1), 2);
}

// ---- ACL multiplier --------------------------------------------------------------

TEST(FlowLimiter, AclMultiplierWidensBurstAndRate) {
  FlowLimiter fl;
  configureAll(fl, 3, 60);
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 50, 0, 4), 12);
  // a quarter period refills a quarter of the 12-token bucket
  EXPECT_EQ(burst(fl, FLOW_REQ, 1, 50, 15000, 4), 3);
  // not a free pass: still bounded
  EXPECT_GT(fl.drops(FLOW_REQ), 0u);
}

TEST(FlowLimiter, AclCountsOnlySavedNonGuestEntries) {
  EXPECT_FALSE(FlowLimiter::aclCounts(0, false));   // deleted slot
  EXPECT_FALSE(FlowLimiter::aclCounts(0, true));
  EXPECT_TRUE(FlowLimiter::aclCounts(1, false));    // read-only
  EXPECT_TRUE(FlowLimiter::aclCounts(2, false));    // read-write
  EXPECT_TRUE(FlowLimiter::aclCounts(3, false));    // admin
  EXPECT_FALSE(FlowLimiter::aclCounts(3, true));    // shared password login: transient
  EXPECT_FALSE(FlowLimiter::aclCounts(0x04, false));   // guest role with other bits set
}

// ---- eviction ----------------------------------------------------------------------

TEST(FlowLimiter, FullTableEvictsIdleFlowFirst) {
  FlowLimiter fl;
  configureAll(fl, 2, 60);
  // fill the table; flow 0 is the oldest and drained
  EXPECT_EQ(burst(fl, FLOW_REQ, 1000, 5, 0), 2);
  for (uint32_t k = 1; k < FLOW_SLOTS; k++) fl.allow(FLOW_REQ, 1000 + k, 1, 10000 + k);
  // flow 5 goes quiet for good; at 70 s its bucket has refilled (idle), the
  // others were seen at ~10 s and are not idle yet
  for (uint32_t k = 1; k < FLOW_SLOTS; k++) {
    if (k != 5) fl.allow(FLOW_REQ, 1000 + k, 1, 60000);
  }
  // flow 0 drained at t=0 is idle by 70 s too; either idle slot may go, but
  // no live flow is pushed out
  EXPECT_TRUE(fl.allow(FLOW_REQ, 5000, 1, 70000));
  EXPECT_EQ(fl.evicted(), 0u);
}

TEST(FlowLimiter, FullTableEvictsLeastRecentlySeen) {
  FlowLimiter fl;
  configureAll(fl, 2, 600);
  for (uint32_t k = 0; k < FLOW_SLOTS; k++) {
    EXPECT_EQ(burst(fl, FLOW_REQ, 1000 + k, 5, k * 1000), 2);
  }
  // a new flow with every slot live: the oldest (key 1000) goes
  EXPECT_TRUE(fl.allow(FLOW_REQ, 9999, 1, 40000));
  EXPECT_EQ(fl.evicted(), 1u);
  // the evicted flow comes back with a fresh bucket ...
  EXPECT_TRUE(fl.allow(FLOW_REQ, 1000, 1, 40001));
  // ... and pushes out the next oldest, key 1001, while 1002 is still drained
  EXPECT_FALSE(fl.allow(FLOW_REQ, 1002, 1, 40002));
  EXPECT_EQ(fl.evicted(), 2u);
}

TEST(FlowLimiter, ClearForgetsEveryFlow) {
  FlowLimiter fl;
  configureAll(fl, 1, 600);
  EXPECT_TRUE(fl.allow(FLOW_CONV, 1, 1, 0));
  EXPECT_FALSE(fl.allow(FLOW_CONV, 1, 1, 1));
  EXPECT_EQ(fl.tracked(1), 1);
  fl.clear();
  EXPECT_EQ(fl.tracked(1), 0);
  EXPECT_TRUE(fl.allow(FLOW_CONV, 1, 1, 2));
}

TEST(FlowLimiter, TrackedCountsOnlyLiveFlows) {
  FlowLimiter fl;
  configureAll(fl, 1, 10);
  fl.allow(FLOW_REQ, 1, 1, 0);
  fl.allow(FLOW_REQ, 2, 1, 5000);
  EXPECT_EQ(fl.tracked(6000), 2);
  EXPECT_EQ(fl.tracked(12000), 1);   // flow 1 refilled at 10 s
  EXPECT_EQ(fl.tracked(16000), 0);
}

// ---- machine-made cadence ------------------------------------------------------------

TEST(FlowLimiter, RegularIntervalTolerance) {
  // 60 s gaps: tolerance is 60/16 = 3.75 s -> 37 ds
  EXPECT_TRUE(FlowLimiter::regularInterval(600, 637));
  EXPECT_FALSE(FlowLimiter::regularInterval(600, 640));
  // 8 s gaps: 8/16 = 500 ms, the floor
  EXPECT_TRUE(FlowLimiter::regularInterval(80, 85));
  EXPECT_FALSE(FlowLimiter::regularInterval(80, 86));
  // 6 s gaps: 6/16 is under the floor, so 500 ms still applies
  EXPECT_TRUE(FlowLimiter::regularInterval(60, 65));
  EXPECT_FALSE(FlowLimiter::regularInterval(60, 66));
  // under 5 s never counts as a cadence
  EXPECT_FALSE(FlowLimiter::regularInterval(40, 40));
}

TEST(FlowLimiter, SteadyPollerIsMarkedAndRefillsAtHalfRate) {
  FlowLimiter fl;
  configureAll(fl, 3, 60);   // one token per 20 s, 40 s once machine-made
  uint32_t t = 0;
  // polls every 20 s with +-200 ms jitter: exactly the human refill rate
  const int jitter[] = { 0, 150, -200, 100, -50, 200, -150, 0, 120, -80, 60, -120 };
  int passed = 0;
  for (int i = 0; i < 12; i++) {
    t = (uint32_t)(i * 20000 + jitter[i] + 1000);
    passed += fl.allow(FLOW_REQ, 7, 1, t) ? 1 : 0;
  }
  EXPECT_EQ(fl.machineCount(t), 1);
  // 3 from the bucket, then half-rate refills lose some of the later polls
  EXPECT_LT(passed, 12);
  EXPECT_GT(passed, 3);
}

TEST(FlowLimiter, IrregularFlowIsNotMarked) {
  FlowLimiter fl;
  configureAll(fl, 3, 60);
  const uint32_t times[] = { 0, 7000, 30000, 38000, 75000, 81000, 130000, 140000 };
  for (uint32_t t : times) fl.allow(FLOW_REQ, 7, 1, t);
  EXPECT_EQ(fl.machineCount(140000), 0);
}

TEST(FlowLimiter, MachineMarkNeedsFourRegularIntervals) {
  FlowLimiter fl;
  configureAll(fl, 10, 600);
  // packets 1..4 give 3 intervals, 2 of them comparable: not yet
  for (int i = 0; i < 4; i++) fl.allow(FLOW_CONV, 3, 1, (uint32_t)i * 30000);
  EXPECT_EQ(fl.machineCount(90000), 0);
  fl.allow(FLOW_CONV, 3, 1, 120000);
  fl.allow(FLOW_CONV, 3, 1, 150000);
  EXPECT_EQ(fl.machineCount(150000), 1);
}

TEST(FlowLimiter, OneMissedBeatKeepsTheMark) {
  FlowLimiter fl;
  configureAll(fl, 10, 600);
  uint32_t t = 0;
  for (int i = 0; i < 10; i++, t += 30000) fl.allow(FLOW_CONV, 3, 1, t);
  EXPECT_EQ(fl.machineCount(t), 1);
  // one poll lost: a 60 s gap
  t += 30000;
  fl.allow(FLOW_CONV, 3, 1, t);
  EXPECT_EQ(fl.machineCount(t), 1);
  // a run of irregular gaps clears it
  t += 7000;  fl.allow(FLOW_CONV, 3, 1, t);
  t += 19000; fl.allow(FLOW_CONV, 3, 1, t);
  t += 9000;  fl.allow(FLOW_CONV, 3, 1, t);
  EXPECT_EQ(fl.machineCount(t), 0);
}

TEST(FlowLimiter, ShortBurstsDoNotBreakOrProveACadence) {
  FlowLimiter fl;
  configureAll(fl, 10, 600);
  // back-to-back packets (under 5 s apart) are ignored by the cadence check
  for (int i = 0; i < 20; i++) fl.allow(FLOW_CONV, 4, 1, (uint32_t)i * 1000);
  EXPECT_EQ(fl.machineCount(20000), 0);
}

// ---- classification ------------------------------------------------------------------

TEST(FlowLimiter, ClassOfPayloadTypes) {
  EXPECT_EQ(FlowLimiter::classOf(FlowLimiter::TYPE_REQ), FLOW_REQ);
  EXPECT_EQ(FlowLimiter::classOf(FlowLimiter::TYPE_RESPONSE), FLOW_REQ);
  EXPECT_EQ(FlowLimiter::classOf(FlowLimiter::TYPE_TXT_MSG), FLOW_CONV);
  EXPECT_EQ(FlowLimiter::classOf(FlowLimiter::TYPE_PATH), FLOW_CONV);
  EXPECT_EQ(FlowLimiter::classOf(FlowLimiter::TYPE_GRP_TXT), FLOW_GROUP);
  EXPECT_EQ(FlowLimiter::classOf(FlowLimiter::TYPE_ANON_REQ), FLOW_ANON);
  EXPECT_EQ(FlowLimiter::classOf(0x03), FLOW_NONE);   // ACK
  EXPECT_EQ(FlowLimiter::classOf(0x04), FLOW_NONE);   // ADVERT
  EXPECT_EQ(FlowLimiter::classOf(0x06), FLOW_NONE);   // GRP_DATA
}

TEST(FlowLimiter, ClassifyKeys) {
  FlowLimiter fl;
  uint8_t cls;
  uint32_t a, b;
  uint8_t p1[40] = { 0x10, 0x20, 0xAA };
  uint8_t p2[40] = { 0x10, 0x21, 0xAA };

  // req: dest + src; a different source is a different flow, the MAC is not part of it
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_REQ, p1, 20, nullptr, 0, &cls, &a));
  EXPECT_EQ(cls, FLOW_REQ);
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_REQ, p2, 20, nullptr, 0, &cls, &b));
  EXPECT_NE(a, b);
  p2[1] = 0x20;
  p2[2] = 0xBB;
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_RESPONSE, p2, 20, nullptr, 0, &cls, &b));
  EXPECT_EQ(a, b);   // REQ and RESPONSE share the class
  EXPECT_FALSE(fl.classify(FlowLimiter::TYPE_REQ, p1, 1, nullptr, 0, &cls, &a));

  // group: channel + first hop
  uint8_t hop1[2] = { 0x31, 0x32 };
  uint8_t hop2[2] = { 0x41, 0x42 };
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_GRP_TXT, p1, 20, hop1, 1, &cls, &a));
  EXPECT_EQ(cls, FLOW_GROUP);
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_GRP_TXT, p1, 20, hop2, 1, &cls, &b));
  EXPECT_NE(a, b);
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_GRP_TXT, p1, 20, hop1, 2, &cls, &b));
  EXPECT_NE(a, b);   // a 2-byte hop is not the 1-byte one
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_GRP_TXT, p1, 20, nullptr, 0, &cls, &b));
  EXPECT_NE(a, b);   // zero-hop

  // anon: dest + sender key prefix
  uint8_t l1[40] = {};
  uint8_t l2[40] = {};
  l1[0] = l2[0] = 0x55;
  l2[1 + FLOW_ANON_KEY_PREFIX - 1] = 1;   // differs inside the prefix
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_ANON_REQ, l1, 40, nullptr, 0, &cls, &a));
  ASSERT_TRUE(fl.classify(FlowLimiter::TYPE_ANON_REQ, l2, 40, nullptr, 0, &cls, &b));
  EXPECT_EQ(cls, FLOW_ANON);
  EXPECT_NE(a, b);
  EXPECT_FALSE(fl.classify(FlowLimiter::TYPE_ANON_REQ, l1, FLOW_ANON_KEY_PREFIX, nullptr, 0, &cls, &a));

  // not a flow type
  EXPECT_FALSE(fl.classify(0x04, p1, 20, nullptr, 0, &cls, &a));
}

TEST(FlowLimiter, SaltChangesKeysAndForgetsFlows) {
  FlowLimiter fl;
  configureAll(fl, 1, 600);
  uint8_t p[4] = { 1, 2, 3, 4 };
  uint8_t cls;
  uint32_t a, b;
  fl.classify(FlowLimiter::TYPE_TXT_MSG, p, 4, nullptr, 0, &cls, &a);
  fl.allow(cls, a, 1, 0);
  fl.setSalt(12345);
  fl.classify(FlowLimiter::TYPE_TXT_MSG, p, 4, nullptr, 0, &cls, &b);
  EXPECT_NE(a, b);
  EXPECT_EQ(fl.tracked(1), 0);
}

TEST(FlowLimiter, ConfigureClampsSecs) {
  FlowLimiter fl;
  FlowRule rules[FLOW_CLASS_COUNT] = { rule(1, 0), rule(1, 9999), rule(1, 1), rule(1, 1) };
  fl.configure(rules);
  // secs 0 becomes 1: one token back after a second, not an unlimited flow
  EXPECT_TRUE(fl.allow(FLOW_REQ, 1, 1, 0));
  EXPECT_FALSE(fl.allow(FLOW_REQ, 1, 1, 10));
  EXPECT_TRUE(fl.allow(FLOW_REQ, 1, 1, 1010));
}

TEST(FlowLimiter, ResetStatsKeepsFlows) {
  FlowLimiter fl;
  configureAll(fl, 1, 600);
  fl.allow(FLOW_REQ, 1, 1, 0);
  fl.allow(FLOW_REQ, 1, 1, 1, true);
  EXPECT_EQ(fl.drops(FLOW_REQ), 1u);
  EXPECT_EQ(fl.directDrops(), 1u);
  fl.resetStats();
  EXPECT_EQ(fl.drops(FLOW_REQ), 0u);
  EXPECT_EQ(fl.directDrops(), 0u);
  EXPECT_FALSE(fl.allow(FLOW_REQ, 1, 1, 2));
}

TEST(FlowLimiter, DefaultsMatchTheDocs) {
  FlowPrefs p;
  EXPECT_FALSE(p.enabled);
  EXPECT_FALSE(p.direct);
  EXPECT_EQ(p.acl_mult, 4);
  EXPECT_EQ(p.rules[FLOW_REQ].burst, 3);
  EXPECT_EQ(p.rules[FLOW_REQ].secs, 60);
  EXPECT_EQ(p.rules[FLOW_CONV].burst, 6);
  EXPECT_EQ(p.rules[FLOW_CONV].secs, 20);
  EXPECT_EQ(p.rules[FLOW_GROUP].burst, 10);
  EXPECT_EQ(p.rules[FLOW_GROUP].secs, 12);
  EXPECT_EQ(p.rules[FLOW_ANON].burst, 4);
  EXPECT_EQ(p.rules[FLOW_ANON].secs, 150);
  EXPECT_EQ(sizeof(FlowPrefs), 20u);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
