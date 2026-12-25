#include <gtest/gtest.h>

#include <string>
#include <vector>

// `filter forged`: drop channel floods whose first hops are all on a list of
// made-up hops. Through the repeater Filter: matching, the CLI, stats, and how
// the list survives a reboot or an older /filter_prefs.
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

typedef std::vector<uint8_t> Path;

// A packet with `path` as its recorded hops of `size` bytes. The payload is on
// a channel this repeater has no key for.
mesh::Packet packet(uint8_t size, const Path& path, uint8_t type = PAYLOAD_TYPE_GRP_TXT,
                    uint8_t route = ROUTE_TYPE_FLOOD) {
  mesh::Packet p;
  p.header = route | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(size, path.size() / size);
  memset(p.path, 0, sizeof(p.path));
  memcpy(p.path, path.data(), path.size());
  memset(p.payload, 0x5A, sizeof(p.payload));
  p.payload_len = 20;
  return p;
}

const Path LISTED3 = { 0xFB, 0x74, 0x01, 0x1E, 0x04, 0x90 };

struct ForgedTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override {
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
  }

  std::string runOn(Filter& f, const std::string& cmd) {
    char buf[160];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd.c_str(), sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    f.handleCommand(&fs, buf, reply);
    return reply;
  }
  std::string run(const std::string& cmd) { return runOn(filter, cmd); }

  void addFour() { run("filter forged add 011e,01c8,0490,fb74"); }

  bool relays(uint8_t size, const Path& path, uint8_t type = PAYLOAD_TYPE_GRP_TXT, uint8_t route = ROUTE_TYPE_FLOOD) {
    mesh::Packet p = packet(size, path, type, route);
    return filter.allowPacketForward(&p);
  }

  // `count` different 2-byte hashes from `from` on, as a list argument.
  static std::string hashes(int from, int count) {
    std::string s;
    char h[8];
    for (int i = 0; i < count; i++) {
      snprintf(h, sizeof(h), "%s%04X", i ? "," : "", 0x1000 + from + i);
      s += h;
    }
    return s;
  }
};

}  // namespace

TEST_F(ForgedTest, InactiveByDefault) {
  EXPECT_TRUE(relays(2, LISTED3));
  EXPECT_EQ("None", run("filter forged list"));
}

TEST_F(ForgedTest, DropsWhenTheFirstThreeHopsAreListedInAnyOrder) {
  addFour();
  EXPECT_FALSE(relays(2, LISTED3));
  EXPECT_FALSE(relays(2, { 0x04, 0x90, 0xFB, 0x74, 0x01, 0xC8, 0xC3, 0x37 })) << "honest hops after the run";
}

TEST_F(ForgedTest, RelaysWhenOneOfTheFirstHopsIsNotListed) {
  addFour();
  EXPECT_TRUE(relays(2, { 0xC3, 0x37, 0xFB, 0x74, 0x01, 0x1E, 0x04, 0x90 }));
  EXPECT_TRUE(relays(2, { 0xFB, 0x74, 0xC3, 0x37, 0x01, 0x1E, 0x04, 0x90 }));
  EXPECT_TRUE(relays(2, { 0xFB, 0x74, 0x01, 0x1E, 0xC3, 0x37, 0x04, 0x90 }));
}

TEST_F(ForgedTest, RelaysAPathShorterThanTheRun) {
  addFour();
  EXPECT_TRUE(relays(2, {}));
  EXPECT_TRUE(relays(2, { 0xFB, 0x74, 0x01, 0x1E }));
}

// The news bot: 3-byte hops that start with listed 2-byte hashes.
TEST_F(ForgedTest, ComparesHopsOfEqualWidthOnly) {
  addFour();
  const Path wide = { 0x01, 0x1E, 0x8D, 0x01, 0xC8, 0x5B, 0x04, 0x90, 0xE2 };
  EXPECT_TRUE(relays(3, wide));
  run("filter forged add 011e8d,01c85b,0490e2");
  EXPECT_FALSE(relays(3, wide));
  EXPECT_FALSE(relays(2, LISTED3)) << "2-byte entries still work beside them";
  EXPECT_TRUE(relays(1, { 0x01, 0x1E, 0x04, 0x90, 0xFB, 0x74 })) << "1-byte hops never match";
}

TEST_F(ForgedTest, ChannelFloodsOnly) {
  addFour();
  EXPECT_FALSE(relays(2, LISTED3, PAYLOAD_TYPE_GRP_DATA));
  for (uint8_t t : { PAYLOAD_TYPE_REQ, PAYLOAD_TYPE_RESPONSE, PAYLOAD_TYPE_TXT_MSG, PAYLOAD_TYPE_ACK,
                     PAYLOAD_TYPE_ADVERT, PAYLOAD_TYPE_ANON_REQ, PAYLOAD_TYPE_PATH, PAYLOAD_TYPE_TRACE }) {
    EXPECT_TRUE(relays(2, LISTED3, t)) << (int)t;
  }
  EXPECT_TRUE(relays(2, LISTED3, PAYLOAD_TYPE_GRP_TXT, ROUTE_TYPE_DIRECT));
}

TEST_F(ForgedTest, RunSetsHowManyHopsMustMatch) {
  addFour();
  EXPECT_EQ("> Filter: forged run 3", run("filter forged run"));
  EXPECT_EQ("> Filter: forged run 4", run("filter forged run 4"));
  EXPECT_TRUE(relays(2, LISTED3));
  EXPECT_FALSE(relays(2, { 0xFB, 0x74, 0x01, 0x1E, 0x04, 0x90, 0x01, 0xC8 }));
  for (const char* bad : { "1", "9", "0", "-1", "x" }) {
    EXPECT_EQ("> Filter: error forged run is 2-8", run(std::string("filter forged run ") + bad)) << bad;
  }
  EXPECT_EQ("> Filter: forged run 4", run("filter forged run"));
}

TEST_F(ForgedTest, FilterOffAndDryRun) {
  addFour();
  run("filter off");
  EXPECT_TRUE(relays(2, LISTED3));
  EXPECT_EQ("> Forged: 4 hashes, run 3, dropped 0", run("filter stats forged"));
  run("filter on");
  run("filter dryrun on");
  EXPECT_TRUE(relays(2, LISTED3));
  EXPECT_EQ("> Forged: 4 hashes, run 3, dropped 1", run("filter stats forged")) << "counted, not dropped";
}

// A dropped flood uses none of the budget the other channels share.
TEST_F(ForgedTest, DropsDoNotUseTheRateLimit) {
  addFour();
  run("filter rate 5 1 60");
  for (int i = 0; i < 5; i++) EXPECT_FALSE(relays(2, LISTED3));
  EXPECT_TRUE(relays(2, { 0xC3, 0x37 }));
}

TEST_F(ForgedTest, AddReportsNewKnownAndTotal) {
  EXPECT_EQ("> Filter: forged added 2, already listed 0, total 2/128", run("filter forged add 011e,FB74"));
  EXPECT_EQ("> Filter: forged added 1, already listed 2, total 3/128", run("filter forged add fb74,0490,0490"));
  EXPECT_EQ("011E,FB74,0490", run("filter forged list"));
}

TEST_F(ForgedTest, RemoveAndClear) {
  run("filter forged add 011e,01c8,0490,fb74,aabbcc,ddeeff");
  EXPECT_EQ("> Filter: forged removed 2, not listed 1, total 4/128", run("filter forged remove 01c8,aabbcc,9999"));
  EXPECT_EQ("011E,0490,FB74,DDEEFF", run("filter forged list"));
  EXPECT_EQ("> Filter: forged list cleared", run("filter forged clear"));
  EXPECT_EQ("None", run("filter forged list"));
  EXPECT_TRUE(relays(2, LISTED3));
}

// 2- and 3-byte entries share one table: neither may overwrite the other.
TEST_F(ForgedTest, MixedWidthsKeepEveryEntry) {
  run("filter forged add aabbcc,011e,ddeeff,01c8,112233");
  EXPECT_EQ("011E,01C8,AABBCC,DDEEFF,112233", run("filter forged list"));
}

TEST_F(ForgedTest, ABadHashChangesNothing) {
  addFour();
  const std::string before = run("filter forged list");
  for (const char* bad : { "0a0b,0c", "0a0b,0c0d0e0f", "0a0b,xyzw", "0a0b,", ",0a0b", "0a0b,,0c0d", "0a0" }) {
    EXPECT_EQ("> Filter: error forged hash is 4 or 6 hex digits, comma separated",
              run(std::string("filter forged add ") + bad)) << bad;
    EXPECT_EQ(before, run("filter forged list")) << bad;
  }
  EXPECT_EQ("> Filter: error forged hash is 4 or 6 hex digits, comma separated", run("filter forged remove 011e,zz"));
  EXPECT_EQ(before, run("filter forged list"));
}

// The CLI splits at spaces, so a spaced list would lose its tail unnoticed.
TEST_F(ForgedTest, ASpacedListIsRefused) {
  EXPECT_EQ(run("filter forged"), run("filter forged add 011e 01c8 0490"));
  EXPECT_EQ("None", run("filter forged list"));
}

TEST_F(ForgedTest, AFullListTakesNoPartOfAnAdd) {
  run("filter forged add aabbcc");
  for (int i = 0; i < 125; i += 25) run("filter forged add " + hashes(i, 25));
  EXPECT_EQ("> Forged: 126 hashes, run 3, dropped 0", run("filter stats forged"));
  EXPECT_EQ("> Filter: error forged list is full (126/128), nothing added", run("filter forged add 2001,2002,2003"));
  EXPECT_EQ("> Filter: forged added 0, already listed 1, total 126/128", run("filter forged add aabbcc"))
      << "the 3-byte entry survives the undone add";
  EXPECT_EQ("> Filter: forged added 2, already listed 0, total 128/128", run("filter forged add 2001,2002"));
}

TEST_F(ForgedTest, ALongListIsReadInPages) {
  for (int i = 0; i < 100; i += 25) run("filter forged add " + hashes(i, 25));
  std::string all;
  std::string from = "1";
  for (int page = 0; page < 10; page++) {
    std::string reply = run("filter forged list " + from);
    ASSERT_LT(reply.size(), (size_t)FILTER_REPLY_SIZE);
    size_t more = reply.find(",more: ");
    if (!all.empty()) all += ",";
    all += reply.substr(0, more);
    if (more == std::string::npos) break;
    from = reply.substr(more + 7);
  }
  EXPECT_EQ(hashes(0, 100), all);
}

TEST_F(ForgedTest, StatsWithAnEmptyList) {
  EXPECT_EQ("> Filter: forged list empty, inactive", run("filter stats forged"));
}

TEST_F(ForgedTest, SurvivesAReboot) {
  addFour();
  run("filter forged run 2");
  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ("011E,01C8,0490,FB74", runOn(after, "filter forged list"));
  EXPECT_EQ("> Filter: forged run 2", runOn(after, "filter forged run"));
}

TEST_F(ForgedTest, ResetEmptiesTheList) {
  addFour();
  run("filter forged run 5");
  run("filter reset");
  EXPECT_EQ("None", run("filter forged list"));
  EXPECT_EQ("> Filter: forged run 3", run("filter forged run"));
}

// A file from before this rule loads it empty, with the default run.
TEST_F(ForgedTest, OlderPrefsFile) {
  addFour();
  run("filter forged run 5");
  run("filter hash 2");
  fs.raw(FILTER_PREFS_FILE).resize(offsetof(FilterPrefs, forged));
  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ("None", runOn(after, "filter forged list"));
  EXPECT_EQ("> Filter: forged run 3", runOn(after, "filter forged run"));
  EXPECT_EQ("> Filter: minimal 2 bytes path hash size", runOn(after, "filter hash")) << "the rest is kept";
}

TEST_F(ForgedTest, CorruptPrefsLoadEmpty) {
  addFour();
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  memset(&raw[offsetof(FilterPrefs, forged)], 0xAB, sizeof(ForgedPrefs));
  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ("None", runOn(after, "filter forged list"));
  EXPECT_EQ("> Filter: forged run 3", runOn(after, "filter forged run"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
