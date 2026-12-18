#include <gtest/gtest.h>

#include <string>

#include "../../examples/simple_repeater/Filter.h"

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

namespace {

const uint32_t NOW = 1780000000;   // a set clock (after MessageAge::CLOCK_SET_AFTER)

class FixedClock : public mesh::RTCClock {
  uint32_t _now = NOW;
public:
  uint32_t getCurrentTime() override { return _now; }
  void setCurrentTime(uint32_t time) override { _now = time; }
};

mesh::Packet makePacket(uint8_t route, uint8_t type, uint8_t hops, uint16_t code0 = 0) {
  mesh::Packet p;
  p.header = route | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, hops);
  p.transport_codes[0] = code0;
  p.transport_codes[1] = 0;
  memset(p.path, 0, sizeof(p.path));
  memset(p.payload, 0, sizeof(p.payload));
  p.payload_len = 4;
  return p;
}

mesh::Packet flood(uint8_t type, uint8_t hops) { return makePacket(ROUTE_TYPE_FLOOD, type, hops); }
mesh::Packet scoped(uint8_t type, uint8_t hops) { return makePacket(ROUTE_TYPE_TRANSPORT_FLOOD, type, hops, 0x1234); }
mesh::Packet codeZero(uint8_t type, uint8_t hops) { return makePacket(ROUTE_TYPE_TRANSPORT_FLOOD, type, hops, 0); }

mesh::Packet multipart(uint8_t inner, uint8_t hops, uint8_t route = ROUTE_TYPE_FLOOD) {
  mesh::Packet p = makePacket(route, PAYLOAD_TYPE_MULTIPART, hops);
  p.payload[0] = (uint8_t)((2 << 4) | inner);   // 2 parts still to come, then the carried type
  p.payload_len = 8;
  return p;
}

mesh::Packet advert(uint8_t key_byte, uint32_t ts, uint8_t hops = 0) {
  mesh::Packet p = flood(PAYLOAD_TYPE_ADVERT, hops);
  memset(p.payload, key_byte, ADVTIME_KEY_LEN);
  memcpy(&p.payload[ADVTIME_KEY_LEN], &ts, 4);
  p.payload_len = ADVTIME_KEY_LEN + 4 + 64;
  return p;
}

}  // namespace

// ---- FilterChecks.h -------------------------------------------------------------

TEST(FilterChecks, MultipartInnerReadsLowNibble) {
  mesh::Packet p = multipart(PAYLOAD_TYPE_REQ, 0);
  EXPECT_EQ(PAYLOAD_TYPE_REQ, FilterChecks::multipartInner(&p));
  p = multipart(PAYLOAD_TYPE_ACK, 0);
  EXPECT_EQ(PAYLOAD_TYPE_ACK, FilterChecks::multipartInner(&p));
}

TEST(FilterChecks, MultipartInnerRejectsOtherPackets) {
  mesh::Packet p = flood(PAYLOAD_TYPE_REQ, 0);
  EXPECT_EQ(-1, FilterChecks::multipartInner(&p));   // not MULTIPART
  p = multipart(PAYLOAD_TYPE_MULTIPART, 0);
  EXPECT_EQ(-1, FilterChecks::multipartInner(&p));   // nested
  p = multipart(0x0F, 0);
  EXPECT_EQ(-1, FilterChecks::multipartInner(&p));   // unknown type
  p = multipart(PAYLOAD_TYPE_REQ, 0);
  p.payload_len = 0;
  EXPECT_EQ(-1, FilterChecks::multipartInner(&p));   // empty
  EXPECT_EQ(-1, FilterChecks::multipartInner(nullptr));
}

TEST(FilterChecks, UnscopedHopsOnlyHitUnscopedFloods) {
  mesh::Packet p = flood(PAYLOAD_TYPE_REQ, 2);
  EXPECT_TRUE(FilterChecks::overUnscopedHops(&p, 2));
  EXPECT_FALSE(FilterChecks::overUnscopedHops(&p, 3));
  EXPECT_FALSE(FilterChecks::overUnscopedHops(&p, FILTER_HOPS_OFF));

  p = codeZero(PAYLOAD_TYPE_REQ, 2);   // transport code 0 counts as un-scoped
  EXPECT_TRUE(FilterChecks::overUnscopedHops(&p, 2));

  p = scoped(PAYLOAD_TYPE_REQ, 10);
  EXPECT_FALSE(FilterChecks::overUnscopedHops(&p, 2));

  p = makePacket(ROUTE_TYPE_DIRECT, PAYLOAD_TYPE_REQ, 10);
  EXPECT_FALSE(FilterChecks::overUnscopedHops(&p, 2));
}

TEST(FilterChecks, UnscopedZeroDropsEvenNeighbours) {
  mesh::Packet p = flood(PAYLOAD_TYPE_ANON_REQ, 0);
  EXPECT_TRUE(FilterChecks::overUnscopedHops(&p, 0));
}

TEST(FilterChecks, HopCheckUsesBothLimitsOfTheGivenType) {
  PayloadPrefs prefs[PAYLOAD_TYPE_COUNT] = {};
  uint8_t unscoped[PAYLOAD_TYPE_COUNT];
  memset(unscoped, FILTER_HOPS_OFF, sizeof(unscoped));
  for (auto& pp : prefs) pp.hops_max = 8;
  prefs[PAYLOAD_TYPE_REQ].hops_max = 4;
  unscoped[PAYLOAD_TYPE_REQ] = 2;

  mesh::Packet p = multipart(PAYLOAD_TYPE_REQ, 5);
  EXPECT_EQ(FilterChecks::HOP_TYPE, FilterChecks::hopCheck(&p, PAYLOAD_TYPE_REQ, prefs, unscoped));
  p = multipart(PAYLOAD_TYPE_REQ, 3);
  EXPECT_EQ(FilterChecks::HOP_UNSCOPED, FilterChecks::hopCheck(&p, PAYLOAD_TYPE_REQ, prefs, unscoped));
  p = multipart(PAYLOAD_TYPE_REQ, 1);
  EXPECT_EQ(FilterChecks::HOP_OK, FilterChecks::hopCheck(&p, PAYLOAD_TYPE_REQ, prefs, unscoped));
  p = multipart(PAYLOAD_TYPE_REQ, 3, ROUTE_TYPE_TRANSPORT_FLOOD);
  p.transport_codes[0] = 0x55;
  EXPECT_EQ(FilterChecks::HOP_OK, FilterChecks::hopCheck(&p, PAYLOAD_TYPE_REQ, prefs, unscoped));
  EXPECT_EQ(FilterChecks::HOP_OK, FilterChecks::hopCheck(&p, 0x0F, prefs, unscoped));
}

TEST(FilterChecks, ParseUnscopedMax) {
  uint8_t v = 0;
  EXPECT_TRUE(FilterChecks::parseUnscopedMax("off", &v));
  EXPECT_EQ(FILTER_HOPS_OFF, v);
  EXPECT_TRUE(FilterChecks::parseUnscopedMax("0", &v));
  EXPECT_EQ(0, v);
  EXPECT_TRUE(FilterChecks::parseUnscopedMax("64", &v));
  EXPECT_EQ(64, v);
  EXPECT_FALSE(FilterChecks::parseUnscopedMax("65", &v));
  EXPECT_FALSE(FilterChecks::parseUnscopedMax("-1", &v));
  EXPECT_FALSE(FilterChecks::parseUnscopedMax("2x", &v));
  EXPECT_FALSE(FilterChecks::parseUnscopedMax("", &v));
  EXPECT_FALSE(FilterChecks::parseUnscopedMax("9999", &v));
}

// ---- AdvertTime.h -------------------------------------------------------------

TEST(AdvertTime, ReplayIsNotNewerThanTheLastRelayed) {
  AdvertTime t;
  uint8_t key[ADVTIME_KEY_LEN];
  memset(key, 7, sizeof(key));

  EXPECT_EQ(ADVTIME_PASS, t.check(key, NOW - 100, NOW, 60));
  t.record(key, NOW - 100, NOW, 60);
  EXPECT_EQ(ADVTIME_REPLAY, t.check(key, NOW - 100, NOW, 60));   // the same advert again
  EXPECT_EQ(ADVTIME_REPLAY, t.check(key, NOW - 5000, NOW, 60));  // an older one
  EXPECT_EQ(ADVTIME_PASS, t.check(key, NOW - 99, NOW, 60));      // a newer one

  uint8_t other[ADVTIME_KEY_LEN];
  memset(other, 8, sizeof(other));
  EXPECT_EQ(ADVTIME_PASS, t.check(other, NOW - 5000, NOW, 60));  // per origin
}

TEST(AdvertTime, RecordKeepsTheNewestStamp) {
  AdvertTime t;
  uint8_t key[ADVTIME_KEY_LEN];
  memset(key, 1, sizeof(key));
  t.record(key, NOW, NOW, 60);
  t.record(key, NOW - 1000, NOW, 60);
  EXPECT_EQ(ADVTIME_REPLAY, t.check(key, NOW - 10, NOW, 60));
  EXPECT_EQ(1, t.getCount());
}

TEST(AdvertTime, FutureOnlyWhenOurClockIsSet) {
  AdvertTime t;
  uint8_t key[ADVTIME_KEY_LEN];
  memset(key, 2, sizeof(key));
  EXPECT_EQ(ADVTIME_PASS, t.check(key, NOW + 60 * 60, NOW, 60));       // exactly at the skew
  EXPECT_EQ(ADVTIME_FUTURE, t.check(key, NOW + 60 * 60 + 1, NOW, 60));
  EXPECT_EQ(ADVTIME_PASS, t.check(key, NOW + 60 * 60 + 1, NOW, 120));
  // our clock unset (boot date 2024): nothing is judged to be in the future
  const uint32_t unset_now = 1715770351;
  EXPECT_EQ(ADVTIME_PASS, t.check(key, NOW + 999999, unset_now, 60));
}

TEST(AdvertTime, OriginWithUnsetClockIsNeverAReplay) {
  AdvertTime t;
  uint8_t key[ADVTIME_KEY_LEN];
  memset(key, 3, sizeof(key));
  const uint32_t boot = 1715770351;   // origin's clock never set
  t.record(key, boot + 100, NOW, 60);
  EXPECT_EQ(0, t.getCount());   // not even remembered
  EXPECT_EQ(ADVTIME_PASS, t.check(key, boot + 50, NOW, 60));

  // a set stamp is remembered; a later reboot to an unset clock still passes
  t.record(key, NOW - 10, NOW, 60);
  EXPECT_EQ(ADVTIME_PASS, t.check(key, boot + 5, NOW, 60));
}

TEST(AdvertTime, StampRecordedWhileOurClockWasUnsetGoesStale) {
  AdvertTime t;
  uint8_t key[ADVTIME_KEY_LEN];
  memset(key, 4, sizeof(key));
  const uint32_t unset_now = 1715770351;
  t.record(key, NOW + 86400 * 30, unset_now, 60);   // origin a month ahead, we could not tell
  // once our clock is set that stamp no longer blocks the origin's real adverts
  EXPECT_EQ(ADVTIME_PASS, t.check(key, NOW, NOW, 60));
  t.record(key, NOW, NOW, 60);
  EXPECT_EQ(ADVTIME_REPLAY, t.check(key, NOW - 1, NOW, 60));
}

TEST(AdvertTime, BoundedTableForgetsTheOldestStamps) {
  AdvertTime t;
  uint8_t key[ADVTIME_KEY_LEN];
  memset(key, 0, sizeof(key));
  const int origins = ADVTIME_SETS * ADVTIME_WAYS * 4;
  for (int i = 0; i < origins; i++) {
    memcpy(key, &i, sizeof(i));
    t.record(key, NOW - 100000 + i, NOW, 60);
  }
  EXPECT_LE(t.getCount(), t.getCapacity());
  EXPECT_GT(t.getCount(), t.getCapacity() / 2);
  // the most recent origin is still known
  int last = origins - 1;
  memcpy(key, &last, sizeof(last));
  EXPECT_EQ(ADVTIME_REPLAY, t.check(key, NOW - 100000 + last, NOW, 60));
  t.clear();
  EXPECT_EQ(0, t.getCount());
  EXPECT_EQ(ADVTIME_PASS, t.check(key, NOW - 100000 + last, NOW, 60));
}

TEST(AdvertTime, ParseSkew) {
  uint16_t v = 0;
  EXPECT_TRUE(AdvertTime::parseSkew("1", &v));
  EXPECT_EQ(1, v);
  EXPECT_TRUE(AdvertTime::parseSkew("10080", &v));
  EXPECT_EQ(10080, v);
  EXPECT_FALSE(AdvertTime::parseSkew("0", &v));
  EXPECT_FALSE(AdvertTime::parseSkew("10081", &v));
  EXPECT_FALSE(AdvertTime::parseSkew("on", &v));
  EXPECT_FALSE(AdvertTime::parseSkew("", &v));
}

// ---- the Filter, end to end -----------------------------------------------------

namespace {

class SmallChecksTest : public ::testing::Test {
protected:
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override {
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
  }

  std::string run(const char* cmd) {
    char buf[96];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    filter.handleCommand(&fs, buf, reply);
    return reply;
  }

  bool has(const std::string& s, const char* needle) { return s.find(needle) != std::string::npos; }
};

}  // namespace

TEST_F(SmallChecksTest, AllOffByDefault) {
  EXPECT_EQ("> Filter: multipart check off", run("filter multipart"));
  EXPECT_EQ("> Filter: no unscoped hop limits", run("filter hops unscoped"));
  EXPECT_TRUE(has(run("filter advert time"), "advert time off, skew 60m")) << run("filter advert time");

  mesh::Packet p = multipart(PAYLOAD_TYPE_REQ, 7);
  run("filter hops 0 2");
  EXPECT_TRUE(filter.allowPacketForward(&p));   // multipart check off: only MULTIPART's own limit (8)
}

TEST_F(SmallChecksTest, MultipartMeetsTheCarriedTypesHopLimit) {
  run("filter hops 0 2");
  EXPECT_EQ("> Filter: multipart check on", run("filter multipart on"));

  mesh::Packet far = multipart(PAYLOAD_TYPE_REQ, 2);
  EXPECT_FALSE(filter.allowPacketForward(&far));
  mesh::Packet near = multipart(PAYLOAD_TYPE_REQ, 1);
  EXPECT_TRUE(filter.allowPacketForward(&near));
  mesh::Packet ack = multipart(PAYLOAD_TYPE_ACK, 5);   // ACK keeps its own limit of 8
  EXPECT_TRUE(filter.allowPacketForward(&ack));

  std::string stats = run("filter stats multipart");
  EXPECT_TRUE(has(stats, "Multipart on, dropped 1 [ 00: 1 ]")) << stats;
}

TEST_F(SmallChecksTest, MultipartMeetsTheCarriedTypesUnscopedLimit) {
  run("filter multipart on");
  run("filter hops unscoped 7 1");
  mesh::Packet p = multipart(PAYLOAD_TYPE_ANON_REQ, 1);
  EXPECT_FALSE(filter.allowPacketForward(&p));
  mesh::Packet s = multipart(PAYLOAD_TYPE_ANON_REQ, 1, ROUTE_TYPE_TRANSPORT_FLOOD);
  s.transport_codes[0] = 0x4242;
  EXPECT_TRUE(filter.allowPacketForward(&s));
}

TEST_F(SmallChecksTest, UnscopedHopLimitLeavesScopedFloodsAlone) {
  EXPECT_EQ("> Filter: OK", run("filter hops unscoped 7 1"));   // ANON_REQ (logins)
  EXPECT_EQ("> Unscoped max hops: 07:1", run("filter hops unscoped"));

  mesh::Packet local = flood(PAYLOAD_TYPE_ANON_REQ, 0);
  EXPECT_TRUE(filter.allowPacketForward(&local));
  mesh::Packet far = flood(PAYLOAD_TYPE_ANON_REQ, 1);
  EXPECT_FALSE(filter.allowPacketForward(&far));
  mesh::Packet zero = codeZero(PAYLOAD_TYPE_ANON_REQ, 3);
  EXPECT_FALSE(filter.allowPacketForward(&zero));
  mesh::Packet sc = scoped(PAYLOAD_TYPE_ANON_REQ, 5);
  EXPECT_TRUE(filter.allowPacketForward(&sc));
  mesh::Packet sc_over = scoped(PAYLOAD_TYPE_ANON_REQ, 8);   // the normal limit still holds
  EXPECT_FALSE(filter.allowPacketForward(&sc_over));
  mesh::Packet other = flood(PAYLOAD_TYPE_REQ, 5);
  EXPECT_TRUE(filter.allowPacketForward(&other));

  std::string stats = run("filter stats unscoped");
  EXPECT_EQ("[TYPE: DROPS(MAX)]\n07: 2(1)", stats);

  EXPECT_EQ("> Filter: OK", run("filter hops unscoped 7 off"));
  EXPECT_TRUE(filter.allowPacketForward(&far));
  EXPECT_EQ("[TYPE: DROPS(MAX)]\n07: 2(off)", run("filter stats unscoped"));
}

TEST_F(SmallChecksTest, UnscopedHopsCliErrors) {
  EXPECT_TRUE(has(run("filter hops unscoped 12 1"), "<type> range is 0-11"));
  EXPECT_TRUE(has(run("filter hops unscoped 7 65"), "range is 0-64, or off"));
  EXPECT_TRUE(has(run("filter hops unscoped 7"), "syntax error"));
  EXPECT_EQ("> Filter: OK", run("filter hops 7 3"));   // the normal form still works
}

TEST_F(SmallChecksTest, AdvertTimeDropsReplaysAndFutureStamps) {
  EXPECT_EQ("> Filter: advert time on", run("filter advert time on"));

  mesh::Packet first = advert(0xAB, NOW - 600);
  EXPECT_TRUE(filter.allowPacketForward(&first));
  mesh::Packet replay = advert(0xAB, NOW - 600);
  EXPECT_FALSE(filter.allowPacketForward(&replay));
  mesh::Packet older = advert(0xAB, NOW - 3600);
  EXPECT_FALSE(filter.allowPacketForward(&older));
  mesh::Packet newer = advert(0xAB, NOW - 60);
  EXPECT_TRUE(filter.allowPacketForward(&newer));

  mesh::Packet future = advert(0xCD, NOW + 2 * 3600);
  EXPECT_FALSE(filter.allowPacketForward(&future));
  EXPECT_EQ("> Filter: OK", run("filter advert time 180"));
  EXPECT_TRUE(filter.allowPacketForward(&future));

  std::string stats = run("filter stats advert");
  EXPECT_TRUE(has(stats, "Advert time: on, skew 180m, replay 2, future 1")) << stats;

  run("filter advert clear");
  EXPECT_TRUE(filter.allowPacketForward(&older));   // forgotten
}

TEST_F(SmallChecksTest, AdvertTimeSkewCliErrors) {
  EXPECT_TRUE(has(run("filter advert time 0"), "error"));
  EXPECT_TRUE(has(run("filter advert time maybe"), "error"));
  EXPECT_EQ("> Filter: OK", run("filter advert time 1"));
  EXPECT_TRUE(has(run("filter advert time"), "skew 1m"));
  EXPECT_EQ("> Filter: OK", run("filter advert 2"));   // the window form still works
}

TEST_F(SmallChecksTest, DroppedReplayIsNotRecorded) {
  // a replay of an advert the rate limiter dropped must not count as relayed
  run("filter advert time on");
  run("filter rate 4 1 3600");
  mesh::Packet a = advert(0x10, NOW - 100);
  EXPECT_TRUE(filter.allowPacketForward(&a));
  mesh::Packet b = advert(0x11, NOW - 100);
  EXPECT_FALSE(filter.allowPacketForward(&b));   // rate
  run("filter rate 4 100 3600");
  EXPECT_TRUE(filter.allowPacketForward(&b));    // not seen as a replay of itself
}

TEST_F(SmallChecksTest, DryRunCountsButForwards) {
  run("filter dryrun on");
  run("filter hops unscoped 7 0");
  run("filter multipart on");
  run("filter hops 0 1");
  run("filter advert time on");
  mesh::Packet u = flood(PAYLOAD_TYPE_ANON_REQ, 0);
  EXPECT_TRUE(filter.allowPacketForward(&u));
  mesh::Packet m = multipart(PAYLOAD_TYPE_REQ, 3);
  EXPECT_TRUE(filter.allowPacketForward(&m));
  mesh::Packet f = advert(0x22, NOW + 86400);
  EXPECT_TRUE(filter.allowPacketForward(&f));
  EXPECT_EQ("[TYPE: DROPS(MAX)]\n07: 1(0)", run("filter stats unscoped"));
  EXPECT_TRUE(has(run("filter stats multipart"), "dropped 1"));
  EXPECT_TRUE(has(run("filter stats advert"), "future 1"));
}

TEST_F(SmallChecksTest, FilterOffSkipsEverything) {
  run("filter hops unscoped 7 0");
  run("filter off");
  mesh::Packet u = flood(PAYLOAD_TYPE_ANON_REQ, 0);
  EXPECT_TRUE(filter.allowPacketForward(&u));
  EXPECT_EQ("[TYPE: DROPS(MAX)]\n07: 0(0)", run("filter stats unscoped"));
}

TEST_F(SmallChecksTest, SettingsSurviveSaveAndLoad) {
  run("filter multipart on");
  run("filter hops unscoped 2 3");
  run("filter advert time on");
  run("filter advert time 90");

  Filter again{acl, clock};
  ASSERT_TRUE(again.load(&fs));
  char buf[64], reply[FILTER_REPLY_SIZE];
  strcpy(buf, "filter multipart");
  again.handleCommand(&fs, buf, reply);
  EXPECT_STREQ("> Filter: multipart check on", reply);
  strcpy(buf, "filter hops unscoped");
  again.handleCommand(&fs, buf, reply);
  EXPECT_STREQ("> Unscoped max hops: 02:3", reply);
  strcpy(buf, "filter advert time");
  again.handleCommand(&fs, buf, reply);
  EXPECT_NE(nullptr, strstr(reply, "advert time on, skew 90m")) << reply;
}

TEST_F(SmallChecksTest, OlderShorterFileLoadsDefaults) {
  run("filter multipart on");
  run("filter hops unscoped 2 3");
  run("filter advert time on");
  run("filter advert time 90");
  // cut the file back to what firmware before these checks wrote, then load it
  // into the same filter: the values still in memory must not survive
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  raw.resize(offsetof(FilterPrefs, multipart_check));
  ASSERT_TRUE(filter.load(&fs));
  EXPECT_EQ("> Filter: multipart check off", run("filter multipart"));
  EXPECT_EQ("> Filter: no unscoped hop limits", run("filter hops unscoped"));
  EXPECT_TRUE(has(run("filter advert time"), "advert time off, skew 60m")) << run("filter advert time");
}

TEST_F(SmallChecksTest, HelpListsTheNewCommands) {
  // first line the commands, second line the stats topics
  std::string limits = run("filter help limits");
  size_t stats = limits.find("\n> filter stats [");
  ASSERT_NE(std::string::npos, stats) << limits;
  EXPECT_TRUE(has(limits.substr(0, stats), "|multipart")) << limits;
  EXPECT_TRUE(has(limits.substr(stats), "|unscoped|multipart")) << limits;
}

TEST_F(SmallChecksTest, StatsResetClearsTheNewCounters) {
  run("filter hops unscoped 7 0");
  mesh::Packet u = flood(PAYLOAD_TYPE_ANON_REQ, 0);
  EXPECT_FALSE(filter.allowPacketForward(&u));
  filter.resetStats();
  EXPECT_EQ("[TYPE: DROPS(MAX)]\n07: 0(0)", run("filter stats unscoped"));
}
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
