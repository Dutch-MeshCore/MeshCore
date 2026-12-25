#include <gtest/gtest.h>

#include <string>

// Full-key rules: the firmware-free part (KeyRules.h) and its place in the
// repeater Filter (CLI, allowPacketForward, dry-run, prefs file).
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

void fillKey(uint8_t* key, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3, uint8_t rest = 0x55) {
  memset(key, rest, PUB_KEY_SIZE);
  key[0] = b0;
  key[1] = b1;
  key[2] = b2;
  key[3] = b3;
}

KeyRule rule(const char* hex, uint16_t secs = 0) {
  KeyRule r;
  EXPECT_TRUE(FilterKeys::parse(hex, &r)) << hex;
  r.secs = secs;
  return r;
}

mesh::Packet advert(const uint8_t* key, uint8_t route = ROUTE_TYPE_FLOOD) {
  mesh::Packet p;
  p.header = route | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memset(p.path, 0, sizeof(p.path));
  memset(p.payload, 0, sizeof(p.payload));
  memcpy(p.payload, key, PUB_KEY_SIZE);
  p.payload_len = PUB_KEY_SIZE + 4 + 64;
  return p;
}

mesh::Packet login(uint8_t dst, const uint8_t* key, uint8_t route = ROUTE_TYPE_FLOOD) {
  mesh::Packet p;
  p.header = route | (PAYLOAD_TYPE_ANON_REQ << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, route == ROUTE_TYPE_DIRECT ? 1 : 0);
  memset(p.path, 0, sizeof(p.path));
  memset(p.payload, 0, sizeof(p.payload));
  p.payload[0] = dst;
  memcpy(&p.payload[1], key, PUB_KEY_SIZE);
  p.payload_len = 1 + PUB_KEY_SIZE + 20;
  return p;
}

}  // namespace

// ---- KeyRules.h ----------------------------------------------------------------

TEST(KeyRules, ParseAcceptsEightToSixteenEvenDigits) {
  KeyRule r;
  EXPECT_TRUE(FilterKeys::parse("a1b2c3d4", &r));
  EXPECT_EQ(4, r.len);
  EXPECT_EQ(0xA1, r.prefix[0]);
  EXPECT_EQ(0xD4, r.prefix[3]);
  EXPECT_TRUE(FilterKeys::parse("0102030405060708", &r));
  EXPECT_EQ(8, r.len);
  EXPECT_EQ(0, r.secs);
}

TEST(KeyRules, ParseRejectsBadInput) {
  KeyRule r;
  r.len = 99;
  EXPECT_FALSE(FilterKeys::parse("a1b2c3", &r));               // too short
  EXPECT_FALSE(FilterKeys::parse("a1b2c3d4e", &r));            // odd
  EXPECT_FALSE(FilterKeys::parse("0102030405060708aa", &r));   // too long
  EXPECT_FALSE(FilterKeys::parse("a1b2c3zz", &r));             // not hex
  EXPECT_FALSE(FilterKeys::parse("", &r));
  EXPECT_FALSE(FilterKeys::parse(nullptr, &r));
  EXPECT_EQ(99, r.len);   // untouched
}

TEST(KeyRules, FormatIsUpperCaseHex) {
  char hex[2 * FILTER_KEY_MAX_LEN + 1];
  FilterKeys::format(hex, sizeof(hex), rule("a1b2c3d4e5"));
  EXPECT_STREQ("A1B2C3D4E5", hex);
}

TEST(KeyRules, PacketKeyOnlyForAdvertAndLogin) {
  uint8_t payload[64] = {};
  EXPECT_EQ(payload, FilterKeys::packetKey(PAYLOAD_TYPE_ADVERT, payload, 32));
  EXPECT_EQ(nullptr, FilterKeys::packetKey(PAYLOAD_TYPE_ADVERT, payload, 31));
  EXPECT_EQ(payload + 1, FilterKeys::packetKey(PAYLOAD_TYPE_ANON_REQ, payload, 33));
  EXPECT_EQ(nullptr, FilterKeys::packetKey(PAYLOAD_TYPE_ANON_REQ, payload, 32));
  EXPECT_EQ(nullptr, FilterKeys::packetKey(PAYLOAD_TYPE_REQ, payload, 64));
  EXPECT_EQ(nullptr, FilterKeys::packetKey(PAYLOAD_TYPE_GRP_TXT, payload, 64));
}

TEST(KeyRules, LongestPrefixWins) {
  KeyRule list[FILTER_KEY_COUNT] = {};
  FilterKeys::add(list, FILTER_KEY_COUNT, rule("A1B2C3D4"));        // slot 0, block
  FilterKeys::add(list, FILTER_KEY_COUNT, rule("A1B2C3D4E5", 60));  // slot 1, throttle
  uint8_t key[PUB_KEY_SIZE];
  fillKey(key, 0xA1, 0xB2, 0xC3, 0xD4);
  key[4] = 0xE5;
  EXPECT_EQ(1, FilterKeys::findMatch(list, FILTER_KEY_COUNT, key));
  key[4] = 0xE6;
  EXPECT_EQ(0, FilterKeys::findMatch(list, FILTER_KEY_COUNT, key));
  key[3] = 0x00;
  EXPECT_EQ(-1, FilterKeys::findMatch(list, FILTER_KEY_COUNT, key));
}

TEST(KeyRules, AddUpdatesSameprefixAndFillsUp) {
  KeyRule list[FILTER_KEY_COUNT] = {};
  EXPECT_EQ(0, FilterKeys::add(list, FILTER_KEY_COUNT, rule("A1B2C3D4", 10)));
  EXPECT_EQ(0, FilterKeys::add(list, FILTER_KEY_COUNT, rule("a1b2c3d4", 20)));   // same prefix: updated
  EXPECT_EQ(20, list[0].secs);
  char hex[9];
  for (int i = 1; i < FILTER_KEY_COUNT; i++) {
    snprintf(hex, sizeof(hex), "%08X", (unsigned)i);
    EXPECT_EQ(i, FilterKeys::add(list, FILTER_KEY_COUNT, rule(hex)));
  }
  EXPECT_EQ(-1, FilterKeys::add(list, FILTER_KEY_COUNT, rule("FFFFFFFF")));   // full
  EXPECT_EQ(3, FilterKeys::remove(list, FILTER_KEY_COUNT, rule("00000003")));
  EXPECT_EQ(-1, FilterKeys::remove(list, FILTER_KEY_COUNT, rule("00000003")));
  EXPECT_EQ(3, FilterKeys::add(list, FILTER_KEY_COUNT, rule("FFFFFFFF")));    // reuses the hole
}

TEST(KeyRules, SanitizeEmptiesImpossibleLengths) {
  KeyRule list[FILTER_KEY_COUNT] = {};
  list[0] = rule("A1B2C3D4");
  list[1].len = 3;
  list[2].len = 9;
  FilterKeys::sanitize(list, FILTER_KEY_COUNT);
  EXPECT_EQ(4, list[0].len);
  EXPECT_EQ(0, list[1].len);
  EXPECT_EQ(0, list[2].len);
}

TEST(KeyRuleState, BlockRuleAlwaysDrops) {
  KeyRule list[FILTER_KEY_COUNT] = {};
  list[0] = rule("A1B2C3D4", 0);
  KeyRuleState st;
  EXPECT_FALSE(st.allow(list, 0, 1000));
  EXPECT_FALSE(st.allow(list, 0, 1000000));
  EXPECT_EQ(2u, st.drops(0));
  EXPECT_EQ(2u, st.total());
}

TEST(KeyRuleState, ThrottleLetsOnePerPeriod) {
  KeyRule list[FILTER_KEY_COUNT] = {};
  list[2] = rule("A1B2C3D4", 60);
  KeyRuleState st;
  EXPECT_TRUE(st.allow(list, 2, 0));         // the first one passes, even at millis 0
  EXPECT_FALSE(st.allow(list, 2, 59999));
  EXPECT_TRUE(st.allow(list, 2, 60000));
  EXPECT_FALSE(st.allow(list, 2, 60001));
  EXPECT_EQ(2u, st.drops(2));
}

TEST(KeyRuleState, ThrottleSurvivesMillisWrap) {
  KeyRule list[FILTER_KEY_COUNT] = {};
  list[0] = rule("A1B2C3D4", 10);
  KeyRuleState st;
  EXPECT_TRUE(st.allow(list, 0, 0xFFFFFF00UL));
  EXPECT_FALSE(st.allow(list, 0, 0x00000100UL));   // 512 ms later
  EXPECT_TRUE(st.allow(list, 0, 0x00002800UL));    // ~10.5 s later
}

TEST(KeyRuleState, ForgetResetsSlot) {
  KeyRule list[FILTER_KEY_COUNT] = {};
  list[0] = rule("A1B2C3D4", 60);
  KeyRuleState st;
  EXPECT_TRUE(st.allow(list, 0, 1000));
  EXPECT_FALSE(st.allow(list, 0, 2000));
  st.forget(0);
  EXPECT_EQ(0u, st.drops(0));
  EXPECT_TRUE(st.allow(list, 0, 3000));
}

// ---- wired into the Filter ---------------------------------------------------------

class KeyFilterTest : public ::testing::Test {
protected:
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};
  uint8_t bad[PUB_KEY_SIZE];
  uint8_t good[PUB_KEY_SIZE];

  void SetUp() override {
    g_mock_millis = 1000;
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
    run("filter rate 4 0 0");   // no shared advert / login limits: only the key rules drop
    run("filter rate 7 0 0");
    fillKey(bad, 0xA1, 0xB2, 0xC3, 0xD4);
    fillKey(good, 0x11, 0x22, 0x33, 0x44);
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
};

TEST_F(KeyFilterTest, CliAddListRemoveClear) {
  EXPECT_EQ("None", run("filter key list"));
  EXPECT_EQ("> Filter: key A1B2C3D4 added", run("filter key add a1b2c3d4"));
  EXPECT_EQ("> Filter: key 1122334455 added", run("filter key add 1122334455 300"));
  EXPECT_EQ("A1B2C3D4 block, 1122334455 300s", run("filter key list"));
  EXPECT_EQ("> Filter: key A1B2C3D4 added", run("filter key add A1B2C3D4 60"));   // update
  EXPECT_EQ("A1B2C3D4 60s, 1122334455 300s", run("filter key list"));
  EXPECT_EQ("> Filter: key 1122334455 removed", run("filter key remove 1122334455"));
  EXPECT_EQ("Failed", run("filter key remove 1122334455"));
  EXPECT_EQ("> Filter: key rules cleared", run("filter key clear"));
  EXPECT_EQ("None", run("filter key list"));
}

TEST_F(KeyFilterTest, CliRejectsBadArguments) {
  EXPECT_EQ("> Filter: error key prefix is 8-16 hex digits", run("filter key add a1b2c3"));
  EXPECT_EQ("> Filter: error key prefix is 8-16 hex digits", run("filter key add a1b2c3d4xx"));
  EXPECT_EQ("> Filter: error <secs> range is 0-65535 (0 = block)", run("filter key add a1b2c3d4 70000"));
  EXPECT_EQ("> Filter: error <secs> range is 0-65535 (0 = block)", run("filter key add a1b2c3d4 soon"));
  std::string help = run("filter key");
  EXPECT_EQ(0u, help.find("> filter key ["));
  EXPECT_EQ(help, run("filter key bogus"));
  EXPECT_EQ(help, run("filter key add"));
  EXPECT_EQ("None", run("filter key list"));
}

TEST_F(KeyFilterTest, CliFullListIsReadInPages) {
  char cmd[48];
  for (int i = 0; i < FILTER_KEY_COUNT; i++) {
    snprintf(cmd, sizeof(cmd), "filter key add %08X%08X 65535", (unsigned)i + 1, 0xFFFFFFFFu);
    ASSERT_NE(std::string::npos, run(cmd).find("added"));
  }
  EXPECT_EQ("> Filter: error key list is full", run("filter key add FFFFFFFF"));

  // every rule shows up exactly once across the pages, for both commands
  for (const char* base : { "filter key list", "filter stats key" }) {
    std::string all;
    long from = 1;
    for (int page = 0; page < FILTER_KEY_COUNT; page++) {
      snprintf(cmd, sizeof(cmd), "%s %ld", base, from);
      std::string reply = run(cmd);
      ASSERT_LT(reply.size(), (size_t)FILTER_REPLY_SIZE) << reply;
      size_t more = reply.find("more: ");
      all += reply;
      if (more == std::string::npos) break;
      long next = atol(reply.c_str() + more + 6);
      ASSERT_GT(next, from) << reply;
      from = next;
    }
    for (int i = 0; i < FILTER_KEY_COUNT; i++) {
      snprintf(cmd, sizeof(cmd), "%08X%08X", (unsigned)i + 1, 0xFFFFFFFFu);
      size_t at = all.find(cmd);
      EXPECT_NE(std::string::npos, at) << base << " lacks " << cmd;
      EXPECT_EQ(std::string::npos, all.find(cmd, at + 1)) << base << " repeats " << cmd;
    }
  }
  EXPECT_EQ(run("filter key list"), run("filter key list 1"));
  EXPECT_EQ("None", run("filter key list 17"));
}

TEST_F(KeyFilterTest, ThrottlePeriodGivenBackWhenDroppedLater) {
  run("filter key add A1B2C3D4 10");
  run("filter rate 4 1 3600");   // one advert an hour gets past the shared limit
  EXPECT_TRUE(pass(advert(bad)));
  g_mock_millis += 10000;
  EXPECT_FALSE(pass(advert(bad)));   // passes the key rule, dropped by the rate limit
  EXPECT_FALSE(pass(advert(bad)));   // so the key rule's period is still unused here
  EXPECT_EQ("A1B2C3D4 10s: 0", run("filter stats key"));
}

TEST_F(KeyFilterTest, BlocksAdvertAndLoginByKey) {
  run("filter key add A1B2C3D4");
  EXPECT_FALSE(pass(advert(bad)));
  EXPECT_FALSE(pass(login(0x77, bad)));
  EXPECT_TRUE(pass(advert(good)));
  EXPECT_TRUE(pass(login(0x77, good)));
  EXPECT_EQ("A1B2C3D4 block: 2", run("filter stats key"));
}

TEST_F(KeyFilterTest, AppliesToDirectLogins) {
  run("filter key add A1B2C3D4");
  EXPECT_FALSE(pass(login(0x77, bad, ROUTE_TYPE_DIRECT)));
  EXPECT_TRUE(pass(login(0x77, good, ROUTE_TYPE_DIRECT)));
}

TEST_F(KeyFilterTest, ThrottleRuleOnePerPeriod) {
  run("filter key add A1B2C3D4 30");
  EXPECT_TRUE(pass(advert(bad)));
  g_mock_millis += 10000;
  EXPECT_FALSE(pass(advert(bad)));
  g_mock_millis += 20000;
  EXPECT_TRUE(pass(advert(bad)));
  EXPECT_EQ("A1B2C3D4 30s: 1", run("filter stats key"));
}

TEST_F(KeyFilterTest, NarrowerRuleOverridesBroadBlock) {
  run("filter key add A1B2C3D4");
  run("filter key add A1B2C3D45555 60");   // bad[4..] is 0x55
  EXPECT_TRUE(pass(advert(bad)));
  EXPECT_FALSE(pass(advert(bad)));   // throttled by the narrower rule
  uint8_t other[PUB_KEY_SIZE];
  fillKey(other, 0xA1, 0xB2, 0xC3, 0xD4, 0x66);
  EXPECT_FALSE(pass(advert(other)));   // only the broad block matches
}

TEST_F(KeyFilterTest, DryRunCountsButForwards) {
  run("filter key add A1B2C3D4");
  run("filter dryrun on");
  EXPECT_TRUE(pass(advert(bad)));
  EXPECT_EQ("A1B2C3D4 block: 1", run("filter stats key"));
}

TEST_F(KeyFilterTest, FilterOffForwardsEverything) {
  run("filter key add A1B2C3D4");
  run("filter off");
  EXPECT_TRUE(pass(advert(bad)));
  EXPECT_EQ("A1B2C3D4 block: 0", run("filter stats key"));
}

TEST_F(KeyFilterTest, RulesSurviveReloadAndReset) {
  run("filter key add A1B2C3D4 120");
  Filter reloaded{acl, clock};
  ASSERT_TRUE(reloaded.load(&fs));
  EXPECT_EQ("A1B2C3D4 120s", runOn(reloaded, "filter key list"));
  runOn(reloaded, "filter reset");
  EXPECT_EQ("None", runOn(reloaded, "filter key list"));
}

TEST_F(KeyFilterTest, OlderPrefsFileLoadsWithNoRules) {
  run("filter key add A1B2C3D4");
  // cut the file just before the key rules, as older firmware wrote it
  fs.raw(FILTER_PREFS_FILE).resize(offsetof(FilterPrefs, key_rules));
  Filter older{acl, clock};
  ASSERT_TRUE(older.load(&fs));
  EXPECT_EQ("None", runOn(older, "filter key list"));
}

TEST_F(KeyFilterTest, HelpNamesIt) {
  std::string route = run("filter help route");
  // on both lines, wherever later rules put it: |key| or |key]
  size_t settings = route.find("|key"), stats = route.rfind("|key");
  ASSERT_NE(std::string::npos, settings) << route;
  EXPECT_LT(settings, route.find("> filter stats [")) << route;
  EXPECT_GT(stats, route.find("> filter stats [")) << route;
  for (size_t at : { settings, stats }) EXPECT_TRUE(route[at + 4] == '|' || route[at + 4] == ']') << route;
}

TEST_F(KeyFilterTest, ResetStatsKeepsRules) {
  run("filter key add A1B2C3D4");
  EXPECT_FALSE(pass(advert(bad)));
  filter.resetStats();
  EXPECT_EQ("A1B2C3D4 block: 0", run("filter stats key"));
  EXPECT_FALSE(pass(advert(bad)));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
