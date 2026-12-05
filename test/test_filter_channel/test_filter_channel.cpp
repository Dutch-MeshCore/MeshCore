#include <gtest/gtest.h>

// The channel block list of the repeater Filter: an entry drops a group text
// only when the MAC checks out under the channel's key, so another channel that
// happens to share the one-byte hash is still forwarded. An entry added with
// `filter channel add hash` keeps the old behaviour and drops on the byte alone.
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

void command(Filter& filter, FILESYSTEM& fs, const char* cmd, char* reply) {
  char buf[64];
  strncpy(buf, cmd, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  reply[0] = '\0';
  filter.handleCommand(&fs, buf, reply);
}

struct ChannelFilterTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs;
  Filter filter{acl, clock};
  char reply[FILTER_REPLY_SIZE];
  mesh::GroupChannel blocked;
  uint8_t other_secret[PUB_KEY_SIZE];

  void SetUp() override {
    ASSERT_TRUE(filter.load(&fs));
    command(filter, fs, "filter on", reply);
    ASSERT_TRUE(Filter::getChannelHash("#blocked", &blocked));
    memset(other_secret, 0, sizeof(other_secret));
    for (int i = 0; i < 16; i++) other_secret[i] = (uint8_t)(0x40 + i);
  }
};

}  // namespace

TEST_F(ChannelFilterTest, KeyEntryDropsTheChannelItself) {
  command(filter, fs, "filter channel add #blocked", reply);
  mesh::Packet p = groupText(blocked.hash[0], blocked.secret);
  EXPECT_FALSE(filter.allowPacketForward(&p));
}

TEST_F(ChannelFilterTest, KeyEntryForwardsAnotherChannelWithTheSameHashByte) {
  command(filter, fs, "filter channel add #blocked", reply);
  mesh::Packet p = groupText(blocked.hash[0], other_secret);
  EXPECT_TRUE(filter.allowPacketForward(&p)) << "a hash collision must not be dropped";
}

TEST_F(ChannelFilterTest, KeyEntryForwardsOtherHashBytes) {
  command(filter, fs, "filter channel add #blocked", reply);
  mesh::Packet p = groupText((uint8_t)(blocked.hash[0] + 1), blocked.secret);
  EXPECT_TRUE(filter.allowPacketForward(&p));
}

TEST_F(ChannelFilterTest, HashEntryDropsOnTheHashByteAlone) {
  command(filter, fs, "filter channel add hash #blocked", reply);
  EXPECT_NE(nullptr, strstr(reply, "hash only")) << reply;
  mesh::Packet own = groupText(blocked.hash[0], blocked.secret);
  mesh::Packet other = groupText(blocked.hash[0], other_secret);
  EXPECT_FALSE(filter.allowPacketForward(&own));
  EXPECT_FALSE(filter.allowPacketForward(&other));
}

TEST_F(ChannelFilterTest, AddingAgainSwitchesTheModeInPlace) {
  command(filter, fs, "filter channel add hash #blocked", reply);
  command(filter, fs, "filter channel add #blocked", reply);
  command(filter, fs, "filter channel list", reply);
  EXPECT_EQ(nullptr, strstr(reply, "hash")) << reply;
  EXPECT_EQ(nullptr, strstr(reply, ",")) << "one entry, not two: " << reply;

  mesh::Packet other = groupText(blocked.hash[0], other_secret);
  EXPECT_TRUE(filter.allowPacketForward(&other));

  command(filter, fs, "filter channel add hash #blocked", reply);
  command(filter, fs, "filter channel list", reply);
  EXPECT_NE(nullptr, strstr(reply, " hash)")) << reply;
  EXPECT_FALSE(filter.allowPacketForward(&other));
}

TEST_F(ChannelFilterTest, RemoveClearsTheHashMode) {
  command(filter, fs, "filter channel add hash #blocked", reply);
  command(filter, fs, "filter channel remove #blocked", reply);
  command(filter, fs, "filter channel add #blocked", reply);   // reuses the freed slot
  mesh::Packet other = groupText(blocked.hash[0], other_secret);
  EXPECT_TRUE(filter.allowPacketForward(&other)) << "the freed slot must not keep the hash mode";
}

// "hash" is not a channel name (no '#'): it would derive a key no app uses, so
// the add is refused instead of adding an entry that never matches.
TEST_F(ChannelFilterTest, AddHashWithoutAChannelIsRefused) {
  command(filter, fs, "filter channel add hash", reply);
  EXPECT_STREQ("> Filter: error channel is #name or Public", reply);
  command(filter, fs, "filter channel list", reply);
  EXPECT_STREQ("None", reply);
}

TEST_F(ChannelFilterTest, StatsSeparatesEntriesWithCommaAndSpace) {
  command(filter, fs, "filter channel add #nl", reply);
  command(filter, fs, "filter channel add hash #bot", reply);
  command(filter, fs, "filter stats channel", reply);
  EXPECT_STREQ("#nl (23): 0, #bot (23 hash): 0", reply);
}

// The toolbox reads this list back, so it keeps the compact form: every byte
// spent on a separator is one less for a channel name.
TEST_F(ChannelFilterTest, ListStaysCompact) {
  command(filter, fs, "filter channel add #nl", reply);
  command(filter, fs, "filter channel add hash #bot", reply);
  command(filter, fs, "filter channel list", reply);
  EXPECT_STREQ("#nl (23),#bot (23 hash)", reply);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
