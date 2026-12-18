#include <gtest/gtest.h>

#include <string>

// Login sweep budget and dead-target hold: the firmware-free tables
// (FlowGuard.h) and their place in the repeater Filter (CLI, order in
// allowPacketForward, access-list exemption, dry-run, prefs file).
#include "../../examples/simple_repeater/Filter.h"

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

// ClientACL.cpp is not in the native build either; the access-list tests only
// need entries appended to the table.
ClientInfo* ClientACL::putClient(const mesh::Identity& id, uint8_t init_perms, bool shared_login) {
  if (num_clients >= MAX_CLIENTS) return nullptr;
  ClientInfo* c = &clients[num_clients++];
  memset(c, 0, sizeof(*c));
  c->id = id;
  c->permissions = init_perms;
  c->shared_login = shared_login;
  return c;
}

namespace {

const uint32_t MIN_MS = 60000UL;

class FixedClock : public mesh::RTCClock {
  uint32_t _now = 1700000000;
public:
  uint32_t getCurrentTime() override { return _now; }
  void setCurrentTime(uint32_t time) override { _now = time; }
};

void fillKey(uint8_t* key, uint8_t first, uint8_t rest = 0x42) {
  memset(key, rest, PUB_KEY_SIZE);
  key[0] = first;
}

mesh::Packet packet(uint8_t route, uint8_t type, uint8_t dst, uint8_t src) {
  mesh::Packet p;
  p.header = route | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, route == ROUTE_TYPE_DIRECT ? 1 : 0);
  memset(p.path, 0, sizeof(p.path));
  memset(p.payload, 0, sizeof(p.payload));
  p.payload[0] = dst;
  p.payload[1] = src;
  p.payload_len = 20;
  return p;
}

mesh::Packet req(uint8_t dst, uint8_t src, uint8_t route = ROUTE_TYPE_FLOOD) {
  return packet(route, PAYLOAD_TYPE_REQ, dst, src);
}
mesh::Packet reply(uint8_t type, uint8_t dst, uint8_t src, uint8_t route = ROUTE_TYPE_FLOOD) {
  return packet(route, type, dst, src);
}
mesh::Packet login(uint8_t dst, const uint8_t* key, uint8_t route = ROUTE_TYPE_FLOOD) {
  mesh::Packet p = packet(route, PAYLOAD_TYPE_ANON_REQ, dst, 0);
  memcpy(&p.payload[1], key, PUB_KEY_SIZE);
  p.payload_len = 1 + PUB_KEY_SIZE + 16;
  return p;
}

}  // namespace

// ---- FlowGuard.h: packet shapes ------------------------------------------------

TEST(FlowGuardShapes, RequestAndReply) {
  uint8_t payload[40] = { 0xB0, 0xA0 };
  uint8_t d = 0, s = 0;
  EXPECT_TRUE(FlowGuard::requestOf(PAYLOAD_TYPE_REQ, payload, 2, &d, &s));
  EXPECT_EQ(0xB0, d);
  EXPECT_EQ(0xA0, s);
  EXPECT_FALSE(FlowGuard::requestOf(PAYLOAD_TYPE_ANON_REQ, payload, 32, &d, &s));   // too short for a key
  EXPECT_TRUE(FlowGuard::requestOf(PAYLOAD_TYPE_ANON_REQ, payload, 33, &d, &s));
  EXPECT_FALSE(FlowGuard::requestOf(PAYLOAD_TYPE_TXT_MSG, payload, 20, &d, &s));
  EXPECT_TRUE(FlowGuard::replyOf(PAYLOAD_TYPE_RESPONSE, payload, 2, &d, &s));
  EXPECT_TRUE(FlowGuard::replyOf(PAYLOAD_TYPE_PATH, payload, 2, &d, &s));
  EXPECT_TRUE(FlowGuard::replyOf(PAYLOAD_TYPE_TXT_MSG, payload, 2, &d, &s));
  EXPECT_FALSE(FlowGuard::replyOf(PAYLOAD_TYPE_REQ, payload, 2, &d, &s));
  EXPECT_FALSE(FlowGuard::replyOf(PAYLOAD_TYPE_RESPONSE, payload, 1, &d, &s));
}

// ---- FlowGuard.h: login sweep -------------------------------------------------------

TEST(FlowGuardSweep, OffAllowsEverything) {
  FlowGuard g;
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 1);
  for (int d = 0; d < 50; d++) EXPECT_TRUE(g.sweepAllow(key, (uint8_t)d, 0, 60, 1000));
  EXPECT_EQ(0u, g.sweepDrops());
}

TEST(FlowGuardSweep, BudgetOfDistinctTargets) {
  FlowGuard g;
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 1);
  EXPECT_TRUE(g.sweepAllow(key, 0x10, 3, 60, 1000));
  EXPECT_TRUE(g.sweepAllow(key, 0x11, 3, 60, 2000));
  EXPECT_TRUE(g.sweepAllow(key, 0x12, 3, 60, 3000));
  EXPECT_FALSE(g.sweepAllow(key, 0x13, 3, 60, 4000));   // a fourth node
  EXPECT_TRUE(g.sweepAllow(key, 0x11, 3, 60, 5000));    // repeats to a used node pass
  EXPECT_EQ(1u, g.sweepDrops());
  EXPECT_EQ(1, g.sweepTracked(60, 5000));
}

TEST(FlowGuardSweep, WindowRunsFromFirstLogin) {
  FlowGuard g;
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 1);
  EXPECT_TRUE(g.sweepAllow(key, 0x10, 1, 10, 0));
  EXPECT_FALSE(g.sweepAllow(key, 0x11, 1, 10, 10 * MIN_MS - 1));
  EXPECT_TRUE(g.sweepAllow(key, 0x11, 1, 10, 10 * MIN_MS));   // new window
  EXPECT_FALSE(g.sweepAllow(key, 0x10, 1, 10, 10 * MIN_MS + 1));
  EXPECT_EQ(0, g.sweepTracked(10, 30 * MIN_MS));
}

TEST(FlowGuardSweep, KeysAreSeparate) {
  FlowGuard g;
  uint8_t a[PUB_KEY_SIZE], b[PUB_KEY_SIZE];
  fillKey(a, 1);
  fillKey(b, 1, 0x43);   // same first byte, different key
  EXPECT_TRUE(g.sweepAllow(a, 0x10, 1, 60, 0));
  EXPECT_TRUE(g.sweepAllow(b, 0x11, 1, 60, 0));
  EXPECT_FALSE(g.sweepAllow(a, 0x11, 1, 60, 0));
  EXPECT_FALSE(g.sweepAllow(b, 0x10, 1, 60, 0));
}

TEST(FlowGuardSweep, FullTableEvictsOldestWindow) {
  FlowGuard g;
  uint8_t key[PUB_KEY_SIZE];
  for (int i = 0; i < SWEEP_SLOTS; i++) {
    fillKey(key, (uint8_t)i);
    EXPECT_TRUE(g.sweepAllow(key, 0x10, 1, 60, (uint32_t)i * 1000));
  }
  fillKey(key, 0xEE);
  EXPECT_TRUE(g.sweepAllow(key, 0x10, 1, 60, 20000));   // pushes out key 0
  fillKey(key, 0);
  EXPECT_TRUE(g.sweepAllow(key, 0x11, 1, 60, 21000));   // key 0 starts afresh (pushing out key 1)
  fillKey(key, 2);
  EXPECT_FALSE(g.sweepAllow(key, 0x11, 1, 60, 21000));  // key 2 is still remembered
}

TEST(FlowGuardSweep, TargetsAreCapped) {
  FlowGuard g;
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 1);
  for (int d = 0; d < SWEEP_TARGETS_MAX; d++) EXPECT_TRUE(g.sweepAllow(key, (uint8_t)d, 200, 60, 0));
  EXPECT_FALSE(g.sweepAllow(key, 0xF0, 200, 60, 0));
}

TEST(FlowGuardSweep, SaltChangesTheKeyHash) {
  FlowGuard g;
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 1);
  uint32_t h1 = g.keyHash(key);
  g.setSalt(12345);
  EXPECT_NE(h1, g.keyHash(key));
}

// ---- FlowGuard.h: dead target ---------------------------------------------------------

TEST(FlowGuardDead, HoldsAfterUnansweredRequests) {
  FlowGuard g;
  uint32_t t = 1000;
  for (int i = 0; i < 3; i++) EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 3, 10, t += 1000));
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 3, 10, t += 1000));   // the fourth waits
  EXPECT_EQ(1, g.deadHeld(t));
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 3, 10, t + 10 * MIN_MS - 4000));
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 3, 10, 4000 + 10 * MIN_MS));   // one per 10 minutes
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 3, 10, 5000 + 10 * MIN_MS));
  EXPECT_EQ(3u, g.deadDrops());
}

TEST(FlowGuardDead, ReplyClearsTheFlow) {
  FlowGuard g;
  for (int i = 0; i < 2; i++) g.deadAllow(0xB0, 0xA0, 2, 10, 1000);
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 2, 10, 2000));
  g.deadReply(0xA1, 0xB0);   // a reply to someone else: no effect
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 2, 10, 3000));
  g.deadReply(0xA0, 0xB0);   // B answers A
  EXPECT_EQ(1u, g.deadCleared());
  EXPECT_EQ(0, g.deadHeld(3000));
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 2, 10, 4000));
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 2, 10, 5000));
}

TEST(FlowGuardDead, ReplyBeforeThresholdResetsCount) {
  FlowGuard g;
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 2, 10, 1000));
  g.deadReply(0xA0, 0xB0);
  EXPECT_EQ(0u, g.deadCleared());   // was not held
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 2, 10, 2000));
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 2, 10, 3000));
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 2, 10, 4000));
}

TEST(FlowGuardDead, DirectionsAndPairsAreSeparate) {
  FlowGuard g;
  g.deadAllow(0xB0, 0xA0, 1, 10, 1000);
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 1, 10, 2000));
  EXPECT_TRUE(g.deadAllow(0xA0, 0xB0, 1, 10, 2000));   // B asking A is another flow
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA1, 1, 10, 2000));   // so is C asking B
}

TEST(FlowGuardDead, QuietFlowStartsOver) {
  FlowGuard g;
  g.deadAllow(0xB0, 0xA0, 1, 10, 1000);
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 1, 10, 2000));
  EXPECT_EQ(0, g.deadHeld(2000 + DEAD_QUIET_MS));
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 1, 10, 2000 + DEAD_QUIET_MS));
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 1, 10, 3000 + DEAD_QUIET_MS));   // held again after 1 more
}

TEST(FlowGuardDead, FullTableKeepsHeldFlows) {
  FlowGuard g;
  g.deadAllow(0xB0, 0xA0, 1, 10, 0);   // held, and the oldest
  for (int i = 1; i < DEAD_SLOTS; i++) EXPECT_TRUE(g.deadAllow(0xC0, (uint8_t)i, 5, 10, (uint32_t)i));
  EXPECT_TRUE(g.deadAllow(0xD0, 0x01, 5, 10, 100));   // evicts an open flow, not the held one
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 1, 10, 200));
  EXPECT_EQ(DEAD_SLOTS, g.deadTracked(200));
}

TEST(FlowGuardDead, TakenOverSlotStartsFromNothing) {
  FlowGuard g;
  for (int i = 0; i < DEAD_SLOTS; i++) {   // a full table of held flows
    g.deadAllow(0xC0, (uint8_t)i, 1, 10, (uint32_t)i);
  }
  EXPECT_EQ(DEAD_SLOTS, g.deadHeld(100));
  // a new flow takes the least recently active slot, without its state
  EXPECT_TRUE(g.deadAllow(0xD0, 0x01, 2, 10, 100));
  EXPECT_TRUE(g.deadAllow(0xD0, 0x01, 2, 10, 101));
  EXPECT_FALSE(g.deadAllow(0xD0, 0x01, 2, 10, 102));
  EXPECT_EQ(DEAD_SLOTS, g.deadHeld(102));   // C0<-00 is gone, D0<-01 is held
  EXPECT_TRUE(g.deadAllow(0xC0, 0x00, 1, 10, 103));   // the evicted flow starts again
}

TEST(FlowGuardDead, QuietSlotTakenOverStartsFromNothing) {
  FlowGuard g;
  g.deadAllow(0xC0, 0x00, 1, 10, 0);   // held
  for (int i = 1; i < DEAD_SLOTS; i++) g.deadAllow(0xC0, (uint8_t)i, 5, 10, DEAD_QUIET_MS);
  // C0<-00 has been quiet a day: its slot is reused, not its held state
  EXPECT_TRUE(g.deadAllow(0xD0, 0x01, 2, 10, DEAD_QUIET_MS + 1));
  EXPECT_TRUE(g.deadAllow(0xD0, 0x01, 2, 10, DEAD_QUIET_MS + 2));
  EXPECT_FALSE(g.deadAllow(0xD0, 0x01, 2, 10, DEAD_QUIET_MS + 3));
}

TEST(FlowGuardUndo, PutsBackWhatThePacketChanged) {
  FlowGuard g;
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 1);
  g.forgetUndo();
  EXPECT_TRUE(g.sweepAllow(key, 0x10, 1, 60, 0));
  EXPECT_TRUE(g.deadAllow(0x10, 0x01, 1, 10, 0));
  g.undo();   // the packet was dropped after all
  g.forgetUndo();
  EXPECT_TRUE(g.sweepAllow(key, 0x11, 1, 60, 1));    // 0x10 was never used
  EXPECT_TRUE(g.deadAllow(0x10, 0x01, 1, 10, 1));    // and that request never counted
  g.forgetUndo();   // next packet
  EXPECT_FALSE(g.deadAllow(0x10, 0x01, 1, 10, 2));
  g.undo();   // a drop by the check itself changed nothing to put back
  EXPECT_FALSE(g.deadAllow(0x10, 0x01, 1, 10, 3));
  EXPECT_FALSE(g.sweepAllow(key, 0x12, 1, 60, 3));
}

TEST(FlowGuardDead, SurvivesMillisWrap) {
  FlowGuard g;
  g.deadAllow(0xB0, 0xA0, 1, 1, 0xFFFFFF00UL);
  EXPECT_FALSE(g.deadAllow(0xB0, 0xA0, 1, 1, 0x00000100UL));
  EXPECT_TRUE(g.deadAllow(0xB0, 0xA0, 1, 1, 0xFFFFFF00UL + MIN_MS));
}

// ---- wired into the Filter -------------------------------------------------------------

class GuardFilterTest : public ::testing::Test {
protected:
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override {
    g_mock_millis = 1000;
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
    for (int t = 0; t <= 8; t++) {   // no shared limits: only the checks under test drop
      char cmd[32];
      snprintf(cmd, sizeof(cmd), "filter rate %d 0 0", t);
      run(cmd);
    }
  }

  std::string run(const char* cmd) { return runOn(filter, cmd); }

  std::string runOn(Filter& f, const char* cmd) {
    char buf[160];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    f.handleCommand(&fs, buf, reply);
    return reply;
  }

  bool pass(mesh::Packet p) { return filter.allowPacketForward(&p); }

  void addAcl(const uint8_t* key, uint8_t permissions = 3) {
    mesh::Identity id;
    memcpy(id.pub_key, key, PUB_KEY_SIZE);
    ClientInfo* c = acl.putClient(id, permissions);
    ASSERT_NE(nullptr, c);
  }
};

TEST_F(GuardFilterTest, CliShowsAndSets) {
  EXPECT_NE(std::string::npos, run("filter flow").find(", sweep off, dead off"));
  EXPECT_EQ("> Filter: OK", run("filter flow sweep 4 30"));
  EXPECT_EQ("> Filter: OK", run("filter flow dead 5 15"));
  EXPECT_NE(std::string::npos, run("filter flow").find(", sweep 4/30m, dead 5/15m"));
  EXPECT_EQ("> Filter: flow sweep off", run("filter flow sweep off"));
  EXPECT_EQ("> Filter: flow dead off", run("filter flow dead off"));
  EXPECT_NE(std::string::npos, run("filter flow").find(", sweep off, dead off"));
  EXPECT_LT(run("filter flow").size(), (size_t)FILTER_REPLY_SIZE - 1);
}

TEST_F(GuardFilterTest, HelpNamesThem) {
  std::string limits = run("filter help limits");
  EXPECT_NE(std::string::npos, limits.find("|flow|sweep|dead]")) << limits;
  EXPECT_NE(std::string::npos, run("filter flow bogus").find("sweep|dead"));
}

TEST_F(GuardFilterTest, CliRejectsBadArguments) {
  std::string sweep_err = "> Filter: syntax error 'filter flow sweep <targets 1-8> <minutes 1-1440> | off'";
  std::string dead_err = "> Filter: syntax error 'filter flow dead <requests 1-50> <minutes 1-1440> | off'";
  EXPECT_EQ(sweep_err, run("filter flow sweep"));
  EXPECT_EQ(sweep_err, run("filter flow sweep 0 30"));
  EXPECT_EQ(sweep_err, run("filter flow sweep 9 30"));
  EXPECT_EQ(sweep_err, run("filter flow sweep 4 1441"));
  EXPECT_EQ(sweep_err, run("filter flow sweep 4"));
  EXPECT_EQ(dead_err, run("filter flow dead 51 10"));
  EXPECT_EQ(dead_err, run("filter flow dead 5 0"));
  EXPECT_EQ(dead_err, run("filter flow dead x y"));
  EXPECT_NE(std::string::npos, run("filter flow").find(", sweep off, dead off"));
}

TEST_F(GuardFilterTest, SweepWorksWithFlowOff) {
  run("filter flow sweep 2 60");
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 0x99);
  EXPECT_TRUE(pass(login(0x10, key)));
  EXPECT_TRUE(pass(login(0x11, key)));
  EXPECT_FALSE(pass(login(0x12, key)));
  EXPECT_TRUE(pass(login(0x10, key)));
  EXPECT_EQ("sweep on, keys 1/16, drops 1", run("filter stats sweep"));
}

TEST_F(GuardFilterTest, SweepExemptsAccessListKey) {
  run("filter flow sweep 1 60");
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 0x99);
  addAcl(key);
  EXPECT_TRUE(pass(login(0x10, key)));
  EXPECT_TRUE(pass(login(0x11, key)));
  EXPECT_TRUE(pass(login(0x12, key)));
}

TEST_F(GuardFilterTest, SweepGuestEntryIsNotExempt) {
  run("filter flow sweep 1 60");
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 0x99);
  addAcl(key, 0);   // guest role
  EXPECT_TRUE(pass(login(0x10, key)));
  EXPECT_FALSE(pass(login(0x11, key)));
}

TEST_F(GuardFilterTest, DirectLoginsOnlyWithFlowDirect) {
  run("filter flow sweep 1 60");
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 0x99);
  EXPECT_TRUE(pass(login(0x10, key, ROUTE_TYPE_DIRECT)));
  EXPECT_TRUE(pass(login(0x11, key, ROUTE_TYPE_DIRECT)));   // direct: not looked at
  run("filter flow direct on");
  EXPECT_TRUE(pass(login(0x10, key, ROUTE_TYPE_DIRECT)));
  EXPECT_FALSE(pass(login(0x11, key, ROUTE_TYPE_DIRECT)));
}

TEST_F(GuardFilterTest, DeadTargetHeldThenRevivedByReply) {
  run("filter flow dead 3 10");
  for (int i = 0; i < 3; i++) EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  EXPECT_FALSE(pass(req(0xB0, 0xA0)));
  EXPECT_TRUE(pass(req(0xB1, 0xA0)));   // another target is fine
  EXPECT_EQ("dead on, flows 2/32, held 1, drops 1, revived 0", run("filter stats dead"));
  // the answer comes back direct, over a learned route: still seen
  EXPECT_TRUE(pass(reply(PAYLOAD_TYPE_RESPONSE, 0xA0, 0xB0, ROUTE_TYPE_DIRECT)));
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  EXPECT_EQ("dead on, flows 2/32, held 0, drops 1, revived 1", run("filter stats dead"));
}

TEST_F(GuardFilterTest, DeadTargetOneRequestPerHold) {
  run("filter flow dead 1 5");
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  EXPECT_FALSE(pass(req(0xB0, 0xA0)));
  g_mock_millis += 5 * MIN_MS;
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  EXPECT_FALSE(pass(req(0xB0, 0xA0)));
}

TEST_F(GuardFilterTest, DeadTargetIgnoresDirectRequests) {
  run("filter flow dead 1 10");
  run("filter flow direct on");
  for (int i = 0; i < 5; i++) EXPECT_TRUE(pass(req(0xB0, 0xA0, ROUTE_TYPE_DIRECT)));
  EXPECT_EQ("dead on, flows 0/32, held 0, drops 0, revived 0", run("filter stats dead"));
}

TEST_F(GuardFilterTest, RequestsDroppedLaterDoNotCount) {
  run("filter flow dead 2 10");
  run("filter rate 0 1 60");   // one REQ a minute gets past the shared limit
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  for (int i = 0; i < 5; i++) EXPECT_FALSE(pass(req(0xB0, 0xA0)));   // rate drops: not counted
  EXPECT_EQ("dead on, flows 1/32, held 0, drops 0, revived 0", run("filter stats dead"));
  g_mock_millis += 60000;
  clock.setCurrentTime(clock.getCurrentTime() + 60);   // the rate limit runs on the RTC
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));   // the second relayed one: now held
  EXPECT_EQ("dead on, flows 1/32, held 1, drops 0, revived 0", run("filter stats dead"));
}

TEST_F(GuardFilterTest, SweepTargetGivenBackWhenDroppedLater) {
  run("filter flow sweep 1 60");
  run("filter rate 7 1 60");
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 0x99);
  uint8_t other[PUB_KEY_SIZE];
  fillKey(other, 0x98);
  EXPECT_TRUE(pass(login(0x10, other)));   // uses the shared login budget
  EXPECT_FALSE(pass(login(0x10, key)));    // dropped by the rate limit: 0x10 not used up
  g_mock_millis += 60000;
  clock.setCurrentTime(clock.getCurrentTime() + 60);   // the rate limit runs on the RTC
  EXPECT_TRUE(pass(login(0x11, key)));     // so 0x11 can still be its one target
  EXPECT_EQ("sweep on, keys 2/16, drops 0", run("filter stats sweep"));
}

TEST_F(GuardFilterTest, DeadTargetCountsLogins) {
  run("filter flow dead 2 10");
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 0xA0);
  EXPECT_TRUE(pass(login(0xB0, key)));
  EXPECT_TRUE(pass(login(0xB0, key)));
  EXPECT_FALSE(pass(login(0xB0, key)));
  // the login answer goes to the key's hash byte
  EXPECT_TRUE(pass(reply(PAYLOAD_TYPE_RESPONSE, 0xA0, 0xB0)));
  EXPECT_TRUE(pass(login(0xB0, key)));
}

TEST_F(GuardFilterTest, DeadTargetExemptsAccessList) {
  run("filter flow dead 1 10");
  uint8_t admin[PUB_KEY_SIZE], node[PUB_KEY_SIZE];
  fillKey(admin, 0xA0);
  fillKey(node, 0xB0);
  addAcl(admin);
  EXPECT_TRUE(pass(req(0xB5, 0xA0)));   // from an ACL contact
  EXPECT_TRUE(pass(req(0xB5, 0xA0)));
  addAcl(node);
  EXPECT_TRUE(pass(req(0xB0, 0xA7)));   // to an ACL contact
  EXPECT_TRUE(pass(req(0xB0, 0xA7)));
  EXPECT_TRUE(pass(req(0xB6, 0xA7)));
  EXPECT_FALSE(pass(req(0xB6, 0xA7)));
}

TEST_F(GuardFilterTest, DryRunCountsButForwards) {
  run("filter flow dead 1 10");
  run("filter dryrun on");
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  EXPECT_EQ("dead on, flows 1/32, held 1, drops 1, revived 0", run("filter stats dead"));
}

TEST_F(GuardFilterTest, FilterOffForwardsEverything) {
  run("filter flow dead 1 10");
  run("filter off");
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
}

TEST_F(GuardFilterTest, FlowClearForgetsTables) {
  run("filter flow dead 1 10");
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
  EXPECT_FALSE(pass(req(0xB0, 0xA0)));
  run("filter flow clear");
  EXPECT_TRUE(pass(req(0xB0, 0xA0)));
}

TEST_F(GuardFilterTest, SettingsSurviveReloadAndReset) {
  run("filter flow sweep 3 45");
  run("filter flow dead 7 20");
  Filter reloaded{acl, clock};
  ASSERT_TRUE(reloaded.load(&fs));
  EXPECT_NE(std::string::npos, runOn(reloaded, "filter flow").find(", sweep 3/45m, dead 7/20m"));
  runOn(reloaded, "filter reset");
  EXPECT_NE(std::string::npos, runOn(reloaded, "filter flow").find(", sweep off, dead off"));
}

TEST_F(GuardFilterTest, OlderPrefsFileLoadsBothOff) {
  run("filter flow sweep 3 45");
  run("filter flow dead 7 20");
  fs.raw(FILTER_PREFS_FILE).resize(offsetof(FilterPrefs, guard));
  Filter older{acl, clock};
  ASSERT_TRUE(older.load(&fs));
  EXPECT_NE(std::string::npos, runOn(older, "filter flow").find(", sweep off, dead off"));
}

TEST_F(GuardFilterTest, CorruptFieldsAreRepaired) {
  run("filter flow sweep 3 45");
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  FlowGuardPrefs bad;
  bad.sweep_targets = 200;
  bad.dead_requests = 5;
  bad.sweep_mins = 0;
  bad.dead_mins = 60000;
  memcpy(&raw[offsetof(FilterPrefs, guard)], &bad, sizeof(bad));
  Filter loaded{acl, clock};
  ASSERT_TRUE(loaded.load(&fs));
  EXPECT_NE(std::string::npos, runOn(loaded, "filter flow").find(", sweep off, dead 5/1440m"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
