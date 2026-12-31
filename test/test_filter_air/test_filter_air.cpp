#include <gtest/gtest.h>

#include <string>
#include <vector>

// `filter air`: airtime per neighbour over the past hour, and the optional gate
// that stops relaying for a neighbour at the limit. Through the repeater Filter.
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
const Path BUSY = { 0xC3, 0x37, 0xA1, 0xB2 };    // heard from A1B2
const Path QUIET = { 0xC3, 0x37, 0xD4, 0xE5 };   // heard from D4E5
const uint32_t MIN = 60000;

struct AirTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};
  float freq = 869.618f;

  void SetUp() override {
    g_mock_millis = 1000;
    ASSERT_TRUE(filter.load(&fs));
    filter.setFrequency(&freq);
    run("filter on");
    run("filter rate 4 1000 60");
    run("filter rate 5 1000 60");
    run("filter rate 6 1000 60");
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

  mesh::Packet packet(const Path& path, uint8_t type, uint8_t size, uint8_t route) {
    mesh::Packet p;
    p.header = route | (type << PH_TYPE_SHIFT);
    p.setPathHashSizeAndCount(size, path.size() / size);
    memset(p.path, 0, sizeof(p.path));
    memcpy(p.path, path.data(), path.size());
    memset(p.payload, 0x5A, sizeof(p.payload));
    p.payload_len = 40;
    return p;
  }
  void hear(const Path& path, uint32_t ms, uint8_t type = PAYLOAD_TYPE_GRP_TXT, uint8_t size = 2,
            uint8_t route = ROUTE_TYPE_FLOOD) {
    mesh::Packet p = packet(path, type, size, route);
    filter.recordHeard(&p, ms);
  }
  bool relays(const Path& path, uint8_t type = PAYLOAD_TYPE_GRP_TXT, uint8_t size = 2,
              uint8_t route = ROUTE_TYPE_FLOOD) {
    mesh::Packet p = packet(path, type, size, route);
    return filter.allowPacketForward(&p);
  }
};

}  // namespace

TEST_F(AirTest, OffByDefaultButMeters) {
  run("filter air limit 5");
  hear(BUSY, 300000);
  EXPECT_TRUE(relays(BUSY));
  EXPECT_EQ("> Filter: air gate off", run("filter air gate"));
  EXPECT_EQ("> Air: limit 5%, gate off\nA1B2 8.3% over", run("filter air"));
}

TEST_F(AirTest, DropsFromExactlyTheLimit) {
  EXPECT_EQ("> Filter: air gate on", run("filter air gate on"));
  hear(BUSY, 180000);
  g_mock_millis += 10 * MIN;
  hear(BUSY, 179995);
  EXPECT_TRUE(relays(BUSY));
  hear(BUSY, 5);
  EXPECT_FALSE(relays(BUSY));
  EXPECT_TRUE(relays(QUIET)) << "only the neighbour over the limit";
  EXPECT_EQ("> Air gate: on, limit 10%, dropped 1, over limit 1: A1B2", run("filter stats air gate"));
}

TEST_F(AirTest, OpensAgainWhenOldAirtimeLeavesTheHour) {
  run("filter air gate on");
  hear(BUSY, 200000);
  g_mock_millis += 30 * MIN;
  hear(BUSY, 200000);
  EXPECT_FALSE(relays(BUSY));
  g_mock_millis += 24 * MIN;
  EXPECT_FALSE(relays(BUSY));
  g_mock_millis += 6 * MIN;
  EXPECT_TRUE(relays(BUSY));
  g_mock_millis += 61 * MIN;
  EXPECT_EQ("> Air: limit 10%, gate on\nno neighbours heard", run("filter air"));
}

// Still sending while blocked keeps it blocked: what we drop is metered too.
TEST_F(AirTest, StaysBlockedWhileItKeepsSending) {
  run("filter air gate on");
  for (int i = 0; i < 30; i++) {
    hear(BUSY, 40000);
    if (i >= 10) EXPECT_FALSE(relays(BUSY)) << i;
    g_mock_millis += 5 * MIN;
  }
}

TEST_F(AirTest, HoldsAcrossTheMillisWrap) {
  g_mock_millis = 0xFFFFFFFFu - 10 * MIN;
  run("filter air clear");
  run("filter air gate on");
  hear(BUSY, 200000);
  g_mock_millis += 20 * MIN;
  hear(BUSY, 200000);
  EXPECT_FALSE(relays(BUSY));
  g_mock_millis += 45 * MIN;
  EXPECT_TRUE(relays(BUSY));
}

TEST_F(AirTest, ChannelTrafficAndAdvertsOnly) {
  run("filter air limit 5");
  run("filter air gate on");
  hear(BUSY, 200000);
  for (uint8_t t : { PAYLOAD_TYPE_GRP_TXT, PAYLOAD_TYPE_GRP_DATA, PAYLOAD_TYPE_ADVERT }) {
    EXPECT_FALSE(relays(BUSY, t)) << (int)t;
  }
  for (uint8_t t : { PAYLOAD_TYPE_REQ, PAYLOAD_TYPE_RESPONSE, PAYLOAD_TYPE_TXT_MSG, PAYLOAD_TYPE_ACK,
                     PAYLOAD_TYPE_ANON_REQ, PAYLOAD_TYPE_PATH }) {
    EXPECT_TRUE(relays(BUSY, t)) << (int)t;
  }
  EXPECT_TRUE(relays(BUSY, PAYLOAD_TYPE_GRP_TXT, 2, ROUTE_TYPE_DIRECT));
}

// Every type counts toward the airtime, also those the gate lets through.
TEST_F(AirTest, MetersEveryFloodTypeButNoDirectPackets) {
  hear(BUSY, 36000, PAYLOAD_TYPE_TXT_MSG);
  hear(BUSY, 36000, PAYLOAD_TYPE_ADVERT);
  hear(BUSY, 36000, PAYLOAD_TYPE_GRP_TXT, 2, ROUTE_TYPE_DIRECT);
  EXPECT_EQ("> Air: limit 10%, gate off\nA1B2 2.0%", run("filter air"));
}

TEST_F(AirTest, TwoAndThreeByteHopsAreOneNeighbour) {
  run("filter air limit 5");
  run("filter air gate on");
  hear(BUSY, 100000);
  hear({ 0xA1, 0xB2, 0x99 }, 100000, PAYLOAD_TYPE_GRP_TXT, 3);
  EXPECT_FALSE(relays(BUSY));
  EXPECT_FALSE(relays({ 0xA1, 0xB2, 0x99 }, PAYLOAD_TYPE_GRP_TXT, 3));
}

TEST_F(AirTest, OneByteHopsAndZeroHopFloodsAreLeftAlone) {
  run("filter air gate on");
  run("filter air limit 1");
  hear({ 0xA1 }, 200000, PAYLOAD_TYPE_GRP_TXT, 1);
  hear({}, 200000);
  EXPECT_EQ("> Air: limit 1%, gate on\nno neighbours heard", run("filter air"));
  hear(BUSY, 200000);
  EXPECT_TRUE(relays({ 0xA1 }, PAYLOAD_TYPE_GRP_TXT, 1));
  EXPECT_TRUE(relays({}));
}

// The known spam generator, heard at first hand: its last hop is a real
// repeater that sent nothing.
TEST_F(AirTest, MadeUpHopsAreNotCredited) {
  run("filter forged add 011e,01c8,0490");
  const Path made_up = { 0x01, 0x1E, 0x01, 0xC8, 0x04, 0x90 };
  hear(made_up, 100000);
  EXPECT_NE(std::string::npos, run("filter air").find("no neighbours heard"));
  hear({ 0x04, 0x90 }, 36000);
  EXPECT_NE(std::string::npos, run("filter air").find("0490 1.0%")) << "too short to be made up";
  Path relayed = made_up;
  relayed.push_back(0xA1);
  relayed.push_back(0xB2);
  hear(relayed, 72000);
  EXPECT_NE(std::string::npos, run("filter air").find("A1B2 2.0%")) << "the repeater that relayed it did send";
}

// The same for its direct messages, once the made-up hops rule covers those.
TEST_F(AirTest, MadeUpHopsOfDirectMessagesFollowForgedDm) {
  run("filter forged add 011e,01c8,0490");
  const Path made_up = { 0x01, 0x1E, 0x01, 0xC8, 0x04, 0x90 };
  hear(made_up, 36000, PAYLOAD_TYPE_TXT_MSG);
  EXPECT_NE(std::string::npos, run("filter air").find("0490 1.0%")) << "dm is off";
  run("filter air clear");
  run("filter forged dm on");
  hear(made_up, 36000, PAYLOAD_TYPE_TXT_MSG);
  EXPECT_NE(std::string::npos, run("filter air").find("no neighbours heard"));
  hear(made_up, 36000, PAYLOAD_TYPE_REQ);
  EXPECT_NE(std::string::npos, run("filter air").find("0490 1.0%")) << "requests still count";
}

TEST_F(AirTest, WhitelistedChannelsPass) {
  run("filter air limit 5");
  run("filter air gate on");
  hear(BUSY, 200000);
  run("filter whitelist add hash 5A");
  EXPECT_FALSE(relays(BUSY)) << "the whitelist is off";
  run("filter whitelist on");
  EXPECT_TRUE(relays(BUSY));
  EXPECT_FALSE(relays(BUSY, PAYLOAD_TYPE_ADVERT));
}

TEST_F(AirTest, FilterOffAndDryRun) {
  run("filter air limit 5");
  run("filter air gate on");
  run("filter off");
  hear(BUSY, 200000);
  EXPECT_TRUE(relays(BUSY));
  run("filter on");
  EXPECT_FALSE(relays(BUSY)) << "metered while the filter was off";
  run("filter dryrun on");
  EXPECT_TRUE(relays(BUSY));
  EXPECT_NE(std::string::npos, run("filter stats air gate").find("dropped 2,"));
}

TEST_F(AirTest, LimitFollowsTheFrequency) {
  EXPECT_EQ("> Filter: air limit auto (10%)", run("filter air limit"));
  freq = 868.3f;
  EXPECT_EQ("> Filter: air limit auto (1%)", run("filter air limit"));
  freq = 864.0f;
  EXPECT_EQ("> Filter: air limit auto (0.1%)", run("filter air limit"));
  run("filter air gate on");
  hear(BUSY, 3600);
  EXPECT_FALSE(relays(BUSY));
}

TEST_F(AirTest, NoLegalLimitMeansNoGateUntilOneIsSet) {
  freq = 915.0f;
  EXPECT_EQ("> Filter: air gate on, but this frequency has no limit: set 'filter air limit <1-100>'",
            run("filter air gate on"));
  for (int i = 0; i < 12; i++) {
    hear(BUSY, 300000);
    g_mock_millis += 5 * MIN;
  }
  EXPECT_TRUE(relays(BUSY));
  EXPECT_EQ("> Filter: air limit auto (none)", run("filter air limit"));
  EXPECT_EQ("> Filter: air limit 20%", run("filter air limit 20"));
  EXPECT_FALSE(relays(BUSY));
}

TEST_F(AirTest, BadArguments) {
  for (const char* bad : { "0", "101", "-1", "x" }) {
    EXPECT_EQ("> Filter: error air limit is auto or 1-100", run(std::string("filter air limit ") + bad)) << bad;
  }
  EXPECT_EQ(run("filter air help"), run("filter air gate maybe"));
  EXPECT_EQ("> Filter: air limit auto (10%)", run("filter air limit"));
  EXPECT_EQ("> Filter: air gate off", run("filter air gate"));
}

TEST_F(AirTest, ListIsBusiestFirstAndMarksWhoIsOver) {
  run("filter air limit 5");
  hear(QUIET, 36000);
  hear(BUSY, 180000);
  EXPECT_EQ("> Air: limit 5%, gate off\nA1B2 5.0% over, D4E5 1.0%", run("filter air"));
  EXPECT_EQ("> Air gate: off, limit 5%, dropped 0, over limit 1: A1B2", run("filter stats air gate"));
}

TEST_F(AirTest, AFullTableKeepsTheBusyOnesAndTheReplyFits) {
  run("filter air limit 1");
  for (int i = 0; i < 20; i++) hear({ 0x10, (uint8_t)i }, 200000);
  for (int i = 0; i < 200; i++) hear({ 0x20, (uint8_t)i }, 500);
  EXPECT_LT(run("filter air").size(), (size_t)FILTER_REPLY_SIZE);
  std::string stats = run("filter stats air gate");
  EXPECT_LT(stats.size(), (size_t)FILTER_REPLY_SIZE);
  EXPECT_NE(std::string::npos, stats.find("over limit 20: ")) << stats;
}

TEST_F(AirTest, ClearForgetsEveryNeighbour) {
  run("filter air limit 5");
  run("filter air gate on");
  hear(BUSY, 200000);
  EXPECT_FALSE(relays(BUSY));
  EXPECT_EQ("> Filter: air meter cleared", run("filter air clear"));
  EXPECT_TRUE(relays(BUSY));
  EXPECT_EQ("> Filter: air gate on", run("filter air gate")) << "settings stay";
}

TEST_F(AirTest, SavedAirtimeTopicIsUnchanged) {
  EXPECT_EQ("> Filter: no airtime saved yet", run("filter stats air"));
}

TEST_F(AirTest, SettingsSurviveARebootAndReset) {
  run("filter air gate on");
  run("filter air limit 7");
  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ("> Filter: air gate on", runOn(after, "filter air gate"));
  EXPECT_EQ("> Filter: air limit 7%", runOn(after, "filter air limit"));
  run("filter reset");
  EXPECT_EQ("> Filter: air gate off", run("filter air gate"));
  EXPECT_EQ("> Filter: air limit auto (10%)", run("filter air limit"));
}

// Files of the version before this one, tail padding of the old struct
// included, and a damaged one, load as off and auto.
TEST_F(AirTest, OlderAndCorruptPrefsFiles) {
  run("filter hash 2");
  std::vector<uint8_t> whole = fs.raw(FILTER_PREFS_FILE);
  for (size_t extra : { 0, 1 }) {
    std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
    raw = whole;
    raw.resize(offsetof(FilterPrefs, air));
    raw.resize(raw.size() + extra, 0x01);
    Filter after(acl, clock);
    ASSERT_TRUE(after.load(&fs));
    EXPECT_EQ("> Filter: air gate off", runOn(after, "filter air gate"));
    EXPECT_EQ("> Filter: minimal 2 bytes path hash size", runOn(after, "filter hash"));
  }
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  raw = whole;
  memset(&raw[offsetof(FilterPrefs, air)], 0xAB, sizeof(AirPrefs));
  Filter after(acl, clock);
  after.setFrequency(&freq);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ("> Filter: air gate off", runOn(after, "filter air gate"));
  EXPECT_EQ("> Filter: air limit auto (10%)", runOn(after, "filter air limit"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
