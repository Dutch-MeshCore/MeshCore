#include <gtest/gtest.h>

#include <algorithm>
#include <string>

// Repeater Filter features on top of the content rules: private (PSK) channels
// on the watch list, allow exceptions, the minimum SNR gate, the full-key
// advert limiter, and how their prefs survive a save / load and an older file.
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

const char* KEY128 = "0123456789abcdef0123456789abcdef";
const char* KEY256 = "00112233445566778899aabbccddeeff102132435465768798a9bacbdcedfe0f";

void keyBytes(const char* hex, uint8_t* secret, int* len) {
  *len = ChannelKey::parseHex(hex, secret);
}

uint8_t hashOf(const uint8_t* secret, int len) {
  uint8_t h;
  mesh::Utils::sha256(&h, 1, secret, len);
  return h;
}

// A flood GRP_TXT "<body>" on the channel with this key, heard at `snr_q`.
mesh::Packet groupText(const uint8_t* secret, int key_len, const char* body, int8_t snr_q = 40) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_GRP_TXT << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memset(p.payload, 0, sizeof(p.payload));
  uint8_t plain[96] = { 0x00, 0xF1, 0x53, 0x65, 0x00 };
  size_t n = strlen(body);
  memcpy(plain + 5, body, n);
  p.payload[0] = hashOf(secret, key_len);
  int len = mesh::Utils::encryptThenMAC(secret, &p.payload[PATH_HASH_SIZE], plain, (int)(5 + n));
  p.payload_len = PATH_HASH_SIZE + len;
  p._snr = snr_q;
  return p;
}

// Public's hash byte is the real 0x11, not what the mock SHA-256 makes of its key.
mesh::Packet publicText(const char* body, int8_t snr_q = 40) {
  mesh::Packet p = groupText(PUBLIC_CHANNEL_SECRET, 16, body, snr_q);
  p.payload[0] = PUBLIC_CHANNEL_HASH;
  return p;
}

mesh::Packet advert(const uint8_t* pub_key, int8_t snr_q = 40) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memset(p.payload, 0, sizeof(p.payload));
  memcpy(p.payload, pub_key, PUB_KEY_SIZE);
  p.payload_len = PUB_KEY_SIZE + 4 + 64;
  p._snr = snr_q;
  return p;
}

struct ExtrasTest : ::testing::Test {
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
    char buf[160];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    f.handleCommand(&fs, buf, reply);
    return reply;
  }

  bool fileHolds(const uint8_t* bytes, size_t n) {
    std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
    return std::search(raw.begin(), raw.end(), bytes, bytes + n) != raw.end();
  }
};

}  // namespace

// ---- private channels on the watch list ---------------------------------------

TEST_F(ExtrasTest, PrivateChannelRulesApplyOnceItsKeyIsWatched) {
  uint8_t secret[32];
  int len;
  keyBytes(KEY128, secret, &len);
  run("filter sender add Spam");
  mesh::Packet p = groupText(secret, len, "Spam: hi");

  EXPECT_TRUE(filter.allowPacketForward(&p)) << "not watched: the rules cannot read it";

  std::string r = run((std::string("filter watch add ops ") + KEY128).c_str());
  EXPECT_EQ("> Filter: watch ops added (private key)", r);
  EXPECT_FALSE(filter.allowPacketForward(&p));

  mesh::Packet ham = groupText(secret, len, "Alice: hi");
  EXPECT_TRUE(filter.allowPacketForward(&ham));
}

TEST_F(ExtrasTest, A256BitKeyWorksToo) {
  uint8_t secret[32];
  int len;
  keyBytes(KEY256, secret, &len);
  ASSERT_EQ(32, len);
  run("filter text add BEACON");
  run((std::string("filter watch add big ") + KEY256).c_str());

  mesh::Packet p = groupText(secret, len, "Bot: BEACON 1");
  EXPECT_FALSE(filter.allowPacketForward(&p));
}

TEST_F(ExtrasTest, AgeLimitCoversPrivateChannels) {
  uint8_t secret[32];
  int len;
  keyBytes(KEY128, secret, &len);
  clock.setCurrentTime(1800000000);   // a set clock; the message stamp is far older
  run("filter age 60");
  run((std::string("filter watch add ops ") + KEY128).c_str());

  mesh::Packet p = groupText(secret, len, "Alice: old news");
  EXPECT_FALSE(filter.allowPacketForward(&p));
}

TEST_F(ExtrasTest, KeysAreNeverEchoed) {
  run((std::string("filter watch add ops ") + KEY128).c_str());
  std::string list = run("filter watch list");
  EXPECT_NE(std::string::npos, list.find("ops (")) << list;
  EXPECT_NE(std::string::npos, list.find(" key)")) << list;
  EXPECT_EQ(std::string::npos, list.find("0123456789")) << list;
}

TEST_F(ExtrasTest, BadKeysAndDuplicatesAreRefused) {
  EXPECT_EQ("> Filter: error <hex key> is 32 or 64 hex digits", run("filter watch add ops 0123"));
  EXPECT_EQ("> Filter: error <hex key> is 32 or 64 hex digits",
            run("filter watch add ops 0123456789abcdef0123456789abcdeg"));
  run((std::string("filter watch add ops ") + KEY128).c_str());
  EXPECT_EQ("Failed", run((std::string("filter watch add ops ") + KEY256).c_str()));
  EXPECT_EQ("Failed", run((std::string("filter watch add Public ") + KEY128).c_str()));
}

TEST_F(ExtrasTest, PrivateKeySurvivesARebootAndRemoveWipesIt) {
  uint8_t secret[32];
  int len;
  keyBytes(KEY128, secret, &len);
  run("filter sender add Spam");
  run((std::string("filter watch add ops ") + KEY128).c_str());
  run("filter watch add #hashtag");
  EXPECT_TRUE(fileHolds(secret, 16));

  Filter rebooted{acl, clock};
  ASSERT_TRUE(rebooted.load(&fs));
  mesh::Packet p = groupText(secret, len, "Spam: hi");
  EXPECT_FALSE(rebooted.allowPacketForward(&p)) << "the stored PSK is the key after a reboot";
  std::string list = runOn(rebooted, "filter watch list");
  EXPECT_NE(std::string::npos, list.find("ops (")) << list;
  EXPECT_NE(std::string::npos, list.find("#hashtag (")) << list;

  runOn(rebooted, "filter watch remove ops");
  EXPECT_FALSE(fileHolds(secret, 16)) << "a removed key must not linger in the prefs file";
}

TEST_F(ExtrasTest, AHashtagSlotNeverTrustsAStoredKey) {
  run("filter watch add #hashtag");
  run("filter sender add Spam");
  // tamper: a stored key without the private-key length is ignored on load
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  size_t at = offsetof(FilterPrefs, watch_channels) + offsetof(FilterChannel, channel) + offsetof(mesh::GroupChannel, secret);
  ASSERT_LT(at + 16, raw.size());
  for (int i = 0; i < 16; i++) raw[at + i] ^= 0x5A;

  Filter rebooted{acl, clock};
  ASSERT_TRUE(rebooted.load(&fs));
  mesh::GroupChannel gc;
  Filter::getChannelHash("#hashtag", &gc);
  mesh::Packet p = groupText(gc.secret, 16, "Spam: hi");
  EXPECT_FALSE(rebooted.allowPacketForward(&p));
}

// ---- allow exceptions ----------------------------------------------------------

TEST_F(ExtrasTest, AllowLetsASenderPastTheRulesOnItsChannel) {
  run("filter sender add *");   // block every sender
  EXPECT_EQ("> Filter: allow Alice on Public added", run("filter allow add Alice Public"));

  mesh::Packet alice = publicText("Alice: hi");
  mesh::Packet bob = publicText("Bob: hi");
  EXPECT_TRUE(filter.allowPacketForward(&alice));
  EXPECT_FALSE(filter.allowPacketForward(&bob));

  EXPECT_EQ("Alice@Public", run("filter allow list"));
  EXPECT_EQ("Alice@Public: 1", run("filter stats allow"));
}

TEST_F(ExtrasTest, AllowCoversTextRulesToo) {
  run("filter text add BEACON");
  run("filter allow add Bot[0-9]");
  mesh::Packet bot = publicText("Bot1: BEACON");
  mesh::Packet other = publicText("Eve: BEACON");
  EXPECT_TRUE(filter.allowPacketForward(&bot));
  EXPECT_FALSE(filter.allowPacketForward(&other));
  EXPECT_EQ("Bot[0-9]@any", run("filter allow list"));
}

TEST_F(ExtrasTest, AllowIsScopedToItsChannel) {
  uint8_t secret[32];
  int len;
  keyBytes(KEY128, secret, &len);
  run((std::string("filter watch add ops ") + KEY128).c_str());
  run("filter sender add Alice");
  run("filter allow add Alice ops");

  mesh::Packet on_ops = groupText(secret, len, "Alice: hi");
  mesh::Packet on_public = publicText("Alice: hi");
  EXPECT_TRUE(filter.allowPacketForward(&on_ops));
  EXPECT_FALSE(filter.allowPacketForward(&on_public));
  EXPECT_EQ("Alice@ops", run("filter allow list"));
}

TEST_F(ExtrasTest, AllowRemoveNeedsTheSameScope) {
  run("filter allow add Alice Public");
  EXPECT_EQ("Failed", run("filter allow remove Alice"));
  EXPECT_EQ("> Filter: allow Alice on Public removed", run("filter allow remove Alice Public"));
  EXPECT_EQ("None", run("filter allow list"));
  EXPECT_EQ("Failed", run("filter allow add Alice nosuchchannel")) << "unknown channel";
  EXPECT_EQ("> Filter: error bad <pattern> syntax", run("filter allow add Bot[0-9"));
}

TEST_F(ExtrasTest, AllowDoesNotBypassTheAgeLimit) {
  clock.setCurrentTime(1800000000);
  run("filter age 60");
  run("filter allow add Alice");
  run("filter sender add Nobody");
  mesh::Packet alice = publicText("Alice: old");
  EXPECT_FALSE(filter.allowPacketForward(&alice));
}

// ---- extended patterns through the CLI -----------------------------------------

TEST_F(ExtrasTest, ExtendedPatternsWorkThroughTheCli) {
  EXPECT_EQ("> Filter: sender Bot[0-9]{2} added", run("filter sender add Bot[0-9]{2}"));
  EXPECT_EQ("> Filter: error bad <pattern> syntax", run("filter text add a{2"));
  run("filter text add ^ping$|^test$");

  mesh::Packet bot = publicText("Bot42: hello");
  mesh::Packet ping = publicText("Alice: ping");
  mesh::Packet chat = publicText("Alice: ping me later");
  EXPECT_FALSE(filter.allowPacketForward(&bot));
  EXPECT_FALSE(filter.allowPacketForward(&ping));
  EXPECT_TRUE(filter.allowPacketForward(&chat));
}

// ---- minimum SNR ---------------------------------------------------------------

TEST_F(ExtrasTest, SnrGateIsOffByDefault) {
  EXPECT_EQ("> Filter: min SNR off", run("filter snr"));
  mesh::Packet faint = publicText("Alice: hi", -80);   // -20 dB
  EXPECT_TRUE(filter.allowPacketForward(&faint));
}

TEST_F(ExtrasTest, SnrGateDropsFaintFloodsAndCountsThem) {
  EXPECT_EQ("> Filter: OK", run("filter snr -7.5"));
  mesh::Packet faint = publicText("Alice: hi", -31);
  mesh::Packet edge = publicText("Alice: hi", -30);
  mesh::Packet loud = publicText("Alice: hi", 20);
  EXPECT_FALSE(filter.allowPacketForward(&faint));
  EXPECT_TRUE(filter.allowPacketForward(&edge));
  EXPECT_TRUE(filter.allowPacketForward(&loud));
  EXPECT_EQ("> Min SNR: -7.5dB, dropped 1", run("filter stats snr"));

  run("filter snr off");
  EXPECT_TRUE(filter.allowPacketForward(&faint));
}

TEST_F(ExtrasTest, SnrGateLeavesDirectRoutingAlone) {
  run("filter snr 0");
  mesh::Packet p = publicText("Alice: hi", -40);
  p.header = ROUTE_TYPE_DIRECT | (PAYLOAD_TYPE_GRP_TXT << PH_TYPE_SHIFT);
  EXPECT_TRUE(filter.allowPacketForward(&p));
}

TEST_F(ExtrasTest, SnrGateRejectsBadValues) {
  EXPECT_EQ("> Filter: error <dB> range is -30 to 20, or off", run("filter snr -40"));
  EXPECT_EQ("> Filter: error <dB> range is -30 to 20, or off", run("filter snr loud"));
}

TEST_F(ExtrasTest, SnrSurvivesARebootAndResetTurnsItOff) {
  run("filter snr -5");
  Filter rebooted{acl, clock};
  ASSERT_TRUE(rebooted.load(&fs));
  EXPECT_EQ("> Min SNR: -5dB, dropped 0", runOn(rebooted, "filter stats snr"));

  runOn(rebooted, "filter reset");
  EXPECT_EQ("> Filter: min SNR off", runOn(rebooted, "filter snr"));
}

// ---- older prefs files ---------------------------------------------------------

TEST_F(ExtrasTest, AFileFromBeforeTheseFieldsLoadsThemAsOff) {
  run("filter snr 5");
  run("filter allow add Alice");
  run((std::string("filter watch add ops ") + KEY128).c_str());
  // cut the file where the previous firmware's struct ended
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  raw.resize(offsetof(FilterPrefs, watch_keylen));

  Filter older{acl, clock};
  ASSERT_TRUE(older.load(&fs));
  EXPECT_EQ("> Filter: min SNR off", runOn(older, "filter snr"));
  EXPECT_EQ("None", runOn(older, "filter allow list"));
  std::string list = runOn(older, "filter watch list");
  EXPECT_EQ(std::string::npos, list.find(" key)")) << "without the key length it is a #name slot: " << list;
}

// ---- help text -----------------------------------------------------------------

TEST_F(ExtrasTest, HelpNamesTheNewCommands) {
  // each group lists its commands, then their stats topics on the second line
  std::string content = run("filter help content");
  std::string limits = run("filter help limits");
  EXPECT_NE(std::string::npos, content.find("allow")) << content;
  EXPECT_NE(std::string::npos, content.find("> filter stats [sender|text|allow")) << content;
  EXPECT_NE(std::string::npos, limits.find("snr")) << limits;
  EXPECT_NE(std::string::npos, limits.find("> filter stats [hops|rate|snr")) << limits;
  EXPECT_NE(std::string::npos, run("filter watch").find("<hex key>"));
  EXPECT_NE(std::string::npos, run("filter allow").find("[channel]"));
}

// ---- advert limiter through the filter -----------------------------------------

TEST_F(ExtrasTest, AdvertWindowKeysOnTheWholePublicKey) {
  run("filter advert 1");
  uint8_t a[PUB_KEY_SIZE], b[PUB_KEY_SIZE];
  for (int i = 0; i < PUB_KEY_SIZE; i++) a[i] = (uint8_t)(i * 7 + 3);
  memcpy(b, a, sizeof(b));
  b[PUB_KEY_SIZE - 1] ^= 0x80;

  mesh::Packet pa = advert(a);
  mesh::Packet pb = advert(b);
  EXPECT_TRUE(filter.allowPacketForward(&pa));
  EXPECT_TRUE(filter.allowPacketForward(&pb)) << "only the first four bytes are shared";
  EXPECT_FALSE(filter.allowPacketForward(&pa));
  // first line only: the advert time check reports on a second line
  std::string stats = run("filter stats advert");
  EXPECT_EQ("> Advert origins: window 1h, dropped 1, cache 2/2048", stats.substr(0, stats.find('\n')));
}

TEST_F(ExtrasTest, ChangingTheAdvertWindowClearsHistory) {
  run("filter advert 1");
  uint8_t a[PUB_KEY_SIZE] = { 1, 2, 3 };
  mesh::Packet pa = advert(a);
  ASSERT_TRUE(filter.allowPacketForward(&pa));
  run("filter advert 2");
  EXPECT_TRUE(filter.allowPacketForward(&pa));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
