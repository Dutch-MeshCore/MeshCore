#include <gtest/gtest.h>

#include <stddef.h>

// The channel whitelist of the repeater Filter (`filter whitelist`): when it is
// on and holds at least one entry, only group texts and group data on a listed
// channel are relayed. It matches like the block list (`filter channel`): a named entry
// needs the MAC to check out under the channel's key, a hash entry matches the
// channel hash byte alone. The block list is checked first, dry-run is
// honoured, and every other payload type is left alone. Group data gets the
// channel lists (block list too) but none of the group-text content checks.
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

// A flood GRP_TXT carrying `hash` as its channel byte, encrypted and MACed
// under `secret`. A secret other than the channel's stands for a different
// channel whose hash byte collides.
mesh::Packet groupText(uint8_t hash, const uint8_t* secret) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_GRP_TXT << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memset(p.payload, 0, sizeof(p.payload));
  uint8_t plain[16] = { 0x00, 0xF1, 0x53, 0x65, 0x00, 'a', ':', ' ', 'h', 'i' };
  p.payload[0] = hash;
  int len = mesh::Utils::encryptThenMAC(secret, &p.payload[PATH_HASH_SIZE], plain, sizeof(plain));
  p.payload_len = PATH_HASH_SIZE + len;
  return p;
}

// The same, as group data.
mesh::Packet groupData(uint8_t hash, const uint8_t* secret) {
  mesh::Packet p = groupText(hash, secret);
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_GRP_DATA << PH_TYPE_SHIFT);
  return p;
}

// A flood packet of another type, with a payload long enough for any check.
mesh::Packet flood(uint8_t type) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memset(p.payload, 0, sizeof(p.payload));
  for (int i = 0; i < 40; i++) p.payload[i] = (uint8_t)(0x30 + i);
  p.payload_len = 40;
  return p;
}

void command(Filter& filter, FILESYSTEM& fs, const char* cmd, char* reply) {
  char buf[80];
  strncpy(buf, cmd, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  reply[0] = '\0';
  filter.handleCommand(&fs, buf, reply);
}

struct WhitelistTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};
  char reply[FILTER_REPLY_SIZE];
  mesh::GroupChannel listed;     // #listed, put on the whitelist by the tests
  mesh::GroupChannel other;      // #other, never listed
  mesh::GroupChannel pub;
  uint8_t collide_secret[PUB_KEY_SIZE];

  void SetUp() override {
    ASSERT_TRUE(filter.load(&fs));
    command(filter, fs, "filter on", reply);
    ASSERT_TRUE(Filter::getChannelHash("#listed", &listed));
    ASSERT_TRUE(Filter::getChannelHash("#other", &other));
    ASSERT_TRUE(Filter::getChannelHash("Public", &pub));
    // The native SHA256 mock gives every #name the same first hash byte. #other
    // is never matched by name, so its packets get a byte of their own; the
    // collision case is covered by collide_secret instead.
    other.hash[0] = (uint8_t)(listed.hash[0] ^ 0x5A);
    memset(collide_secret, 0, sizeof(collide_secret));
    for (int i = 0; i < 16; i++) collide_secret[i] = (uint8_t)(0x40 + i);
  }

  bool forwards(const mesh::GroupChannel& ch) {
    mesh::Packet p = groupText(ch.hash[0], ch.secret);
    return filter.allowPacketForward(&p);
  }
};

}  // namespace

// ---- matching ---------------------------------------------------------------

TEST_F(WhitelistTest, OffByDefault) {
  command(filter, fs, "filter whitelist add #listed", reply);
  EXPECT_TRUE(forwards(other)) << "an added entry does nothing until the whitelist is on";
}

TEST_F(WhitelistTest, OnRelaysOnlyListedChannels) {
  command(filter, fs, "filter whitelist add #listed", reply);
  EXPECT_STREQ("> Filter: whitelist #listed added", reply);
  command(filter, fs, "filter whitelist on", reply);
  EXPECT_STREQ("> Filter: whitelist on", reply);
  EXPECT_TRUE(forwards(listed));
  EXPECT_FALSE(forwards(other));
}

TEST_F(WhitelistTest, EmptyListHasNoEffect) {
  command(filter, fs, "filter whitelist on", reply);
  EXPECT_NE(nullptr, strstr(reply, "empty")) << reply;
  EXPECT_TRUE(forwards(other));
  EXPECT_TRUE(forwards(pub));
}

TEST_F(WhitelistTest, OffAgainRelaysEverything) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  command(filter, fs, "filter whitelist off", reply);
  EXPECT_STREQ("> Filter: whitelist off", reply);
  EXPECT_TRUE(forwards(other));
}

TEST_F(WhitelistTest, NamedEntryNeedsTheKey) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  mesh::Packet collide = groupText(listed.hash[0], collide_secret);
  EXPECT_FALSE(filter.allowPacketForward(&collide)) << "a channel that only shares the hash byte is not listed";
}

TEST_F(WhitelistTest, HashEntryMatchesTheByteAlone) {
  command(filter, fs, "filter whitelist add hash #listed", reply);
  EXPECT_STREQ("> Filter: whitelist #listed added (hash only)", reply);
  command(filter, fs, "filter whitelist on", reply);
  mesh::Packet collide = groupText(listed.hash[0], collide_secret);
  EXPECT_TRUE(filter.allowPacketForward(&collide));
  EXPECT_TRUE(forwards(listed));
  EXPECT_FALSE(forwards(other));
}

// A private channel has no #name to derive its key from, so it is listed by
// its hash byte, which always matches on the byte alone.
TEST_F(WhitelistTest, RawHashByteEntry) {
  char cmd[40];
  snprintf(cmd, sizeof(cmd), "filter whitelist add %02x", (unsigned)other.hash[0]);
  command(filter, fs, cmd, reply);
  char want[64];
  snprintf(want, sizeof(want), "> Filter: whitelist %02X added (hash only)", (unsigned)other.hash[0]);
  EXPECT_STREQ(want, reply);
  command(filter, fs, "filter whitelist on", reply);
  EXPECT_TRUE(forwards(other));
  mesh::Packet collide = groupText(other.hash[0], collide_secret);
  EXPECT_TRUE(filter.allowPacketForward(&collide));
  EXPECT_FALSE(forwards(listed));
}

TEST_F(WhitelistTest, PublicIsOnlyRelayedWhenListed) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  EXPECT_FALSE(forwards(pub));
  command(filter, fs, "filter whitelist add Public", reply);
  EXPECT_TRUE(forwards(pub));
}

TEST_F(WhitelistTest, WatchedChannelIsOnlyRelayedWhenListed) {
  command(filter, fs, "filter watch add #other", reply);
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  EXPECT_FALSE(forwards(other)) << "watching a channel does not list it";
}

TEST_F(WhitelistTest, RefusesBadNames) {
  command(filter, fs, "filter whitelist add nohash", reply);
  EXPECT_STREQ("> Filter: error whitelist is #name, Public or a hash byte", reply);
  command(filter, fs, "filter whitelist add 5", reply);
  EXPECT_STREQ("> Filter: error whitelist is #name, Public or a hash byte", reply);
  command(filter, fs, "filter whitelist add hash", reply);
  EXPECT_STREQ("> Filter: error whitelist is #name, Public or a hash byte", reply);
  command(filter, fs, "filter whitelist list", reply);
  EXPECT_STREQ("None", reply);
}

TEST_F(WhitelistTest, FullListIsRefused) {
  char cmd[40];
  for (int i = 0; i < FILTER_WHITELIST_COUNT; i++) {
    snprintf(cmd, sizeof(cmd), "filter whitelist add #ch%d", i);
    command(filter, fs, cmd, reply);
    ASSERT_NE(nullptr, strstr(reply, "added")) << reply;
  }
  command(filter, fs, "filter whitelist add #onetoomany", reply);
  EXPECT_STREQ("Failed", reply);
}

TEST_F(WhitelistTest, AddingAgainSwitchesTheModeInPlace) {
  command(filter, fs, "filter whitelist add hash #listed", reply);
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist list", reply);
  EXPECT_EQ(nullptr, strstr(reply, "hash")) << reply;
  EXPECT_EQ(nullptr, strstr(reply, ",")) << "one entry, not two: " << reply;
}

TEST_F(WhitelistTest, ListAndRemove) {
  command(filter, fs, "filter whitelist add Public", reply);
  command(filter, fs, "filter whitelist add hash #listed", reply);
  command(filter, fs, "filter whitelist add 0x5a", reply);
  command(filter, fs, "filter whitelist list", reply);
  char want[96];
  snprintf(want, sizeof(want), "Public (%02X),#listed (%02X hash),5A (5A hash)", (unsigned)pub.hash[0],
           (unsigned)listed.hash[0]);
  EXPECT_STREQ(want, reply);

  command(filter, fs, "filter whitelist remove #listed", reply);
  EXPECT_STREQ("> Filter: whitelist #listed removed", reply);
  command(filter, fs, "filter whitelist remove 5A", reply);
  EXPECT_STREQ("> Filter: whitelist 5A removed", reply);
  command(filter, fs, "filter whitelist remove #nothere", reply);
  EXPECT_STREQ("Failed", reply);
  command(filter, fs, "filter whitelist list", reply);
  snprintf(want, sizeof(want), "Public (%02X)", (unsigned)pub.hash[0]);
  EXPECT_STREQ(want, reply);
}

TEST_F(WhitelistTest, RemovingTheLastEntryLiftsTheWhitelist) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  EXPECT_FALSE(forwards(other));
  command(filter, fs, "filter whitelist remove #listed", reply);
  EXPECT_TRUE(forwards(other)) << "an empty whitelist has no effect";
}

// ---- ordering ---------------------------------------------------------------

TEST_F(WhitelistTest, BlockListIsCheckedFirst) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  command(filter, fs, "filter channel add #listed", reply);
  EXPECT_FALSE(forwards(listed));
  command(filter, fs, "filter stats channel", reply);
  EXPECT_NE(nullptr, strstr(reply, "#listed")) << reply;
  EXPECT_NE(nullptr, strstr(reply, ": 1")) << "the block list counted the drop: " << reply;
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_NE(nullptr, strstr(reply, "dropped 0")) << "the whitelist did not: " << reply;
}

TEST_F(WhitelistTest, DryRunCountsButForwards) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  command(filter, fs, "filter dryrun on", reply);
  EXPECT_TRUE(forwards(other));
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_NE(nullptr, strstr(reply, "dropped 1")) << reply;
}

TEST_F(WhitelistTest, OtherPayloadTypesAreUntouched) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  const uint8_t types[] = { PAYLOAD_TYPE_REQ, PAYLOAD_TYPE_RESPONSE, PAYLOAD_TYPE_TXT_MSG, PAYLOAD_TYPE_ADVERT,
                            PAYLOAD_TYPE_ACK, PAYLOAD_TYPE_PATH, PAYLOAD_TYPE_ANON_REQ, PAYLOAD_TYPE_TRACE };
  for (uint8_t t : types) {
    mesh::Packet p = flood(t);
    EXPECT_TRUE(filter.allowPacketForward(&p)) << "payload type " << (int)t;
  }
}

// ---- group data -------------------------------------------------------------

TEST_F(WhitelistTest, GroupDataOnlyOnListedChannels) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  mesh::Packet ok = groupData(listed.hash[0], listed.secret);
  mesh::Packet no = groupData(other.hash[0], other.secret);
  mesh::Packet collide = groupData(listed.hash[0], collide_secret);
  EXPECT_TRUE(filter.allowPacketForward(&ok));
  EXPECT_FALSE(filter.allowPacketForward(&no));
  EXPECT_FALSE(filter.allowPacketForward(&collide)) << "named entry keeps its MAC check";
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_STREQ("> Whitelist: on, 1 channel, dropped 2", reply);
}

TEST_F(WhitelistTest, GroupDataHonoursTheBlockList) {
  command(filter, fs, "filter channel add #listed", reply);
  mesh::Packet gd = groupData(listed.hash[0], listed.secret);
  EXPECT_FALSE(filter.allowPacketForward(&gd));
  command(filter, fs, "filter stats channel", reply);
  EXPECT_NE(nullptr, strstr(reply, ": 1")) << reply;
}

TEST_F(WhitelistTest, GroupDataEmptyListAndDryRun) {
  command(filter, fs, "filter whitelist on", reply);
  mesh::Packet gd = groupData(other.hash[0], other.secret);
  EXPECT_TRUE(filter.allowPacketForward(&gd)) << "empty list: no effect";
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter dryrun on", reply);
  EXPECT_TRUE(filter.allowPacketForward(&gd));
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_NE(nullptr, strstr(reply, "dropped 1")) << reply;
}

// Too short to hold a hash and a MAC: not a group datagram the lists can
// judge, and unlike group text it is not counted as malformed either.
TEST_F(WhitelistTest, ShortGroupDataIsLeftAlone) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  mesh::Packet gd = flood(PAYLOAD_TYPE_GRP_DATA);
  gd.payload_len = PATH_HASH_SIZE + CIPHER_MAC_SIZE;
  EXPECT_TRUE(filter.allowPacketForward(&gd));
}

// Group data is not text: the sender/text rules never read it. (A watched
// channel, as the native SHA256 mock does not give Public its real 0x11 byte.)
TEST_F(WhitelistTest, GroupDataSkipsTheContentRules) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  command(filter, fs, "filter watch add #listed", reply);
  command(filter, fs, "filter text add hi", reply);
  mesh::Packet txt = groupText(listed.hash[0], listed.secret);
  mesh::Packet gd = groupData(listed.hash[0], listed.secret);
  EXPECT_FALSE(filter.allowPacketForward(&txt)) << "the text rule applies to group text";
  EXPECT_TRUE(filter.allowPacketForward(&gd));
}

// Issue 153: the group-data rate budget is shared by every channel, so data the
// channel lists drop must not use it up. Same order as group text.
TEST_F(WhitelistTest, UnlistedGroupDataDoesNotUseTheRateBudget) {
  command(filter, fs, "filter rate 6 2 60", reply);        // GRP_DATA: 2 per 60 s
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  mesh::Packet no = groupData(other.hash[0], other.secret);
  mesh::Packet ok = groupData(listed.hash[0], listed.secret);
  for (int i = 0; i < 5; i++) EXPECT_FALSE(filter.allowPacketForward(&no));
  EXPECT_TRUE(filter.allowPacketForward(&ok));
  EXPECT_TRUE(filter.allowPacketForward(&ok));
  EXPECT_FALSE(filter.allowPacketForward(&ok)) << "the budget itself still applies";
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_STREQ("> Whitelist: on, 1 channel, dropped 5", reply) << "counted as whitelist drops, not rate drops";
}

TEST_F(WhitelistTest, BlockedGroupDataDoesNotUseTheRateBudget) {
  command(filter, fs, "filter rate 6 2 60", reply);
  command(filter, fs, "filter channel add #listed", reply);
  mesh::Packet blocked = groupData(listed.hash[0], listed.secret);
  mesh::Packet ok = groupData(other.hash[0], other.secret);
  for (int i = 0; i < 5; i++) EXPECT_FALSE(filter.allowPacketForward(&blocked));
  EXPECT_TRUE(filter.allowPacketForward(&ok));
  EXPECT_TRUE(filter.allowPacketForward(&ok));
  EXPECT_FALSE(filter.allowPacketForward(&ok));
}

// Too short for the channel lists, but still limited.
TEST_F(WhitelistTest, ShortGroupDataIsStillRateLimited) {
  command(filter, fs, "filter rate 6 2 60", reply);
  mesh::Packet gd = flood(PAYLOAD_TYPE_GRP_DATA);
  gd.payload_len = PATH_HASH_SIZE + CIPHER_MAC_SIZE;
  EXPECT_TRUE(filter.allowPacketForward(&gd));
  EXPECT_TRUE(filter.allowPacketForward(&gd));
  EXPECT_FALSE(filter.allowPacketForward(&gd));
}

TEST_F(WhitelistTest, FilterOffIgnoresTheWhitelist) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  command(filter, fs, "filter off", reply);
  EXPECT_TRUE(forwards(other));
}

// ---- stats ------------------------------------------------------------------

TEST_F(WhitelistTest, StatsReply) {
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_STREQ("> Filter: whitelist off", reply);

  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist add Public", reply);
  command(filter, fs, "filter whitelist on", reply);
  EXPECT_TRUE(forwards(listed));
  EXPECT_FALSE(forwards(other));
  EXPECT_FALSE(forwards(other));
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_STREQ("> Whitelist: on, 2 channels, dropped 2", reply);

  command(filter, fs, "filter whitelist remove #listed", reply);
  command(filter, fs, "filter whitelist remove Public", reply);
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_STREQ("> Whitelist: on, 0 channels (empty, inactive), dropped 2", reply);
}

TEST_F(WhitelistTest, BareCommandShowsHelp) {
  command(filter, fs, "filter whitelist", reply);
  EXPECT_STREQ("> filter whitelist [ on | off | list | add [hash] <#name | Public | hex byte> | remove <name> | limit ]", reply);
}

// ---- persistence ------------------------------------------------------------

TEST_F(WhitelistTest, SurvivesSaveAndLoad) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist add hash Public", reply);
  command(filter, fs, "filter whitelist on", reply);

  Filter again{acl, clock};
  ASSERT_TRUE(again.load(&fs));
  mesh::Packet ok = groupText(listed.hash[0], listed.secret);
  mesh::Packet no = groupText(other.hash[0], other.secret);
  mesh::Packet collide = groupText(listed.hash[0], collide_secret);
  EXPECT_TRUE(again.allowPacketForward(&ok));
  EXPECT_FALSE(again.allowPacketForward(&no));
  EXPECT_FALSE(again.allowPacketForward(&collide)) << "the named entry keeps its MAC check";
  command(again, fs, "filter whitelist list", reply);
  char want[64];
  snprintf(want, sizeof(want), "#listed (%02X),Public (%02X hash)", (unsigned)listed.hash[0], (unsigned)pub.hash[0]);
  EXPECT_STREQ(want, reply);
}

// A /filter_prefs written before the whitelist existed ends where it starts:
// it must load as off and empty, whatever the struct held before the read.
TEST_F(WhitelistTest, OlderPrefsFileLoadsAsOff) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);   // saved with the whitelist on

  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  ASSERT_EQ(sizeof(FilterPrefs), raw.size());
  raw.resize(offsetof(FilterPrefs, whitelist_enabled));

  // load over the live filter, whose prefs still hold the whitelist
  ASSERT_TRUE(filter.load(&fs));
  EXPECT_TRUE(forwards(other));
  command(filter, fs, "filter whitelist list", reply);
  EXPECT_STREQ("None", reply);
  command(filter, fs, "filter stats whitelist", reply);
  EXPECT_STREQ("> Filter: whitelist off", reply);
}

TEST_F(WhitelistTest, ResetClearsIt) {
  command(filter, fs, "filter whitelist add #listed", reply);
  command(filter, fs, "filter whitelist on", reply);
  command(filter, fs, "filter reset", reply);
  command(filter, fs, "filter on", reply);
  EXPECT_TRUE(forwards(other));
  command(filter, fs, "filter whitelist list", reply);
  EXPECT_STREQ("None", reply);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
