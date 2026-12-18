#include <gtest/gtest.h>

#include <string>

// The per-flow limiter wired into the repeater Filter: the CLI, its place in
// allowPacketForward (filter on/off, dry-run, direct on/off), the saved-airtime
// stat and the prefs file. The limiter itself is tested in test_flow_limiter.
#include "../../examples/simple_repeater/Filter.h"

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

namespace {

class FixedClock : public mesh::RTCClock {
  uint32_t _now = 1700000000;
public:
  uint32_t getCurrentTime() override { return _now; }
  void setCurrentTime(uint32_t time) override { _now = time; }
};

// Bills every packet 100 ms of airtime, so the saved-airtime stat is checkable.
class AirRadio : public mesh::Radio {
public:
  int recvRaw(uint8_t*, int) override { return 0; }
  uint32_t getEstAirtimeFor(int len_bytes) override { (void)len_bytes; return 100; }
  float packetScore(float, int) override { return 0; }
  bool startSendRaw(const uint8_t*, int) override { return true; }
  bool isSendComplete() override { return true; }
  void onSendFinished() override {}
  bool isInRecvMode() const override { return true; }
};

mesh::Packet packet(uint8_t route, uint8_t type, uint8_t dst, uint8_t src, uint8_t hops = 0) {
  mesh::Packet p;
  p.header = route | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, hops);
  memset(p.path, 0, sizeof(p.path));
  memset(p.payload, 0, sizeof(p.payload));
  p.payload[0] = dst;
  p.payload[1] = src;
  p.payload_len = 20;
  return p;
}

mesh::Packet floodReq(uint8_t dst, uint8_t src) { return packet(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_REQ, dst, src); }
mesh::Packet directReq(uint8_t dst, uint8_t src) { return packet(ROUTE_TYPE_DIRECT, PAYLOAD_TYPE_REQ, dst, src, 1); }

class FlowTest : public ::testing::Test {
protected:
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  AirRadio radio;
  Filter filter{acl, clock};

  void SetUp() override {
    g_mock_millis = 1000;
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
    run("filter rate 0 0 0");   // no shared REQ limit, so only the flow limiter drops
    run("filter rate 2 0 0");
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

  int send(mesh::Packet p, int n) {
    int passed = 0;
    for (int i = 0; i < n; i++) passed += filter.allowPacketForward(&p) ? 1 : 0;
    return passed;
  }
};

}  // namespace

TEST_F(FlowTest, OffByDefault) {
  EXPECT_EQ("> Filter: flow off, direct off, acl x4, req 3/60s, conv 6/20s, group 10/12s, anon 4/150s, sweep off, dead off",
            run("filter flow"));
  EXPECT_EQ(send(floodReq(1, 2), 20), 20);
}

TEST_F(FlowTest, LimitsEachFlowOnItsOwn) {
  EXPECT_EQ("> Filter: flow on", run("filter flow on"));
  EXPECT_EQ(send(floodReq(1, 2), 10), 3);
  // another pair still has its whole budget
  EXPECT_EQ(send(floodReq(1, 3), 10), 3);
  // and refills after a third of the period
  g_mock_millis += 20000;
  EXPECT_EQ(send(floodReq(1, 2), 10), 1);
}

TEST_F(FlowTest, ConvAndGroupClasses) {
  run("filter flow on");
  run("filter flow conv 2 60");
  EXPECT_EQ(send(packet(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_TXT_MSG, 5, 6), 5), 2);
  EXPECT_EQ(send(packet(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_PATH, 5, 6), 5), 0);   // same flow

  run("filter flow group 2 60");
  mesh::Packet g1 = packet(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, 0x42, 0, 1);
  g1.path[0] = 0xA1;
  mesh::Packet g2 = g1;
  g2.path[0] = 0xB2;   // same channel, entered through another first hop
  EXPECT_EQ(send(g1, 5), 2);
  EXPECT_EQ(send(g2, 5), 2);
}

TEST_F(FlowTest, FilterOffBypassesFlows) {
  run("filter flow on");
  run("filter off");
  EXPECT_EQ(send(floodReq(1, 2), 10), 10);
}

TEST_F(FlowTest, DirectOnlyWhenAsked) {
  run("filter flow on");
  EXPECT_EQ(send(directReq(1, 2), 10), 10);   // direct untouched by default
  EXPECT_EQ("> Filter: flow direct on", run("filter flow direct on"));
  EXPECT_EQ(send(directReq(1, 4), 10), 3);
  std::string stats = run("filter stats flow");
  EXPECT_NE(std::string::npos, stats.find("req: 7")) << stats;
  EXPECT_NE(std::string::npos, stats.find("direct: 7")) << stats;
}

TEST_F(FlowTest, DryRunCountsButForwards) {
  filter.setRadio(&radio);
  run("filter flow on");
  run("filter dryrun on");
  EXPECT_EQ(send(floodReq(1, 2), 10), 10);
  std::string stats = run("filter stats flow");
  EXPECT_NE(std::string::npos, stats.find("req: 7")) << stats;
  std::string air = run("filter stats air");
  EXPECT_NE(std::string::npos, air.find("700 ms")) << air;   // 7 drops x 100 ms
}

TEST_F(FlowTest, DropsCountTowardSavedAirtime) {
  filter.setRadio(&radio);
  run("filter flow on");
  EXPECT_EQ(send(floodReq(1, 2), 13), 3);
  std::string air = run("filter stats air");
  EXPECT_NE(std::string::npos, air.find("1000 ms")) << air;   // 10 drops x 100 ms
}

TEST_F(FlowTest, ClassBurstZeroTurnsClassOff) {
  run("filter flow on");
  EXPECT_EQ("> Filter: OK", run("filter flow req 0 60"));
  EXPECT_EQ(send(floodReq(1, 2), 10), 10);
  EXPECT_NE(std::string::npos, run("filter flow").find("req off"));
}

TEST_F(FlowTest, ClearRefillsEveryFlow) {
  run("filter flow on");
  EXPECT_EQ(send(floodReq(1, 2), 10), 3);
  EXPECT_EQ("> Filter: flow table cleared", run("filter flow clear"));
  EXPECT_EQ(send(floodReq(1, 2), 10), 3);
}

TEST_F(FlowTest, CliRangeChecks) {
  EXPECT_NE(std::string::npos, run("filter flow req 256 60").find("<burst> range"));
  EXPECT_NE(std::string::npos, run("filter flow req 3 0").find("<secs> range"));
  EXPECT_NE(std::string::npos, run("filter flow req 3 3601").find("<secs> range"));
  EXPECT_NE(std::string::npos, run("filter flow req x 60").find("<burst> range"));
  EXPECT_NE(std::string::npos, run("filter flow req 3").find("syntax error"));
  EXPECT_NE(std::string::npos, run("filter flow acl 0").find("<acl> range"));
  EXPECT_NE(std::string::npos, run("filter flow acl 17").find("<acl> range"));
  EXPECT_NE(std::string::npos, run("filter flow direct maybe").find("syntax error"));
  EXPECT_NE(std::string::npos, run("filter flow bogus").find("filter flow ["));
  EXPECT_EQ("> Filter: OK", run("filter flow acl 8"));
  EXPECT_NE(std::string::npos, run("filter flow").find("acl x8"));
}

TEST_F(FlowTest, StatsLine) {
  run("filter flow on");
  send(floodReq(1, 2), 5);
  std::string stats = run("filter stats flow");
  EXPECT_EQ("flow on, tracked 1/32, machine 0, evicted 0, drops req: 2, conv: 0, group: 0, anon: 0, direct: 0", stats);
  filter.resetStats();
  EXPECT_NE(std::string::npos, run("filter stats flow").find("req: 0"));
}

TEST_F(FlowTest, HelpNamesFlow) {
  // first line the commands, second line the stats topics
  std::string limits = run("filter help limits");
  size_t stats = limits.find("\n> filter stats [");
  ASSERT_NE(std::string::npos, stats) << limits;
  EXPECT_NE(std::string::npos, limits.substr(0, stats).find("|flow")) << limits;
  EXPECT_NE(std::string::npos, limits.substr(stats).find("|flow")) << limits;
}

TEST_F(FlowTest, SettingsSurviveARebootAndReset) {
  run("filter flow on");
  run("filter flow direct on");
  run("filter flow acl 2");
  run("filter flow anon 1 300");
  const std::string shown = run("filter flow");

  Filter rebooted{acl, clock};
  ASSERT_TRUE(rebooted.load(&fs));
  EXPECT_EQ(shown, runOn(rebooted, "filter flow"));

  runOn(rebooted, "filter reset");
  EXPECT_EQ("> Filter: flow off, direct off, acl x4, req 3/60s, conv 6/20s, group 10/12s, anon 4/150s, sweep off, dead off",
            runOn(rebooted, "filter flow"));
}

TEST_F(FlowTest, AnOlderFileLoadsFlowDefaults) {
  run("filter flow on");
  run("filter flow req 9 9");
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  raw.resize(offsetof(FilterPrefs, flow));   // where the previous firmware's struct ended

  Filter older{acl, clock};
  ASSERT_TRUE(older.load(&fs));
  EXPECT_EQ("> Filter: flow off, direct off, acl x4, req 3/60s, conv 6/20s, group 10/12s, anon 4/150s, sweep off, dead off",
            runOn(older, "filter flow"));
}

// A file from before the small checks (it ends at whitelist_hash_only) loads
// both later sets with their defaults: the small checks, then the flow limiter.
TEST_F(FlowTest, AFileFromBeforeTheSmallChecksLoadsBothSetsWithDefaults) {
  run("filter multipart on");
  run("filter hops unscoped 2 3");
  run("filter advert time on");
  run("filter advert time 90");
  run("filter flow on");
  run("filter flow req 9 9");
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  ASSERT_LT(offsetof(FilterPrefs, whitelist_hash_only), offsetof(FilterPrefs, multipart_check));
  ASSERT_LT(offsetof(FilterPrefs, advert_skew_mins), offsetof(FilterPrefs, flow));
  raw.resize(offsetof(FilterPrefs, multipart_check));

  Filter older{acl, clock};
  ASSERT_TRUE(older.load(&fs));
  EXPECT_EQ("> Filter: multipart check off", runOn(older, "filter multipart"));
  EXPECT_EQ("> Filter: no unscoped hop limits", runOn(older, "filter hops unscoped"));
  std::string adv = runOn(older, "filter advert time");
  EXPECT_NE(std::string::npos, adv.find("advert time off, skew 60m")) << adv;
  EXPECT_EQ("> Filter: flow off, direct off, acl x4, req 3/60s, conv 6/20s, group 10/12s, anon 4/150s, sweep off, dead off",
            runOn(older, "filter flow"));
}

TEST_F(FlowTest, CorruptFlowFieldsAreClamped) {
  run("filter flow on");
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  FlowPrefs bad;
  bad.enabled = 7;
  bad.direct = 9;
  bad.acl_mult = 0;
  bad.rules[FLOW_REQ].secs = 0;
  bad.rules[FLOW_CONV].secs = 60000;
  memcpy(&raw[offsetof(FilterPrefs, flow)], &bad, sizeof(bad));

  Filter loaded{acl, clock};
  ASSERT_TRUE(loaded.load(&fs));
  EXPECT_EQ("> Filter: flow on, direct on, acl x1, req 3/1s, conv 6/3600s, group 10/12s, anon 4/150s, sweep off, dead off",
            runOn(loaded, "filter flow"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
