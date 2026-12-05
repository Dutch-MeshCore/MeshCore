#include <gtest/gtest.h>

#include <string>

// Repeater filter settings the CLI accepted (often with "OK" or "added") that
// then never, or only rarely, took effect. Each test pins one of them.
#include "../../examples/simple_repeater/Filter.h"

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

namespace {

class FixedClock : public mesh::RTCClock {
  uint32_t _now = 1790000000;
public:
  uint32_t getCurrentTime() override { return _now; }
  void setCurrentTime(uint32_t time) override { _now = time; }
};

mesh::Packet advert(uint8_t seed) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memset(p.payload, 0, sizeof(p.payload));
  for (int i = 0; i < PUB_KEY_SIZE; i++) p.payload[i] = (uint8_t)(seed * 31 + i);
  p.payload_len = PUB_KEY_SIZE + 4 + 64;
  p._snr = 40;
  return p;
}

// A flood GRP_TXT "<sender>: <text>" on the channel with this key and hash,
// relayed through `via`.
mesh::Packet groupText(const uint8_t* secret, uint8_t hash, const char* body, uint8_t via = 0) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_GRP_TXT << PH_TYPE_SHIFT);
  if (via != 0) {
    p.setPathHashSizeAndCount(1, 1);
    p.path[0] = via;
  } else {
    p.setPathHashSizeAndCount(1, 0);
  }
  memset(p.payload, 0, sizeof(p.payload));
  uint32_t ts = 1790000000;
  uint8_t plain[96];
  memcpy(plain, &ts, 4);
  plain[4] = 0;
  size_t n = strlen(body);
  memcpy(plain + 5, body, n);
  p.payload[0] = hash;
  int len = mesh::Utils::encryptThenMAC(secret, &p.payload[PATH_HASH_SIZE], plain, (int)(5 + n));
  p.payload_len = PATH_HASH_SIZE + len;
  p._snr = 40;
  return p;
}

mesh::Packet publicText(const char* body, uint8_t via = 0) {
  return groupText(PUBLIC_CHANNEL_SECRET, PUBLIC_CHANNEL_HASH, body, via);
}

struct AuditTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override {
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
  }

  std::string run(const char* cmd) {
    char buf[160];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    filter.handleCommand(&fs, buf, reply);
    return reply;
  }

  // One line of `filter hops` / `filter rate`, e.g. "00: 8".
  std::string line(const char* cmd, int type) {
    std::string all = run(cmd);
    char key[8];
    snprintf(key, sizeof(key), "\n%02d: ", type);
    size_t at = all.find(key);
    if (at == std::string::npos) return "";
    size_t end = all.find('\n', at + 1);
    return all.substr(at + 1, end == std::string::npos ? std::string::npos : end - at - 1);
  }
};

}  // namespace

// ---- numeric arguments: atol() read junk as 0 (type 0 is REQ) -------------------

TEST_F(AuditTest, HopsRefusesANonNumericType) {
  EXPECT_EQ("> Filter: error <type> range is 0-11", run("filter hops GRP_TXT 16"));
  EXPECT_EQ("00: 8", line("filter hops", 0)) << "REQ must not be changed by a typo";
}

TEST_F(AuditTest, HopsRefusesANonNumericCount) {
  EXPECT_EQ("> Filter: error <max_hops> range is 0-64", run("filter hops 5 many"));
  EXPECT_EQ("05: 32", line("filter hops", 5));
}

TEST_F(AuditTest, RateRefusesJunkInEveryArgument) {
  EXPECT_EQ("> Filter: error <type> range is 0-11", run("filter rate ADVERT 3 60"));
  EXPECT_EQ("> Filter: error <limit> and <soft> range is 0-65535", run("filter rate 4 3x 60"));
  EXPECT_EQ("> Filter: error <limit> and <soft> range is 0-65535", run("filter rate 4 3 60 two"));
  EXPECT_EQ("00: 5,60,0", line("filter rate", 0));
  EXPECT_EQ("04: 10,60,0", line("filter rate", 4));
}

TEST_F(AuditTest, RateRefusesANonNumericWindowWithTheSyntaxError) {
  EXPECT_EQ("> Filter: syntax error 'filter rate <type> <limit> <secs> [soft]'", run("filter rate 4 3 1m"));
  EXPECT_EQ("04: 10,60,0", line("filter rate", 4));
  // a zero window was accepted before and still is: reply strings are a
  // consumed interface, so only input that was never valid gets a new answer
  EXPECT_EQ("> Filter: OK", run("filter rate 4 3 0"));
  EXPECT_EQ("> Filter: error <secs> must not be negative", run("filter rate 4 3 -5"));
}

TEST_F(AuditTest, RateWindowsSaturateLikeAtolDid) {
  EXPECT_EQ("> Filter: OK", run("filter rate 4 3 2147483647"));
  EXPECT_EQ("04: 3,2147483647,0", line("filter rate", 4));
  EXPECT_EQ("> Filter: OK", run("filter rate 4 3 4294967295"));
  EXPECT_EQ("04: 3,2147483647,0", line("filter rate", 4));
}

TEST_F(AuditTest, HashRefusesTrailingJunk) {
  EXPECT_EQ("> Filter: error hash bytes range is 1-3", run("filter hash 2b"));
  EXPECT_EQ("> Filter: minimal 1 bytes path hash size", run("filter hash"));
}

TEST_F(AuditTest, AdvertRefusesJunkButKeepsOff) {
  EXPECT_EQ("> Filter: error <hours> range is 0-720", run("filter advert 4x8"));
  EXPECT_EQ("> Filter: OK", run("filter advert 48"));
  EXPECT_EQ("> Filter: OK", run("filter advert off"));
  EXPECT_EQ(0, run("filter advert").find("> Filter: advert origin window 0h"));
}

// ---- channel names: a name without '#' derives a key no app uses ------------------

TEST_F(AuditTest, ChannelAddNeedsAHashtagNameOrPublic) {
  EXPECT_EQ("> Filter: error channel is #name or Public", run("filter channel add bots"));
  EXPECT_EQ("> Filter: error channel is #name or Public", run("filter channel add hash"));
  EXPECT_EQ("> Filter: error channel is #name or Public", run("filter channel add hash public"));
  EXPECT_EQ("None", run("filter channel list"));
  EXPECT_EQ("> Filter: channel #bots added", run("filter channel add #bots"));
  EXPECT_EQ("> Filter: channel Public added (hash only)", run("filter channel add hash Public"));
}

TEST_F(AuditTest, WatchAddNeedsAHashtagNameUnlessAKeyIsGiven) {
  EXPECT_EQ("> Filter: error watch is #name, or <name> <hex key>", run("filter watch add bots"));
  EXPECT_EQ("Public (11)", run("filter watch list"));
  EXPECT_EQ("> Filter: watch #bots added", run("filter watch add #bots"));
  EXPECT_EQ("> Filter: watch ops added (private key)",
            run("filter watch add ops 0123456789abcdef0123456789abcdef"));
}

// ---- advert window vs rate limit ---------------------------------------------------

TEST_F(AuditTest, AnAdvertTheRateLimitDroppedIsNotHeldBackForTheWindow) {
  run("filter advert 24");
  run("filter rate 4 1 60");
  mesh::Packet a = advert(1);
  mesh::Packet b = advert(2);
  ASSERT_TRUE(filter.allowPacketForward(&a));
  ASSERT_FALSE(filter.allowPacketForward(&b)) << "over the advert rate limit";

  clock.setCurrentTime(clock.getCurrentTime() + 61);   // the rate window rolls
  EXPECT_TRUE(filter.allowPacketForward(&b)) << "b was never relayed, so the window must not hold it back";
  EXPECT_FALSE(filter.allowPacketForward(&a)) << "a was relayed, so the window still holds it back";
}

// ---- per-slot counters follow the slot, not the rule -------------------------------

TEST_F(AuditTest, ANewSenderRuleDoesNotInheritTheDropsOfARemovedOne) {
  run("filter sender add Spammer");
  mesh::Packet p = publicText("Spammer: buy");
  ASSERT_FALSE(filter.allowPacketForward(&p));
  ASSERT_EQ("Spammer: 1", run("filter stats sender"));
  run("filter sender remove Spammer");
  run("filter sender add Other");
  EXPECT_EQ("Other: 0", run("filter stats sender"));
}

TEST_F(AuditTest, ANewTextRuleDoesNotInheritTheDropsOfARemovedOne) {
  run("filter text add buy");
  mesh::Packet p = publicText("Spammer: buy");
  ASSERT_FALSE(filter.allowPacketForward(&p));
  run("filter text remove buy");
  run("filter text add sell");
  EXPECT_EQ("sell: 0", run("filter stats text"));
}

TEST_F(AuditTest, ANewPathPrefixDoesNotInheritTheDropsOfARemovedOne) {
  run("filter path add A1");
  mesh::Packet p = publicText("Alice: hi", 0xA1);
  ASSERT_FALSE(filter.allowPacketForward(&p));
  ASSERT_EQ("A1: 1", run("filter stats path"));
  run("filter path remove A1");
  run("filter path add B2");
  EXPECT_EQ("B2: 0", run("filter stats path"));
}

TEST_F(AuditTest, ANewBlockedChannelDoesNotInheritTheDropsOfARemovedOne) {
  mesh::GroupChannel gc;
  Filter::getChannelHash("#spam", &gc);   // the key the filter derives, mock SHA-256 or not
  run("filter channel add #spam");
  mesh::Packet p = groupText(gc.secret, gc.hash[0], "Alice: hi");
  ASSERT_FALSE(filter.allowPacketForward(&p));
  ASSERT_NE(std::string::npos, run("filter stats channel").find(": 1"));
  run("filter channel remove #spam");
  run("filter channel add #bots");
  EXPECT_EQ(std::string::npos, run("filter stats channel").find(": 1")) << run("filter stats channel");
}

// ---- watched channels sharing a hash byte -------------------------------------------

namespace {

// A 128-bit key, as hex, whose channel hash byte is `want`: the first of a
// counted series that lands on it.
std::string keyWithHash(uint8_t want, uint8_t* secret, int skip = 0) {
  for (uint32_t i = 0; i < 0x10000; i++) {   // the first two key bytes, every value
    uint8_t k[16] = {};
    for (int b = 0; b < 16; b++) k[b] = (uint8_t)(0x5A ^ b);
    k[0] = (uint8_t)i;
    k[1] = (uint8_t)(i >> 8);   // the mock MAC depends on the first key bytes
    uint8_t h;
    mesh::Utils::sha256(&h, 1, k, 16);
    if (h != want || skip-- > 0) continue;
    memcpy(secret, k, 16);
    char hex[33];
    mesh::Utils::toHex(hex, k, 16);
    return hex;
  }
  return "";
}

}  // namespace

TEST_F(AuditTest, RulesReadASecondWatchedChannelWithTheSameHashByte) {
  uint8_t a[32] = {}, b[32] = {};
  std::string ka = keyWithHash(0x42, a);
  std::string kb = keyWithHash(0x42, b, 1);
  ASSERT_FALSE(ka.empty());
  ASSERT_FALSE(kb.empty());
  ASSERT_NE(ka, kb);
  ASSERT_EQ("> Filter: watch ops added (private key)", run(("filter watch add ops " + ka).c_str()));
  ASSERT_EQ("> Filter: watch crew added (private key)", run(("filter watch add crew " + kb).c_str()));
  run("filter sender add Spammer");

  mesh::Packet pa = groupText(a, 0x42, "Spammer: one");
  mesh::Packet pb = groupText(b, 0x42, "Spammer: two");
  EXPECT_FALSE(filter.allowPacketForward(&pa));
  EXPECT_FALSE(filter.allowPacketForward(&pb)) << "crew shares ops' hash byte but must still be read";
}

TEST_F(AuditTest, RulesReadAWatchedChannelThatSharesPublicsHashByte) {
  uint8_t k[32] = {};
  std::string hex = keyWithHash(PUBLIC_CHANNEL_HASH, k);
  ASSERT_FALSE(hex.empty());
  run(("filter watch add ops " + hex).c_str());
  run("filter sender add Spammer");

  mesh::Packet priv = groupText(k, PUBLIC_CHANNEL_HASH, "Spammer: hi");
  EXPECT_FALSE(filter.allowPacketForward(&priv)) << "the Public key fails, the watched key opens it";
  mesh::Packet pub = publicText("Spammer: hi");
  EXPECT_FALSE(filter.allowPacketForward(&pub));
}

TEST_F(AuditTest, TheMalformedScanStillJudgesPublicOnly) {
  uint8_t k[32] = {};
  std::string hex = keyWithHash(PUBLIC_CHANNEL_HASH, k);
  ASSERT_FALSE(hex.empty());
  run(("filter watch add ops " + hex).c_str());
  run("filter sender add Nobody");
  run("filter malformed on");

  mesh::Packet priv = groupText(k, PUBLIC_CHANNEL_HASH, "");   // empty text: malformed on Public
  EXPECT_TRUE(filter.allowPacketForward(&priv)) << "not Public, so not scanned";
  mesh::Packet pub = publicText("");
  EXPECT_FALSE(filter.allowPacketForward(&pub));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
