#include <gtest/gtest.h>

// radio2: scheduler, crossing policy, alt queue, CLI config parsing and the
// per-preset airtime budget bucket. All pure logic, so it runs on `native`.
#include <helpers/Radio2.h>
#include <helpers/TxBudget.h>

typedef Radio2Scheduler S;

static S::Inputs quiet() { return S::Inputs{false, false, false}; }
static S::Inputs txBusy() { return S::Inputs{true, false, false}; }
static S::Inputs rxBusy() { return S::Inputs{false, true, false}; }
static S::Inputs homeDue() { return S::Inputs{false, false, true}; }

// ---- policy -----------------------------------------------------------------

TEST(Radio2Policy, OnlyAdvertsAndChannelsCanCross) {
  for (int t = 0; t <= 0x0F; t++) {
    bool expect = (t == PAYLOAD_TYPE_ADVERT || t == PAYLOAD_TYPE_GRP_TXT || t == PAYLOAD_TYPE_GRP_DATA);
    EXPECT_EQ(expect, radio2TypeCrosses(t, RADIO2_CROSS_ALL)) << "type " << t;
  }
}

TEST(Radio2Policy, CrossSettingSelectsTypes) {
  EXPECT_TRUE(radio2TypeCrosses(PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_ADVERTS));
  EXPECT_FALSE(radio2TypeCrosses(PAYLOAD_TYPE_GRP_TXT, RADIO2_CROSS_ADVERTS));
  EXPECT_FALSE(radio2TypeCrosses(PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_CHANNELS));
  EXPECT_TRUE(radio2TypeCrosses(PAYLOAD_TYPE_GRP_TXT, RADIO2_CROSS_CHANNELS));
  EXPECT_TRUE(radio2TypeCrosses(PAYLOAD_TYPE_GRP_DATA, RADIO2_CROSS_CHANNELS));
  EXPECT_FALSE(radio2TypeCrosses(PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_NONE));
  EXPECT_FALSE(radio2TypeCrosses(PAYLOAD_TYPE_GRP_TXT, RADIO2_CROSS_NONE));
}

TEST(Radio2Policy, NeverCrossingTypesStayOnTheirPresetForEveryCombination) {
  const uint8_t never[] = { PAYLOAD_TYPE_REQ, PAYLOAD_TYPE_RESPONSE, PAYLOAD_TYPE_TXT_MSG, PAYLOAD_TYPE_ACK,
                            PAYLOAD_TYPE_ANON_REQ, PAYLOAD_TYPE_PATH, PAYLOAD_TYPE_TRACE,
                            PAYLOAD_TYPE_MULTIPART, PAYLOAD_TYPE_CONTROL, PAYLOAD_TYPE_RAW_CUSTOM };
  for (uint8_t t : never) {
    for (int flood = 0; flood <= 1; flood++) {
      for (int dir = 1; dir <= 3; dir++) {
        for (int tx = 0; tx <= 1; tx++) {
          EXPECT_EQ(RADIO2_ROUTE_HOME, radio2RouteRetransmit(RADIO2_HOME, flood, t, RADIO2_CROSS_ALL, dir, tx));
          EXPECT_EQ(RADIO2_ROUTE_DROP, radio2RouteRetransmit(RADIO2_ALT, flood, t, RADIO2_CROSS_ALL, dir, tx));
        }
      }
    }
  }
}

TEST(Radio2Policy, DirectTrafficNeverCrosses) {
  EXPECT_EQ(RADIO2_ROUTE_HOME, radio2RouteRetransmit(RADIO2_HOME, false, PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_ALL, RADIO2_DIR_BOTH, true));
  EXPECT_EQ(RADIO2_ROUTE_DROP, radio2RouteRetransmit(RADIO2_ALT, false, PAYLOAD_TYPE_GRP_TXT, RADIO2_CROSS_ALL, RADIO2_DIR_BOTH, true));
}

TEST(Radio2Policy, HomeFloodGetsAnAltCopyOnlyWhenOutAndTxAllowed) {
  EXPECT_EQ(RADIO2_ROUTE_HOME_AND_ALT, radio2RouteRetransmit(RADIO2_HOME, true, PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_ALL, RADIO2_DIR_BOTH, true));
  EXPECT_EQ(RADIO2_ROUTE_HOME_AND_ALT, radio2RouteRetransmit(RADIO2_HOME, true, PAYLOAD_TYPE_GRP_TXT, RADIO2_CROSS_ALL, RADIO2_DIR_OUT, true));
  EXPECT_EQ(RADIO2_ROUTE_HOME, radio2RouteRetransmit(RADIO2_HOME, true, PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_ALL, RADIO2_DIR_IN, true));
  EXPECT_EQ(RADIO2_ROUTE_HOME, radio2RouteRetransmit(RADIO2_HOME, true, PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_ALL, RADIO2_DIR_BOTH, false));
  EXPECT_EQ(RADIO2_ROUTE_HOME, radio2RouteRetransmit(RADIO2_HOME, true, PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_CHANNELS, RADIO2_DIR_BOTH, true));
}

TEST(Radio2Policy, AltFloodIsCarriedHomeOnlyWhenInAllowed_EvenListenOnly) {
  EXPECT_EQ(RADIO2_ROUTE_TO_HOME, radio2RouteRetransmit(RADIO2_ALT, true, PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_ALL, RADIO2_DIR_IN, false));
  EXPECT_EQ(RADIO2_ROUTE_TO_HOME, radio2RouteRetransmit(RADIO2_ALT, true, PAYLOAD_TYPE_GRP_DATA, RADIO2_CROSS_ALL, RADIO2_DIR_BOTH, true));
  EXPECT_EQ(RADIO2_ROUTE_DROP, radio2RouteRetransmit(RADIO2_ALT, true, PAYLOAD_TYPE_ADVERT, RADIO2_CROSS_ALL, RADIO2_DIR_OUT, true));
  EXPECT_EQ(RADIO2_ROUTE_DROP, radio2RouteRetransmit(RADIO2_ALT, true, PAYLOAD_TYPE_GRP_TXT, RADIO2_CROSS_ADVERTS, RADIO2_DIR_BOTH, true));
}

// ---- scheduler ----------------------------------------------------------------

TEST(Radio2Scheduler, IdleUntilStartedAndDoesNothing) {
  S s;
  EXPECT_FALSE(s.isRunning());
  EXPECT_EQ(S::R2_NONE, s.tick(0, quiet()));
  EXPECT_EQ(S::R2_NONE, s.tick(1000000, quiet()));
}

TEST(Radio2Scheduler, RunsOneWindowPerPeriod) {
  S s;
  s.configure(60000, 3000, 2000, 2500);
  s.start(1000);
  EXPECT_EQ(60000u, s.nextWindowIn(1000));
  EXPECT_EQ(S::R2_NONE, s.tick(60999, quiet()));
  EXPECT_EQ(S::R2_GO_ALT, s.tick(61000, quiet()));
  EXPECT_TRUE(s.onAlt());
  EXPECT_EQ(3000u, s.windowRemaining(61000));
  EXPECT_EQ(1000u, s.windowRemaining(63000));
  EXPECT_EQ(S::R2_NONE, s.tick(63999, quiet()));
  EXPECT_EQ(S::R2_GO_HOME, s.tick(64000, quiet()));
  EXPECT_FALSE(s.onAlt());
  // the phase is kept: next window one period after the first was due
  EXPECT_EQ(121000u - 64000u, s.nextWindowIn(64000));
  EXPECT_EQ(S::R2_GO_ALT, s.tick(121000, quiet()));
  EXPECT_EQ(2u, s.windows_run);
}

TEST(Radio2Scheduler, NeverLeavesHomeMidTxMidRxOrWithHomeTrafficDue) {
  S s;
  s.configure(10000, 1000, 5000, 1000);
  s.start(0);
  EXPECT_EQ(S::R2_NONE, s.tick(10000, txBusy()));
  EXPECT_EQ(S::R2_NONE, s.tick(10100, rxBusy()));
  EXPECT_EQ(S::R2_NONE, s.tick(10200, homeDue()));
  EXPECT_EQ(S::R2_WAIT_SAFE, s.state());
  EXPECT_EQ(S::R2_GO_ALT, s.tick(10300, quiet()));
  // window measured from when we actually left
  EXPECT_EQ(1000u, s.windowRemaining(10300));
}

TEST(Radio2Scheduler, SkipsTheWindowWhenHomeNeverGoesQuiet) {
  S s;
  s.configure(10000, 1000, 2000, 1000);
  s.start(0);
  EXPECT_EQ(S::R2_NONE, s.tick(10000, homeDue()));
  EXPECT_EQ(S::R2_NONE, s.tick(11999, homeDue()));
  EXPECT_EQ(S::R2_NONE, s.tick(12000, homeDue()));
  EXPECT_EQ(S::R2_HOME, s.state());
  EXPECT_EQ(1u, s.windows_skipped);
  EXPECT_EQ(0u, s.windows_run);
  // not made up: next attempt one period after the skipped one was due
  EXPECT_EQ(S::R2_NONE, s.tick(19999, quiet()));
  EXPECT_EQ(S::R2_GO_ALT, s.tick(20000, quiet()));
}

TEST(Radio2Scheduler, ZeroWaitMeansGoNowOrSkip) {
  S s;
  s.configure(10000, 1000, 0, 1000);
  s.start(0);
  EXPECT_EQ(S::R2_NONE, s.tick(10000, rxBusy()));
  EXPECT_EQ(1u, s.windows_skipped);
  EXPECT_EQ(S::R2_HOME, s.state());
}

TEST(Radio2Scheduler, ReturnWaitsForTxWithoutLimit) {
  S s;
  s.configure(10000, 1000, 0, 500);
  s.start(0);
  ASSERT_EQ(S::R2_GO_ALT, s.tick(10000, quiet()));
  EXPECT_EQ(S::R2_NONE, s.tick(11000, txBusy()));
  EXPECT_EQ(S::R2_NONE, s.tick(15000, txBusy()));   // past the cap, still mid-TX: stay
  EXPECT_EQ(S::R2_GO_HOME, s.tick(15001, quiet()));
  EXPECT_EQ(0u, s.windows_cut);
}

TEST(Radio2Scheduler, ReturnWaitsForRxUpToTheCap) {
  S s;
  s.configure(10000, 1000, 0, 500);
  s.start(0);
  ASSERT_EQ(S::R2_GO_ALT, s.tick(10000, quiet()));
  EXPECT_EQ(S::R2_NONE, s.tick(11000, rxBusy()));
  EXPECT_EQ(S::R2_NONE, s.tick(11499, rxBusy()));
  EXPECT_EQ(S::R2_GO_HOME, s.tick(11500, rxBusy()));
  EXPECT_EQ(1u, s.windows_cut);
}

TEST(Radio2Scheduler, ReturnAfterRxFinishesIsNotACut) {
  S s;
  s.configure(10000, 1000, 0, 500);
  s.start(0);
  ASSERT_EQ(S::R2_GO_ALT, s.tick(10000, quiet()));
  EXPECT_EQ(S::R2_NONE, s.tick(11000, rxBusy()));
  EXPECT_EQ(S::R2_GO_HOME, s.tick(11200, quiet()));
  EXPECT_EQ(0u, s.windows_cut);
}

TEST(Radio2Scheduler, LongStallDoesNotQueueBackToBackWindows) {
  S s;
  s.configure(10000, 1000, 0, 500);
  s.start(0);
  ASSERT_EQ(S::R2_GO_ALT, s.tick(10000, quiet()));
  ASSERT_EQ(S::R2_GO_HOME, s.tick(55000, quiet()));   // returned very late
  EXPECT_EQ(5000u, s.nextWindowIn(55000));            // next on the grid, in the future
  EXPECT_EQ(S::R2_NONE, s.tick(55001, quiet()));
}

TEST(Radio2Scheduler, HandlesMillisWrap) {
  S s;
  s.configure(10000, 1000, 0, 500);
  uint32_t t0 = 0xFFFFF000u;
  s.start(t0);
  EXPECT_EQ(S::R2_NONE, s.tick(t0 + 9999, quiet()));
  EXPECT_EQ(S::R2_GO_ALT, s.tick(t0 + 10000, quiet()));   // wraps past zero
  EXPECT_EQ(S::R2_GO_HOME, s.tick(t0 + 11000, quiet()));
}

TEST(Radio2Scheduler, StopFromAnyState) {
  S s;
  s.configure(10000, 1000, 0, 500);
  s.start(0);
  ASSERT_EQ(S::R2_GO_ALT, s.tick(10000, quiet()));
  s.stop();
  EXPECT_FALSE(s.isRunning());
  EXPECT_FALSE(s.onAlt());
  EXPECT_EQ(S::R2_NONE, s.tick(20000, quiet()));
}

// ---- alt queue -----------------------------------------------------------------

TEST(Radio2Queue, IsBounded) {
  Radio2Queue<int, 3> q;
  int a, b, c, d;
  EXPECT_TRUE(q.add(&a, 1, 0, 100));
  EXPECT_TRUE(q.add(&b, 1, 0, 100));
  EXPECT_TRUE(q.add(&c, 1, 0, 100));
  EXPECT_TRUE(q.isFull());
  EXPECT_FALSE(q.add(&d, 1, 0, 100));
  EXPECT_EQ(3, q.count());
}

TEST(Radio2Queue, TakesDueByPriorityThenAge) {
  Radio2Queue<int, 4> q;
  int a, b, c, d;
  q.add(&a, 3, 100, 10000);
  q.add(&b, 1, 300, 10000);
  q.add(&c, 3, 50, 10000);
  q.add(&d, 0, 5000, 10000);   // highest priority, but not due yet
  EXPECT_EQ(2, q.countDue(200));
  EXPECT_EQ(&c, q.peekNext(200));
  EXPECT_EQ(&c, q.takeNext(200));
  EXPECT_EQ(&a, q.takeNext(200));
  EXPECT_EQ(nullptr, q.takeNext(200));
  EXPECT_EQ(&d, q.takeNext(6000));
  EXPECT_EQ(&b, q.takeNext(6000));
  EXPECT_EQ(0, q.count());
}

TEST(Radio2Queue, ExpiresByDeadline) {
  Radio2Queue<int, 4> q;
  int a, b;
  q.add(&a, 1, 0, 1000);
  q.add(&b, 1, 0, 5000);
  EXPECT_EQ(nullptr, q.takeExpired(999));
  EXPECT_EQ(&a, q.takeExpired(1000));
  EXPECT_EQ(nullptr, q.takeExpired(1000));
  EXPECT_EQ(&b, q.takeExpired(5000));
  EXPECT_EQ(0, q.count());
}

TEST(Radio2Queue, DrainsWithTakeAny) {
  Radio2Queue<int, 4> q;
  int a, b;
  q.add(&a, 1, 0, 1000);
  q.add(&b, 1, 0, 1000);
  int n = 0;
  while (q.takeAny()) n++;
  EXPECT_EQ(2, n);
}

// ---- CLI config -------------------------------------------------------------------

TEST(Radio2Cli, DefaultsAreOffAndSane) {
  Radio2Prefs p;
  EXPECT_EQ(0, p.enabled);
  EXPECT_FALSE(p.hasParams());
  EXPECT_EQ(60, p.period_s);
  EXPECT_EQ(3000, p.window_ms);
  EXPECT_EQ(120000u, p.ttlMillis());
  EXPECT_EQ(RADIO2_CROSS_ALL, p.cross);
  EXPECT_EQ(RADIO2_DIR_BOTH, p.dir);
  EXPECT_EQ(1, p.tx);
}

TEST(Radio2Cli, OnNeedsParams) {
  Radio2Prefs p;
  char reply[200];
  EXPECT_EQ(RADIO2_CMD_OK, radio2HandleConfigCommand(p, " on", reply));
  EXPECT_EQ(0, p.enabled);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, " params 869.618,62.5,8,8", reply));
  EXPECT_FLOAT_EQ(869.618f, p.freq);
  EXPECT_FLOAT_EQ(62.5f, p.bw);
  EXPECT_EQ(8, p.sf);
  EXPECT_EQ(8, p.cr);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, " on", reply));
  EXPECT_EQ(1, p.enabled);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, " off", reply));
  EXPECT_EQ(0, p.enabled);
}

TEST(Radio2Cli, RejectsBadParams) {
  Radio2Prefs p;
  char reply[200];
  const char* bad[] = { " params", " params 869.6,62.5,8", " params 869.6,62.5,8,8,1", " params 100,62.5,8,8",
                        " params 869.6,1,8,8", " params 869.6,62.5,13,8", " params 869.6,62.5,8,9",
                        " params 869.6,62.5,x,8" };
  for (const char* b : bad) {
    EXPECT_EQ(RADIO2_CMD_OK, radio2HandleConfigCommand(p, b, reply)) << b;
    EXPECT_FALSE(p.hasParams()) << b;
    EXPECT_EQ(0, strncmp(reply, "Err", 3)) << b;
  }
}

TEST(Radio2Cli, TimingSettingsAreRangeChecked) {
  Radio2Prefs p;
  char reply[200];
  EXPECT_EQ(RADIO2_CMD_OK, radio2HandleConfigCommand(p, "period 5", reply));
  EXPECT_EQ(60, p.period_s);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "period 120", reply));
  EXPECT_EQ(120, p.period_s);
  EXPECT_EQ(RADIO2_CMD_OK, radio2HandleConfigCommand(p, "window 100", reply));
  EXPECT_EQ(RADIO2_CMD_OK, radio2HandleConfigCommand(p, "window -5", reply));
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "window 5000", reply));
  EXPECT_EQ(5000, p.window_ms);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "wait 0", reply));
  EXPECT_EQ(0, p.wait_ms);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "ttl 30", reply));
  EXPECT_EQ(30000u, p.ttlMillis());
}

TEST(Radio2Cli, WindowIsCappedToAQuarterOfThePeriod) {
  Radio2Prefs p;
  char reply[200];
  radio2HandleConfigCommand(p, "period 10", reply);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "window 9000", reply));
  EXPECT_EQ(2500u, p.effectiveWindowMs());
  EXPECT_NE(nullptr, strstr(reply, "capped"));
}

TEST(Radio2Cli, PolicySettings) {
  Radio2Prefs p;
  char reply[200];
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "cross adverts", reply));
  EXPECT_EQ(RADIO2_CROSS_ADVERTS, p.cross);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "cross none", reply));
  EXPECT_EQ(RADIO2_CROSS_NONE, p.cross);
  EXPECT_EQ(RADIO2_CMD_OK, radio2HandleConfigCommand(p, "cross dms", reply));
  EXPECT_EQ(RADIO2_CROSS_NONE, p.cross);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "dir in", reply));
  EXPECT_EQ(RADIO2_DIR_IN, p.dir);
  EXPECT_EQ(RADIO2_CMD_CHANGED, radio2HandleConfigCommand(p, "tx off", reply));
  EXPECT_EQ(0, p.tx);
  EXPECT_EQ(RADIO2_CMD_OK, radio2HandleConfigCommand(p, "tx maybe", reply));
}

TEST(Radio2Cli, StatusIsLeftToTheCaller) {
  Radio2Prefs p;
  char reply[200] = "untouched";
  EXPECT_EQ(RADIO2_CMD_UNHANDLED, radio2HandleConfigCommand(p, "status", reply));
  EXPECT_EQ(RADIO2_CMD_UNHANDLED, radio2HandleConfigCommand(p, "status reset", reply));
  EXPECT_STREQ("untouched", reply);
}

TEST(Radio2Cli, ShowsConfig) {
  Radio2Prefs p;
  char reply[200];
  radio2HandleConfigCommand(p, "params 869.618,62.5,8,8", reply);
  EXPECT_EQ(RADIO2_CMD_OK, radio2HandleConfigCommand(p, "", reply));
  EXPECT_STREQ("> off, params 869.618,62.5,8,8, period 60s, window 3000ms, wait 2000ms, ttl 120s, tx on, cross all, dir both", reply);
}

// ---- per-preset airtime bucket ---------------------------------------------------------

TEST(TxBudget, StartsFullAndRefillsAtTheDutyCycle) {
  TxBudget b;
  b.reset(0, 3600000, 0.01f);   // 1 % of an hour = 36 s
  EXPECT_EQ(36000ul, b.budget_ms);
  b.spend(36000);
  EXPECT_EQ(0ul, b.budget_ms);
  b.refill(100000, 3600000, 0.01f);
  EXPECT_EQ(1000ul, b.budget_ms);
  b.refill(100050, 3600000, 0.01f);   // 0.5 ms: nothing added, clock not advanced
  EXPECT_EQ(1000ul, b.budget_ms);
  EXPECT_EQ(100000ul, b.last_update);
}

TEST(TxBudget, NeverExceedsTheMaximumOrGoesNegative) {
  TxBudget b;
  b.reset(0, 3600000, 0.1f);
  b.refill(10000000, 3600000, 0.1f);
  EXPECT_EQ(360000ul, b.budget_ms);
  b.spend(999999);
  EXPECT_EQ(0ul, b.budget_ms);
}

// A loop that refills every few ms must earn as much as one that refills rarely.
TEST(TxBudget, ShortRefillsKeepTheFraction) {
  TxBudget b;
  b.reset(0, 3600000, 0.1f);
  b.spend(360000);
  for (unsigned long t = 0; t <= 100000; t += 19) b.refill(t, 3600000, 0.1f);   // 1.9 ms earned per call
  EXPECT_NEAR(10000.0, (double)b.budget_ms, 10.0);
}

TEST(TxBudget, TwoPresetsAreIndependent) {
  TxBudget home, alt;
  home.reset(0, 3600000, 0.1f);
  alt.reset(0, 3600000, 0.01f);
  home.spend(1000);
  EXPECT_EQ(359000ul, home.budget_ms);
  EXPECT_EQ(36000ul, alt.budget_ms);
}
TEST(Radio2Cli, SanitizeRepairsStoredValues) {
  Radio2Prefs p;
  p.enabled = 7; p.tx = 9; p.cross = 0xFF; p.dir = 0; p.period_s = 1; p.window_ms = 10; p.wait_ms = 60000; p.ttl_s = 60000;
  p.sanitize();
  EXPECT_EQ(0, p.enabled);   // no params: cannot be on
  EXPECT_EQ(1, p.tx);
  EXPECT_EQ(RADIO2_CROSS_ALL, p.cross);
  EXPECT_EQ(RADIO2_DIR_BOTH, p.dir);
  EXPECT_EQ(RADIO2_PERIOD_MIN_S, p.period_s);
  EXPECT_EQ(RADIO2_WINDOW_MIN_MS, p.window_ms);
  EXPECT_EQ(RADIO2_WAIT_MAX_MS, p.wait_ms);
  EXPECT_EQ(RADIO2_TTL_MAX_S, p.ttl_s);

  p.freq = 869.618f; p.bw = 62.5f; p.sf = 8; p.cr = 8; p.enabled = 1;
  p.sanitize();
  EXPECT_EQ(1, p.enabled);
  p.sf = 20;
  p.sanitize();
  EXPECT_FALSE(p.hasParams());
  EXPECT_EQ(0, p.enabled);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
