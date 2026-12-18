#include <gtest/gtest.h>

#include <string>

// `filter path first <n>` and the 16-prefix path block list through the
// repeater Filter: the setting, filter on/off, dry-run, saved airtime, stats,
// and how both survive a reboot or an older /filter_prefs.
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

// Bills 10 ms of airtime for any packet.
class TenMsRadio : public mesh::Radio {
public:
  int recvRaw(uint8_t*, int) override { return 0; }
  uint32_t getEstAirtimeFor(int) override { return 10; }
  float packetScore(float, int) override { return 0; }
  bool startSendRaw(const uint8_t*, int) override { return true; }
  bool isSendComplete() override { return true; }
  void onSendFinished() override {}
  bool isInRecvMode() const override { return true; }
};

// A flood advert whose 1-byte path is `ids` (first entry = first relay).
mesh::Packet advert(const uint8_t* ids, uint8_t count) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, count);
  memset(p.path, 0, sizeof(p.path));
  memcpy(p.path, ids, count);
  memset(p.payload, 0, sizeof(p.payload));
  p.payload_len = 4;   // shorter than a key: the advert window leaves it alone
  return p;
}

const uint8_t ENTERED_AT_A1[] = { 0xA1, 0x20, 0x30 };
const uint8_t PASSED_A1[] = { 0x10, 0x20, 0xA1 };

struct PathFirstTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  TenMsRadio radio;
  Filter filter{acl, clock};

  void SetUp() override {
    filter.setRadio(&radio);
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
    run("filter path add A1");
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

  bool forwards(Filter& f, const uint8_t* ids, uint8_t count) {
    mesh::Packet p = advert(ids, count);
    return f.allowPacketForward(&p);
  }
  bool forwards(const uint8_t* ids, uint8_t count = 3) { return forwards(filter, ids, count); }
};

}  // namespace

TEST_F(PathFirstTest, AnyHopByDefault) {
  EXPECT_EQ("> Filter: path match any hop", run("filter path first"));
  EXPECT_FALSE(forwards(ENTERED_AT_A1));
  EXPECT_FALSE(forwards(PASSED_A1));
}

TEST_F(PathFirstTest, FirstHopsOnly) {
  EXPECT_EQ("> Filter: path match first 2 hops", run("filter path first 2"));
  EXPECT_FALSE(forwards(ENTERED_AT_A1)) << "entered the mesh through A1";
  EXPECT_TRUE(forwards(PASSED_A1)) << "A1 only passed it on, third hop";
  EXPECT_EQ("> Filter: path match first 1 hop", run("filter path first 1"));
  EXPECT_EQ("> Filter: path match first 3 hops", run("filter path first 3"));
  EXPECT_FALSE(forwards(PASSED_A1));
}

TEST_F(PathFirstTest, OffMatchesAnyHopAgain) {
  run("filter path first 1");
  EXPECT_EQ("> Filter: path match any hop", run("filter path first off"));
  EXPECT_FALSE(forwards(PASSED_A1));
  EXPECT_EQ("> Filter: path match any hop", run("filter path first 0"));
}

TEST_F(PathFirstTest, BadValues) {
  EXPECT_EQ("> Filter: error path first is 1-3 or off", run("filter path first 4"));
  EXPECT_EQ("> Filter: error path first is 1-3 or off", run("filter path first -1"));
  EXPECT_EQ("> Filter: error path first is 1-3 or off", run("filter path first two"));
  EXPECT_EQ("> Filter: path match any hop", run("filter path first"));
}

TEST_F(PathFirstTest, HelpMentionsFirst) {
  EXPECT_EQ("> filter path [ list | add | remove ] <hex prefix, 2-8 digits> | first [1-3 | off]", run("filter path"));
}

TEST_F(PathFirstTest, FilterOffRelaysEverything) {
  run("filter path first 1");
  run("filter off");
  EXPECT_TRUE(forwards(ENTERED_AT_A1));
}

TEST_F(PathFirstTest, DryRunCountsButRelays) {
  run("filter path first 1");
  run("filter dryrun on");
  EXPECT_TRUE(forwards(ENTERED_AT_A1));
  EXPECT_EQ(0u, run("filter stats path").find("A1: 1"));
}

TEST_F(PathFirstTest, DropsSaveAirtime) {
  run("filter path first 1");
  forwards(ENTERED_AT_A1);
  forwards(PASSED_A1);
  EXPECT_EQ("> Filter: saved airtime 10 ms (0s)", run("filter stats air")) << "only the entry-point drop";
}

TEST_F(PathFirstTest, StatsShowWhatTheModeLetThrough) {
  EXPECT_EQ("A1: 0", run("filter stats path")) << "unchanged with the mode off";
  run("filter path first 2");
  forwards(ENTERED_AT_A1);
  forwards(PASSED_A1);
  forwards(PASSED_A1);
  const uint8_t clean[] = { 0x10, 0x20, 0x30 };
  forwards(clean);
  EXPECT_EQ("A1: 1\n  First 2 hops: relayed 2 with a match further on", run("filter stats path"));
  filter.resetStats();
  EXPECT_EQ("A1: 0\n  First 2 hops: relayed 0 with a match further on", run("filter stats path"));
}

TEST_F(PathFirstTest, ShortPathIsCheckedWhole) {
  run("filter path first 3");
  const uint8_t one[] = { 0xA1 };
  EXPECT_FALSE(forwards(one, 1));
  EXPECT_TRUE(forwards(one, 0)) << "no path at all: nothing to match";
}

// ---- 16 prefixes --------------------------------------------------------------

TEST_F(PathFirstTest, ListHoldsSixteenPrefixes) {
  char cmd[32];
  for (int i = 1; i < 16; i++) {
    snprintf(cmd, sizeof(cmd), "filter path add %02X", 0xB0 + i);
    EXPECT_NE(std::string::npos, run(cmd).find("added")) << cmd;
  }
  EXPECT_EQ("Failed", run("filter path add CC")) << "17th";
  const uint8_t last[] = { 0xBF };
  EXPECT_FALSE(forwards(last, 1)) << "the 16th prefix blocks too";
  std::string list = run("filter path list");
  EXPECT_EQ(0u, list.find("A1,B1,B2,")) << list;
  EXPECT_NE(std::string::npos, list.find(",BF")) << list;
  std::string stats = run("filter stats path");
  EXPECT_NE(std::string::npos, stats.find("BF: 1")) << stats;
}

TEST_F(PathFirstTest, RemovingAnUpperSlotClearsItsCount) {
  char cmd[32];
  for (int i = 1; i < 12; i++) {
    snprintf(cmd, sizeof(cmd), "filter path add %02X", 0xB0 + i);
    run(cmd);
  }
  const uint8_t hit[] = { 0xBB };   // slot 11
  forwards(hit, 1);
  EXPECT_EQ("> Filter: path BB removed", run("filter path remove BB"));
  run("filter path add CC");        // takes slot 11
  std::string stats = run("filter stats path");
  EXPECT_NE(std::string::npos, stats.find("CC: 0")) << stats;
}

// ---- persistence --------------------------------------------------------------

TEST_F(PathFirstTest, SettingsSurviveAReboot) {
  run("filter path first 2");
  char cmd[32];
  for (int i = 1; i < 16; i++) {
    snprintf(cmd, sizeof(cmd), "filter path add %02X", 0xB0 + i);
    run(cmd);
  }
  Filter rebooted(acl, clock);
  ASSERT_TRUE(rebooted.load(&fs));
  EXPECT_EQ("> Filter: path match first 2 hops", runOn(rebooted, "filter path first"));
  EXPECT_EQ(run("filter path list"), runOn(rebooted, "filter path list"));
  const uint8_t last[] = { 0xBF };
  EXPECT_FALSE(forwards(rebooted, last, 1));
}

TEST_F(PathFirstTest, OlderFileKeepsItsEightPrefixes) {
  run("filter path first 2");
  char cmd[32];
  for (int i = 1; i < 10; i++) {
    snprintf(cmd, sizeof(cmd), "filter path add %02X", 0xB0 + i);
    run(cmd);
  }
  fs.raw(FILTER_PREFS_FILE).resize(offsetof(FilterPrefs, path_more));
  Filter older(acl, clock);
  ASSERT_TRUE(older.load(&fs));
  EXPECT_EQ("A1,B1,B2,B3,B4,B5,B6,B7", runOn(older, "filter path list"));
  EXPECT_EQ("> Filter: path match any hop", runOn(older, "filter path first"));
}

TEST_F(PathFirstTest, ResetClearsTheWholeList) {
  run("filter path first 2");
  char cmd[32];
  for (int i = 1; i < 12; i++) {
    snprintf(cmd, sizeof(cmd), "filter path add %02X", 0xB0 + i);
    run(cmd);
  }
  run("filter reset");
  EXPECT_EQ("None", run("filter path list"));
  EXPECT_EQ("> Filter: path match any hop", run("filter path first"));
}

TEST_F(PathFirstTest, BadStoredValuesAreRejectedOnLoad) {
  FilterPrefs* stored = reinterpret_cast<FilterPrefs*>(fs.raw(FILTER_PREFS_FILE).data());
  stored->path_first = 9;
  stored->path_more[2].len = 7;
  Filter f(acl, clock);
  ASSERT_TRUE(f.load(&fs));
  EXPECT_EQ("> Filter: path match any hop", runOn(f, "filter path first"));
  EXPECT_EQ("A1", runOn(f, "filter path list"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
