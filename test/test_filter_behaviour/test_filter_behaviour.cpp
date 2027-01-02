#include <gtest/gtest.h>

#include <string>
#include <vector>

// Both headers in one translation unit: the filter must not redefine a type
// the shared helpers already own.
#include <helpers/ChannelDetails.h>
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

class FilterTest : public ::testing::Test {
protected:
  ClientACL acl;
  FixedClock clock;
  FsMock fs;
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
};

mesh::Packet flood(uint8_t type, uint8_t hops = 0) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (type << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, hops);
  memset(p.path, 0, sizeof(p.path));
  memset(p.payload, 0, sizeof(p.payload));
  p.payload_len = 4;
  return p;
}

// A group text for the channel with this 1-byte hash. 17 bytes of ciphertext
// after the MAC is not block-aligned, so MACThenDecrypt returns 0 for any key:
// the same outcome as a real MAC failure, without depending on the (inert)
// native crypto mocks.
mesh::Packet groupText(uint8_t channel_hash) {
  mesh::Packet p = flood(PAYLOAD_TYPE_GRP_TXT);
  p.payload[0] = channel_hash;
  p.payload_len = PATH_HASH_SIZE + CIPHER_MAC_SIZE + 17;
  return p;
}

}  // namespace

// A private channel whose 1-byte hash collides with Public (0x11) cannot be
// decrypted with the Public key. That says nothing about its content, so the
// malformed scan must let it through instead of dropping it as too short.
TEST_F(FilterTest, MalformedScanKeepsUndecryptableHashCollision) {
  run("filter malformed on");
  mesh::Packet p = groupText(PUBLIC_CHANNEL_HASH);
  EXPECT_TRUE(filter.allowPacketForward(&p));
}

TEST_F(FilterTest, MalformedWithBadArgumentReplies) {
  std::string reply = run("filter malformed maybe");
  EXPECT_NE(reply.find("syntax error"), std::string::npos) << reply;
}

// Group text from a blocked channel is dropped by the block list; it must not
// also use up the group-text rate budget that legitimate channels share.
TEST_F(FilterTest, BlockedChannelDoesNotUseGroupTextBudget) {
  ASSERT_EQ(run("filter rate 5 2 60"), "> Filter: OK");   // GRP_TXT: 2 per 60 s
  run("filter channel add hash #spam");                    // hash only: no MAC needed to match
  mesh::GroupChannel spam;
  ASSERT_TRUE(Filter::getChannelHash("#spam", &spam));

  uint8_t other = 0x20;
  while (other == spam.hash[0] || other == PUBLIC_CHANNEL_HASH) other++;

  mesh::Packet blocked = groupText(spam.hash[0]);
  for (int i = 0; i < 3; i++) EXPECT_FALSE(filter.allowPacketForward(&blocked));

  mesh::Packet ok = groupText(other);
  EXPECT_TRUE(filter.allowPacketForward(&ok));
  EXPECT_TRUE(filter.allowPacketForward(&ok));
  EXPECT_FALSE(filter.allowPacketForward(&ok));            // the budget itself still applies
}

// 300 used to wrap to 44 in a uint8_t and was stored as the hop limit.
TEST_F(FilterTest, HopsOutOfRangeIsRejected) {
  std::string reply = run("filter hops 3 300");
  EXPECT_NE(reply.find("error"), std::string::npos) << reply;

  mesh::Packet p = flood(PAYLOAD_TYPE_ACK, 8);              // default ACK hop limit is 8
  EXPECT_FALSE(filter.allowPacketForward(&p));
}

TEST_F(FilterTest, TypeOutOfRangeIsRejected) {
  EXPECT_NE(run("filter hops 256 4").find("error"), std::string::npos);    // wrapped to type 0
  EXPECT_NE(run("filter rate 259 5 60").find("error"), std::string::npos); // wrapped to type 3
}

TEST_F(FilterTest, RateOutOfRangeIsRejected) {
  std::string reply = run("filter rate 3 70000 60");       // 70000 wrapped to 4464
  EXPECT_NE(reply.find("error"), std::string::npos) << reply;
}

// Same rule for an entry matched by key, with a packet that really is on it.
TEST_F(FilterTest, KeyBlockedChannelDoesNotUseGroupTextBudget) {
  ASSERT_EQ(run("filter rate 5 1 60"), "> Filter: OK");
  run("filter channel add #spam");
  mesh::GroupChannel spam;
  ASSERT_TRUE(Filter::getChannelHash("#spam", &spam));

  mesh::Packet blocked = flood(PAYLOAD_TYPE_GRP_TXT);
  uint8_t plain[16] = { 0x00, 0xF1, 0x53, 0x65, 0x00, 'a', ':', ' ', 'h', 'i' };
  blocked.payload[0] = spam.hash[0];
  blocked.payload_len = PATH_HASH_SIZE +
      mesh::Utils::encryptThenMAC(spam.secret, &blocked.payload[PATH_HASH_SIZE], plain, sizeof(plain));
  for (int i = 0; i < 3; i++) EXPECT_FALSE(filter.allowPacketForward(&blocked));

  mesh::Packet ok = groupText((uint8_t)(spam.hash[0] + 1));
  EXPECT_TRUE(filter.allowPacketForward(&ok));
}

TEST_F(FilterTest, HashBytesOutOfRangeIsRejected) {
  EXPECT_NE(run("filter hash 257").find("error"), std::string::npos);      // wrapped to 1
}

TEST_F(FilterTest, RateNegativeIsRejected) {
  EXPECT_NE(run("filter rate 3 -1 60").find("error"), std::string::npos);
  EXPECT_NE(run("filter rate 3 5 -1").find("error"), std::string::npos);
}

// load() derives the key from the stored name, so a name cut to 31 characters
// would block another channel after a reboot. It is refused in both modes; a
// name that just fits (31 characters) is still accepted.
TEST_F(FilterTest, OverlongChannelNameIsRejected) {
  EXPECT_EQ(run("filter channel add #a-channel-name-that-is-far-too-long-to-fit"), "Failed");
  EXPECT_EQ(run("filter channel add hash #a-channel-name-that-is-far-too-long-to-fit"), "Failed");
  EXPECT_EQ(run("filter channel add #23456789012345678901234567890123"), "Failed");   // 33
  EXPECT_EQ(run("filter channel add #2345678901234567890123456789012"), "Failed");    // 32
  EXPECT_NE(run("filter channel add #234567890123456789012345678901"), "Failed");     // 31
}

// Issue 155: `filter reset` rebuilds the settings in place. Every byte must end
// up at its default, whatever was stored there before.
TEST_F(FilterTest, ResetRestoresEveryByteOfThePrefs) {
  static const FilterPrefs defaults;   // static: padding is zero as well
  FsMock kept(true);                   // keeps what is saved
  kept.raw(FILTER_PREFS_FILE).assign(sizeof(FilterPrefs), 0xAB);
  ASSERT_TRUE(filter.load(&kept));

  char cmd[] = "filter reset";
  char reply[FILTER_REPLY_SIZE] = "";
  filter.handleCommand(&kept, cmd, reply);
  EXPECT_STREQ("> Filter: preferences reset", reply);

  const std::vector<uint8_t>& saved = kept.raw(FILTER_PREFS_FILE);
  ASSERT_EQ(sizeof(FilterPrefs), saved.size());
  const uint8_t* want = reinterpret_cast<const uint8_t*>(&defaults);
  for (size_t i = 0; i < saved.size(); i++) ASSERT_EQ(want[i], saved[i]) << "byte " << i;
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
