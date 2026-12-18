#include <gtest/gtest.h>

#include <string>

// `filter whitelist limit` through the repeater Filter: an unlisted channel may
// still send its daily budget, counted per hash byte. The CLI, where it sits
// among the other checks, filter on/off, dry-run, saved airtime, stats, the
// daily check and what survives a reboot.
#include "../../examples/simple_repeater/Filter.h"

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

namespace {

// 11 Jan 2026 10:00 UTC: a set clock.
const uint32_t TEN_AM = 1767225600UL + 10UL * 86400UL + 10UL * 3600UL;
const uint32_t HOUR_MS = 3600UL * 1000UL;

class FixedClock : public mesh::RTCClock {
  uint32_t _now = TEN_AM;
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

mesh::Packet groupPacket(uint8_t type, uint8_t hash, const uint8_t* secret) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memset(p.payload, 0, sizeof(p.payload));
  uint8_t plain[16] = { 0x00, 0xF1, 0x53, 0x65, 0x00, 'a', ':', ' ', 'h', 'i' };
  p.payload[0] = hash;
  int len = mesh::Utils::encryptThenMAC(secret, &p.payload[PATH_HASH_SIZE], plain, sizeof(plain));
  p.payload_len = PATH_HASH_SIZE + len;
  return p;
}

struct LimitTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  TenMsRadio radio;
  Filter filter{acl, clock};
  mesh::GroupChannel listed;
  mesh::GroupChannel other;     // never listed
  mesh::GroupChannel third;     // never listed, a hash byte of its own
  uint8_t collide_secret[PUB_KEY_SIZE];   // unlisted, shares other's hash byte

  void SetUp() override {
    g_mock_millis = 1000;
    filter.setRadio(&radio);
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
    ASSERT_TRUE(Filter::getChannelHash("#listed", &listed));
    ASSERT_TRUE(Filter::getChannelHash("#other", &other));
    ASSERT_TRUE(Filter::getChannelHash("#third", &third));
    // The native SHA256 mock gives every #name the same first hash byte.
    other.hash[0] = (uint8_t)(listed.hash[0] ^ 0x5A);
    third.hash[0] = (uint8_t)(listed.hash[0] ^ 0x33);
    memset(collide_secret, 0, sizeof(collide_secret));
    for (int i = 0; i < 16; i++) collide_secret[i] = (uint8_t)(0x40 + i);
    run("filter whitelist add #listed");
    run("filter whitelist on");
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

  bool forwards(const mesh::GroupChannel& ch, uint8_t type = PAYLOAD_TYPE_GRP_TXT) {
    mesh::Packet p = groupPacket(type, ch.hash[0], ch.secret);
    return filter.allowPacketForward(&p);
  }

  int forwardedOf(const mesh::GroupChannel& ch, int n) {
    int ok = 0;
    for (int i = 0; i < n; i++) ok += forwards(ch) ? 1 : 0;
    return ok;
  }

  // Moves uptime and the clock on together, an hour at a time.
  void advanceHours(int hours) {
    for (int i = 0; i < hours; i++) {
      g_mock_millis += HOUR_MS;
      clock.setCurrentTime(clock.getCurrentTime() + 3600);
      mesh::Packet p = groupPacket(PAYLOAD_TYPE_GRP_TXT, listed.hash[0], listed.secret);
      filter.allowPacketForward(&p);   // any packet runs the check
    }
  }
};

}  // namespace

// ---- off: exactly as before -------------------------------------------------

TEST_F(LimitTest, OffByDefaultDropsEveryUnlistedPacket) {
  EXPECT_EQ("> Filter: whitelist limit off", run("filter whitelist limit"));
  EXPECT_FALSE(forwards(other));
  EXPECT_TRUE(forwards(listed));
}

// ---- the budget -------------------------------------------------------------

TEST_F(LimitTest, UnlistedChannelGetsItsDailyBudget) {
  EXPECT_EQ(0u, run("filter whitelist limit 3").find("> Filter: whitelist limit 3/day, check 00 UTC in 14h00m, blocked 0"));
  EXPECT_EQ(3, forwardedOf(other, 5));
  EXPECT_TRUE(forwards(listed)) << "listed channels are never counted";
  EXPECT_EQ(2, forwardedOf(third, 2)) << "another hash byte has its own budget";
  std::string list = run("filter whitelist limit list");
  char want[40];
  snprintf(want, sizeof(want), "%02X:5 over", (unsigned)other.hash[0]);
  EXPECT_EQ(0u, list.find(want)) << list;
}

TEST_F(LimitTest, ChannelsSharingAHashByteShareABudget) {
  run("filter whitelist limit 2");
  EXPECT_TRUE(forwards(other));
  mesh::Packet collide = groupPacket(PAYLOAD_TYPE_GRP_TXT, other.hash[0], collide_secret);
  EXPECT_TRUE(filter.allowPacketForward(&collide));
  EXPECT_FALSE(forwards(other)) << "the byte's budget is used up by both channels";
}

TEST_F(LimitTest, GroupDataIsCountedToo) {
  run("filter whitelist limit 1");
  EXPECT_TRUE(forwards(other, PAYLOAD_TYPE_GRP_DATA));
  EXPECT_FALSE(forwards(other, PAYLOAD_TYPE_GRP_TXT));
}

TEST_F(LimitTest, BlockListStillWins) {
  run("filter whitelist limit 5");
  run("filter channel add #third");
  // #third shares the mocked hash byte of every #name; give it its own key back
  mesh::GroupChannel blocked;
  ASSERT_TRUE(Filter::getChannelHash("#third", &blocked));
  mesh::Packet p = groupPacket(PAYLOAD_TYPE_GRP_TXT, blocked.hash[0], blocked.secret);
  EXPECT_FALSE(filter.allowPacketForward(&p));
  EXPECT_NE(std::string::npos, run("filter stats channel").find("#third")) << "counted as a block-list drop";
}

TEST_F(LimitTest, NothingHappensWhileTheWhitelistIsOff) {
  run("filter whitelist limit 1");
  run("filter whitelist off");
  EXPECT_EQ(5, forwardedOf(other, 5));
  EXPECT_NE(std::string::npos, run("filter whitelist limit").find("(whitelist inactive)"));
  EXPECT_EQ("None", run("filter whitelist limit list")) << "nothing was counted";
}

TEST_F(LimitTest, FilterOffCountsNothing) {
  run("filter whitelist limit 1");
  run("filter off");
  EXPECT_EQ(5, forwardedOf(other, 5));
  run("filter on");
  EXPECT_TRUE(forwards(other)) << "the budget is still whole";
}

TEST_F(LimitTest, DryRunCountsButRelays) {
  run("filter whitelist limit 1");
  run("filter dryrun on");
  EXPECT_EQ(4, forwardedOf(other, 4));
  EXPECT_NE(std::string::npos, run("filter stats whitelist").find("dropped 3"));
  run("filter dryrun off");
  EXPECT_FALSE(forwards(other)) << "the byte went over in dry-run too";
}

TEST_F(LimitTest, OverBudgetDropsSaveAirtime) {
  run("filter whitelist limit 1");
  forwardedOf(other, 3);
  EXPECT_EQ("> Filter: saved airtime 20 ms (0s)", run("filter stats air"));
}

TEST_F(LimitTest, StatsGainASecondLine) {
  EXPECT_EQ("> Whitelist: on, 1 channel, dropped 0", run("filter stats whitelist")) << "unchanged with the limit off";
  run("filter whitelist limit 2");
  forwardedOf(other, 4);
  EXPECT_EQ("> Whitelist: on, 1 channel, dropped 2\n  Limit 2/day: passed 2, over 2, blocked 1",
            run("filter stats whitelist"));
  filter.resetStats();
  EXPECT_EQ("> Whitelist: on, 1 channel, dropped 0\n  Limit 2/day: passed 0, over 0, blocked 1",
            run("filter stats whitelist")) << "a stats reset keeps the blocks";
}

// ---- the daily check --------------------------------------------------------

TEST_F(LimitTest, OverStaysBlockedTheNextDayThenIsReleased) {
  run("filter whitelist limit 2");
  forwardedOf(other, 3);
  advanceHours(14);   // 00 UTC
  EXPECT_FALSE(forwards(other)) << "held for the whole next day";
  EXPECT_EQ(2, forwardedOf(third, 2));
  advanceHours(24);
  EXPECT_TRUE(forwards(other));
}

TEST_F(LimitTest, CheckHourIsSettable) {
  EXPECT_EQ("> Filter: whitelist limit check 04 UTC", run("filter whitelist limit hour 4"));
  run("filter whitelist limit 1");
  forwardedOf(other, 2);
  advanceHours(14);   // 00 UTC: not the check hour any more
  EXPECT_FALSE(forwards(other));
  advanceHours(4);    // 04 UTC: went over -> held
  EXPECT_FALSE(forwards(other));
  advanceHours(24);
  EXPECT_TRUE(forwards(other));
}

TEST_F(LimitTest, ClockJumpDoesNotReleaseEarly) {
  run("filter whitelist limit 1");
  forwardedOf(other, 2);
  advanceHours(14);   // 00 UTC: held
  clock.setCurrentTime(clock.getCurrentTime() + 2 * 86400);
  advanceHours(5);
  EXPECT_FALSE(forwards(other)) << "5 h after the check, whatever the clock says";
}

TEST_F(LimitTest, ShowWithoutAClock) {
  clock.setCurrentTime(1715770000);   // unset: 15 May 2024
  EXPECT_EQ(0u, run("filter whitelist limit 3").find("> Filter: whitelist limit 3/day, check by uptime in 24h00m"));
}

// ---- CLI --------------------------------------------------------------------

TEST_F(LimitTest, BadArgumentsShowTheHelp) {
  const char* help = "> filter whitelist limit [ <1-9999> | off | hour <0-23> | list | reset ]";
  EXPECT_EQ(help, run("filter whitelist limit 0"));
  EXPECT_EQ(help, run("filter whitelist limit 10000"));
  EXPECT_EQ(help, run("filter whitelist limit many"));
  EXPECT_EQ("> Filter: error <hour> range is 0-23 (UTC)", run("filter whitelist limit hour 24"));
  EXPECT_EQ("> Filter: error <hour> range is 0-23 (UTC)", run("filter whitelist limit hour"));
  EXPECT_EQ("> Filter: whitelist limit off", run("filter whitelist limit list"));
}

TEST_F(LimitTest, ResetReleasesEveryByte) {
  run("filter whitelist limit 1");
  forwardedOf(other, 3);
  EXPECT_EQ("> Filter: whitelist limit counts reset", run("filter whitelist limit reset"));
  EXPECT_TRUE(forwards(other));
  EXPECT_FALSE(forwards(other));
}

TEST_F(LimitTest, OffForgetsTheCounts) {
  run("filter whitelist limit 1");
  forwardedOf(other, 3);
  EXPECT_EQ("> Filter: whitelist limit off", run("filter whitelist limit off"));
  EXPECT_FALSE(forwards(other)) << "off: every unlisted packet is dropped again";
  run("filter whitelist limit 1");
  EXPECT_TRUE(forwards(other)) << "back on: a fresh budget";
}

TEST_F(LimitTest, SettingsPersistButBlocksDoNot) {
  run("filter whitelist limit 2");
  run("filter whitelist limit hour 5");
  forwardedOf(other, 4);
  Filter rebooted(acl, clock);
  ASSERT_TRUE(rebooted.load(&fs));
  EXPECT_EQ(0u, runOn(rebooted, "filter whitelist limit").find("> Filter: whitelist limit 2/day, check 05 UTC"));
  mesh::Packet p = groupPacket(PAYLOAD_TYPE_GRP_TXT, other.hash[0], other.secret);
  EXPECT_TRUE(rebooted.allowPacketForward(&p)) << "a boot starts every byte afresh";
}

TEST_F(LimitTest, OlderFileLoadsTheLimitOff) {
  run("filter whitelist limit 2");
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  raw.resize(offsetof(FilterPrefs, whitelist_limit));
  Filter older(acl, clock);
  ASSERT_TRUE(older.load(&fs));
  EXPECT_EQ("> Filter: whitelist limit off", runOn(older, "filter whitelist limit"));
}

TEST_F(LimitTest, OutOfRangeStoredValuesAreRejectedOnLoad) {
  run("filter whitelist limit 2");
  FilterPrefs* stored = reinterpret_cast<FilterPrefs*>(fs.raw(FILTER_PREFS_FILE).data());
  stored->whitelist_limit = 60000;
  stored->whitelist_limit_hour = 99;
  Filter f(acl, clock);
  ASSERT_TRUE(f.load(&fs));
  EXPECT_EQ("> Filter: whitelist limit off", runOn(f, "filter whitelist limit"));
  runOn(f, "filter whitelist limit 1");
  EXPECT_NE(std::string::npos, runOn(f, "filter whitelist limit").find("check 00 UTC"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
