#include <gtest/gtest.h>

#include <string>

// `filter loop` through the repeater Filter: the setting, where it sits among
// the other checks, dry-run, its stats and how it survives a reboot.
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

// A flood of `type` whose path holds `count` entries of `hash_size` bytes;
// entry i is filled with the byte ids[i].
mesh::Packet flood(uint8_t type, uint8_t hash_size, const uint8_t* ids, uint8_t count) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(hash_size, count);
  memset(p.path, 0, sizeof(p.path));
  for (uint8_t i = 0; i < count; i++) memset(p.path + i * hash_size, ids[i], hash_size);
  memset(p.payload, 0, sizeof(p.payload));
  p.payload_len = 4;
  return p;
}

const uint8_t LOOPED[] = { 0x10, 0x20, 0x10 };
const uint8_t CLEAN[] = { 0x10, 0x20, 0x30 };

struct LoopTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override {
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
  }

  std::string run(const char* cmd) { return runOn(filter, cmd); }

  std::string runOn(Filter& f, const char* cmd) {
    char buf[96];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    f.handleCommand(&fs, buf, reply);
    return reply;
  }
};

}  // namespace

TEST_F(LoopTest, OffByDefault) {
  EXPECT_EQ("> Filter: loop check off", run("filter loop"));
  mesh::Packet p = flood(PAYLOAD_TYPE_ADVERT, 2, LOOPED, 3);
  EXPECT_TRUE(filter.allowPacketForward(&p));
}

TEST_F(LoopTest, OnDropsALoopedFloodOnly) {
  EXPECT_EQ("> Filter: loop check on", run("filter loop on"));
  EXPECT_EQ("> Filter: loop check on", run("filter loop"));

  mesh::Packet looped = flood(PAYLOAD_TYPE_ADVERT, 2, LOOPED, 3);
  mesh::Packet clean = flood(PAYLOAD_TYPE_ADVERT, 2, CLEAN, 3);
  EXPECT_FALSE(filter.allowPacketForward(&looped));
  EXPECT_TRUE(filter.allowPacketForward(&clean));

  mesh::Packet three = flood(PAYLOAD_TYPE_TXT_MSG, 3, LOOPED, 3);
  EXPECT_FALSE(filter.allowPacketForward(&three));
}

TEST_F(LoopTest, OneByteHashesAndDirectPacketsAreNeverTouched) {
  run("filter loop on");
  mesh::Packet one = flood(PAYLOAD_TYPE_ADVERT, 1, LOOPED, 3);
  EXPECT_TRUE(filter.allowPacketForward(&one));

  mesh::Packet direct = flood(PAYLOAD_TYPE_TXT_MSG, 2, LOOPED, 3);
  direct.header = ROUTE_TYPE_DIRECT | (PAYLOAD_TYPE_TXT_MSG << PH_TYPE_SHIFT);
  EXPECT_TRUE(filter.allowPacketForward(&direct));
}

TEST_F(LoopTest, OffAgainLetsItThrough) {
  run("filter loop on");
  EXPECT_EQ("> Filter: loop check off", run("filter loop off"));
  mesh::Packet p = flood(PAYLOAD_TYPE_ADVERT, 2, LOOPED, 3);
  EXPECT_TRUE(filter.allowPacketForward(&p));
}

TEST_F(LoopTest, BadArgumentReplies) {
  EXPECT_EQ("> Filter: syntax error 'filter loop <on | off>'", run("filter loop maybe"));
}

// A looped packet is dropped before the rate limiters, so it never uses up the
// budget legitimate traffic of its type shares.
TEST_F(LoopTest, LoopedFloodDoesNotUseTheRateBudget) {
  ASSERT_EQ("> Filter: OK", run("filter rate 4 2 60"));   // ADVERT: 2 per 60 s
  run("filter loop on");

  mesh::Packet looped = flood(PAYLOAD_TYPE_ADVERT, 2, LOOPED, 3);
  for (int i = 0; i < 5; i++) EXPECT_FALSE(filter.allowPacketForward(&looped));

  mesh::Packet clean = flood(PAYLOAD_TYPE_ADVERT, 2, CLEAN, 3);
  EXPECT_TRUE(filter.allowPacketForward(&clean));
  EXPECT_TRUE(filter.allowPacketForward(&clean));
  EXPECT_FALSE(filter.allowPacketForward(&clean));   // the budget itself still applies
}

// `filter hash` runs first: a packet it already drops is counted there, not here.
TEST_F(LoopTest, HashCheckComesFirst) {
  run("filter hash 3");
  run("filter loop on");
  mesh::Packet p = flood(PAYLOAD_TYPE_ADVERT, 2, LOOPED, 3);
  EXPECT_FALSE(filter.allowPacketForward(&p));
  EXPECT_EQ("> Filter: loop check on, no loops dropped", run("filter stats loop"));
}

TEST_F(LoopTest, DryRunCountsButForwards) {
  run("filter loop on");
  run("filter dryrun on");
  mesh::Packet p = flood(PAYLOAD_TYPE_ADVERT, 2, LOOPED, 3);
  EXPECT_TRUE(filter.allowPacketForward(&p));
  EXPECT_EQ("> Loop check on: dropped 1\n  Types: 04:1", run("filter stats loop"));
}

TEST_F(LoopTest, StatsCountPerPayloadType) {
  run("filter loop on");
  mesh::Packet advert = flood(PAYLOAD_TYPE_ADVERT, 2, LOOPED, 3);
  mesh::Packet grp = flood(PAYLOAD_TYPE_GRP_TXT, 2, LOOPED, 3);
  mesh::Packet txt = flood(PAYLOAD_TYPE_TXT_MSG, 3, LOOPED, 3);
  filter.allowPacketForward(&grp);
  filter.allowPacketForward(&advert);
  filter.allowPacketForward(&grp);
  filter.allowPacketForward(&txt);

  EXPECT_EQ("> Loop check on: dropped 4\n  Types: 05:2, 02:1, 04:1", run("filter stats loop"));

  run("filter loop off");
  EXPECT_EQ("> Loop check off: dropped 4\n  Types: 05:2, 02:1, 04:1", run("filter stats loop"))
      << "counts from before it was turned off stay visible";
}

TEST_F(LoopTest, StatsWhenOffAndNothingDropped) {
  EXPECT_EQ("> Filter: loop check off", run("filter stats loop"));
}

TEST_F(LoopTest, SurvivesARebootAndResetTurnsItOff) {
  run("filter loop on");
  Filter rebooted{acl, clock};
  ASSERT_TRUE(rebooted.load(&fs));
  EXPECT_EQ("> Filter: loop check on", runOn(rebooted, "filter loop"));

  runOn(rebooted, "filter reset");
  EXPECT_EQ("> Filter: loop check off", runOn(rebooted, "filter loop"));
}

TEST_F(LoopTest, AFileFromBeforeTheSettingLoadsItAsOff) {
  run("filter loop on");
  // cut the file where the previous firmware's struct ended
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  raw.resize(offsetof(FilterPrefs, loop_check));

  Filter older{acl, clock};
  ASSERT_TRUE(older.load(&fs));
  EXPECT_EQ("> Filter: loop check off", runOn(older, "filter loop"));
}

TEST_F(LoopTest, HelpNamesIt) {
  std::string route = run("filter help route");
  EXPECT_NE(std::string::npos, route.find("> filter [path|loop")) << route;
  EXPECT_NE(std::string::npos, route.find("> filter stats [path|loop")) << route;
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
