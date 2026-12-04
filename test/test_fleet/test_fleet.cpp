#include <gtest/gtest.h>
#include <cstring>
#include <string>
#include <vector>

#include <ed_25519.h>

#include "../../examples/simple_repeater/Fleet.h"

// ---------------------------------------------------------------------------
// helpers

static void mockSha(uint8_t* out, size_t out_len, const uint8_t* data, size_t len) {
  // deterministic stand-in; the tests compute the channel id the same way
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; i++) { h ^= data[i]; h *= 16777619u; }
  for (size_t i = 0; i < out_len; i++) { h ^= (uint32_t)i; h *= 16777619u; out[i] = (uint8_t)(h >> 24); }
}

struct Keys {
  uint8_t pub[32];
  uint8_t prv[64];
  explicit Keys(uint8_t seed_byte) {
    uint8_t seed[32];
    memset(seed, seed_byte, sizeof(seed));
    ed25519_create_keypair(pub, prv, seed);
  }
};

static const uint8_t CHAN_SECRET_HEX_BYTES[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };

static void chanId(uint8_t* out) { mockSha(out, FLEET_CHAN_ID_LEN, CHAN_SECRET_HEX_BYTES, 16); }

static std::vector<uint8_t> makeJob(const Keys& k, uint32_t counter, const char* target, const char* script,
                                    uint8_t flags = 0, uint32_t expires = 0, uint32_t run_at = 0,
                                    const uint8_t* chan_id_override = nullptr, const char* domain = FLEET_DOMAIN) {
  std::vector<uint8_t> b;
  b.push_back(FLEET_VERSION);
  b.push_back(flags);
  for (int i = 0; i < 4; i++) b.push_back(k.pub[i]);
  auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> (8 * i))); };
  put32(counter);
  put32(expires);
  put32(run_at);
  b.push_back((uint8_t)strlen(target));
  b.insert(b.end(), target, target + strlen(target));
  b.insert(b.end(), script, script + strlen(script));

  uint8_t cid[FLEET_CHAN_ID_LEN];
  if (chan_id_override) memcpy(cid, chan_id_override, sizeof(cid)); else chanId(cid);
  std::vector<uint8_t> msg(domain, domain + strlen(domain));
  msg.insert(msg.end(), cid, cid + sizeof(cid));
  msg.insert(msg.end(), b.begin(), b.end());
  uint8_t sig[64];
  ed25519_sign(sig, msg.data(), msg.size(), k.pub, k.prv);
  b.insert(b.end(), sig, sig + 64);
  return b;
}

struct Sent { std::string line; std::vector<uint8_t> path; uint8_t path_len; };

class TestHost : public FleetHost {
public:
  std::vector<std::string> executed;
  std::vector<Sent> acks;
  bool ack_allowed = true;
  int prefs_saves = 0, replay_saves = 0;
  std::string fail_cmd;   // reply "Error" for this one

  bool fleetVerify(const uint8_t* pub, const uint8_t* sig, const uint8_t* msg, size_t len) override {
    return ed25519_verify(sig, msg, len, pub) == 1;
  }
  void fleetExec(char* cmd, char* reply) override {
    executed.push_back(cmd);
    if (fail_cmd == cmd) strcpy(reply, "Error: nope");
    else snprintf(reply, FLEET_REPLY_SIZE, "OK %s", cmd);
  }
  bool fleetAckAllowed() override { return ack_allowed; }
  void fleetSendAck(const char* line, const uint8_t* path, uint8_t path_len) override {
    Sent s;
    s.line = line;
    size_t n = (path_len & 63) * ((path_len >> 6) + 1);
    s.path.assign(path, path + n);
    s.path_len = path_len;
    acks.push_back(s);
  }
  void fleetAckTag(const uint8_t*, const uint8_t*, size_t, uint8_t tag[FLEET_ACK_TAG_LEN]) override {
    memset(tag, 0xAB, FLEET_ACK_TAG_LEN);
  }
  void fleetSha256(uint8_t* out, size_t out_len, const uint8_t* data, size_t len) override { mockSha(out, out_len, data, len); }
  uint32_t fleetRandom(uint32_t) override { return 0; }
  void fleetSavePrefs() override { prefs_saves++; }
  void fleetSaveReplay() override { replay_saves++; }
};

static const uint32_t NOW = 1800000000u;   // 2027-01-15, a plausible clock

class FleetTest : public ::testing::Test {
protected:
  TestHost host;
  Fleet fleet;
  Keys admin{0x11};
  Keys recovery{0x22};
  Keys stranger{0x33};
  uint8_t self_pub[32];
  uint32_t ms = 1000;

  void SetUp() override {
    for (int i = 0; i < 32; i++) self_pub[i] = (uint8_t)(0xA0 + i);
    fleet.begin(&host, self_pub);
    cli("fleet channel 0102030405060708090a0b0c0d0e0f10");
    cli(std::string("fleet key set 0 ") + hex(admin.pub, 32) + " admin");
    cli(std::string("fleet key set 1 ") + hex(recovery.pub, 32) + " keys");
    cli("fleet tags nl-ut,solar");
    cli("fleet maxlevel keys");
    cli("fleet ack.spread 0");
    cli("fleet on");
  }

  static std::string hex(const uint8_t* p, size_t n) {
    char buf[200];
    fleet::toHex(buf, p, n);
    return buf;
  }

  std::string cli(const std::string& cmd) {
    char c[200], reply[FLEET_REPLY_SIZE];
    strcpy(c, cmd.c_str());
    reply[0] = 0;
    fleet.handleCommand(c, reply);
    return reply;
  }

  void deliver(const std::vector<uint8_t>& b, const uint8_t* path = nullptr, uint8_t path_len = 0, uint32_t now = NOW) {
    static const uint8_t none[1] = { 0 };
    fleet.onJob(b.data(), b.size(), path ? path : none, path_len, now, ms);
  }

  void run(int passes = 20, uint32_t now = NOW, uint32_t step_ms = 100) {
    for (int i = 0; i < passes; i++) { ms += step_ms; fleet.loop(now, ms); }
  }
};

// ---------------------------------------------------------------------------
// parsing

TEST(FleetParse, RoundTripsFields) {
  Keys k(7);
  auto b = makeJob(k, 42, "nl-ut", "get name;ver", FLEET_ACK_ALL | FLEET_F_STRICT, 123, 456);
  FleetJob job;
  ASSERT_TRUE(fleet::parseJob(b.data(), b.size(), job));
  EXPECT_EQ(42u, job.counter);
  EXPECT_EQ(123u, job.expires);
  EXPECT_EQ(456u, job.run_at);
  EXPECT_STREQ("nl-ut", job.target);
  EXPECT_STREQ("get name;ver", job.script);
  EXPECT_EQ(0, memcmp(job.key_id, k.pub, 4));
  EXPECT_EQ(b.size() - 64, job.body_len);
}

TEST(FleetParse, RejectsBadInput) {
  Keys k(7);
  FleetJob job;
  auto b = makeJob(k, 1, "*", "ver");
  EXPECT_FALSE(fleet::parseJob(b.data(), 20, job));                    // too short
  auto v = b; v[0] = 2;
  EXPECT_FALSE(fleet::parseJob(v.data(), v.size(), job));              // version
  auto c0 = makeJob(k, 0, "*", "ver");
  EXPECT_FALSE(fleet::parseJob(c0.data(), c0.size(), job));            // counter 0
  auto t = b; t[18] = 200;
  EXPECT_FALSE(fleet::parseJob(t.data(), t.size(), job));              // tlen overruns
  auto ctl = makeJob(k, 1, "*", "ver\x01");
  EXPECT_FALSE(fleet::parseJob(ctl.data(), ctl.size(), job));          // control char
  auto am = makeJob(k, 1, "*", "ver", 3);
  EXPECT_FALSE(fleet::parseJob(am.data(), am.size(), job));            // ack mode 3
  std::vector<uint8_t> big(FLEET_MAX_BLOB + 1, 'a'); big[0] = 1;
  EXPECT_FALSE(fleet::parseJob(big.data(), big.size(), job));
}

TEST(FleetParse, MaxSizeFits) {
  Keys k(7);
  std::string script(FLEET_TEXT_MAX - 1, 'x');
  auto b = makeJob(k, 1, "*", script.c_str());
  EXPECT_EQ((size_t)FLEET_MAX_BLOB, b.size());
  FleetJob job;
  EXPECT_TRUE(fleet::parseJob(b.data(), b.size(), job));
}

TEST(FleetParse, SplitScript) {
  char s[] = " set a 1 ;;set b 2\n ver ";
  char* cmds[8];
  ASSERT_EQ(3, fleet::splitScript(s, cmds, 8));
  EXPECT_STREQ("set a 1", cmds[0]);
  EXPECT_STREQ("set b 2", cmds[1]);
  EXPECT_STREQ("ver", cmds[2]);
  char many[] = "a;b;c;d;e;f;g;h;i";
  EXPECT_EQ(-1, fleet::splitScript(many, cmds, 8));
  char empty[] = " ; ";
  EXPECT_EQ(-1, fleet::splitScript(empty, cmds, 8));
}

static std::vector<uint8_t> unhex(const char* h) {
  std::vector<uint8_t> v;
  for (size_t i = 0; h[i] && h[i + 1]; i += 2) {
    unsigned b; sscanf(h + i, "%2x", &b); v.push_back((uint8_t)b);
  }
  return v;
}

// Vector produced by tools/dmc_fleet.py (seed 00..1f, channel #dmc-fleet-test, counter 5,
// target nl-ut, ack all, expires 1800000000): the Python signer and the firmware agree.
TEST(FleetParse, PythonToolInterop) {
  auto pub = unhex("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8");
  auto cid = unhex("26c2a58124e93b71");
  auto blob = unhex("010203a107bf0500000000d2496b00000000056e6c2d757473657420666c6f6f642e6d61782034383775"
                    "e1987e360f40a698700afe64353ee336c4c54fb6d554fe33c654fa2bed5b100409e053fc693f3463fc6b"
                    "7d2e28f17d888090f955bd14fa53470489837e0e");
  FleetJob job;
  ASSERT_TRUE(fleet::parseJob(blob.data(), blob.size(), job));
  EXPECT_EQ(5u, job.counter);
  EXPECT_EQ(1800000000u, job.expires);
  EXPECT_EQ(FLEET_ACK_ALL, job.flags & FLEET_F_ACK_MASK);
  EXPECT_STREQ("nl-ut", job.target);
  EXPECT_STREQ("set flood.max 48", job.script);
  EXPECT_EQ(0, memcmp(job.key_id, pub.data(), 4));
  uint8_t msg[256];
  size_t ml = fleet::buildSignedMessage(msg, sizeof(msg), cid.data(), blob.data(), job.body_len);
  ASSERT_GT(ml, 0u);
  EXPECT_EQ(1, ed25519_verify(job.sig, msg, ml, pub.data()));
  msg[ml - 1] ^= 1;
  EXPECT_EQ(0, ed25519_verify(job.sig, msg, ml, pub.data()));
}

// Ack tag key: the node's ECDH (its identity key x the signer's public key, as
// LocalIdentity::calcSharedSecret does) equals what tools/dmc_fleet.py computes
// from the admin seed and the node's public key.
TEST(FleetParse, AckSecretInterop) {
  uint8_t admin_seed[32], node_seed[32];
  for (int i = 0; i < 32; i++) { admin_seed[i] = (uint8_t)i; node_seed[i] = 0x42; }
  uint8_t admin_pub[32], admin_prv[64], node_pub[32], node_prv[64];
  ed25519_create_keypair(admin_pub, admin_prv, admin_seed);
  ed25519_create_keypair(node_pub, node_prv, node_seed);
  EXPECT_EQ(unhex("2152f8d19b791d24453242e15f2eab6cb7cffa7b6a5ed30097960e069881db12"),
            std::vector<uint8_t>(node_pub, node_pub + 32));
  uint8_t shared[32];
  ed25519_key_exchange(shared, admin_pub, node_prv);
  EXPECT_EQ(unhex("005c4490a853cc383682657a8e0ec5ff4a07806795e5e737470331cbe637af0a"),
            std::vector<uint8_t>(shared, shared + 32));
}

// ---------------------------------------------------------------------------
// targeting

TEST(FleetTarget, Selectors) {
  uint8_t pub[32] = { 0xA1, 0xB2, 0xC3 };
  const char* tags = "nl-ut,solar";
  EXPECT_TRUE(fleet::targetMatches("*", tags, pub, 32));
  EXPECT_TRUE(fleet::targetMatches("nl-gld nl-ut", tags, pub, 32));
  EXPECT_FALSE(fleet::targetMatches("nl-gld", tags, pub, 32));
  EXPECT_TRUE(fleet::targetMatches("+solar", tags, pub, 32));
  EXPECT_FALSE(fleet::targetMatches("+solar +test", tags, pub, 32));
  EXPECT_FALSE(fleet::targetMatches("* !solar", tags, pub, 32));
  EXPECT_TRUE(fleet::targetMatches("* !test", tags, pub, 32));
  EXPECT_TRUE(fleet::targetMatches("@a1b2", tags, pub, 32));
  EXPECT_TRUE(fleet::targetMatches("@ffff @A1B2C3", tags, pub, 32));
  EXPECT_FALSE(fleet::targetMatches("@a1", tags, pub, 32));       // too short a prefix
  EXPECT_FALSE(fleet::targetMatches("@a1b3", tags, pub, 32));
  EXPECT_FALSE(fleet::targetMatches("", tags, pub, 32));
  EXPECT_FALSE(fleet::targetMatches("   ", tags, pub, 32));
  EXPECT_FALSE(fleet::targetMatches("sol", tags, pub, 32));       // whole tags only
  EXPECT_FALSE(fleet::targetMatches("nl", "", pub, 32));
}

TEST(FleetTarget, TagValidation) {
  EXPECT_TRUE(fleet::tagsValid(""));
  EXPECT_TRUE(fleet::tagsValid("a,b-c,d.e,f_g"));
  EXPECT_FALSE(fleet::tagsValid("A"));
  EXPECT_FALSE(fleet::tagsValid("a,,b"));
  EXPECT_FALSE(fleet::tagsValid("a b"));
  EXPECT_FALSE(fleet::tagsValid("a,b,c,d,e,f,g,h,i"));
  EXPECT_FALSE(fleet::tagsValid(std::string(49, 'a').c_str()));
}

// ---------------------------------------------------------------------------
// replay window

TEST(FleetReplay, Window) {
  FleetReplay r;
  EXPECT_EQ(FleetReplay::OK, r.check(5, false));
  r.mark(5);
  EXPECT_EQ(FleetReplay::DUP, r.check(5, false));
  EXPECT_EQ(FleetReplay::OK, r.check(3, false));     // never ran, inside window
  EXPECT_EQ(FleetReplay::ORDER, r.check(3, true));
  r.mark(3);
  EXPECT_EQ(FleetReplay::DUP, r.check(3, false));
  r.mark(70);
  EXPECT_EQ(FleetReplay::STALE, r.check(5, false));  // 65 behind
  EXPECT_EQ(FleetReplay::OK, r.check(7, false));     // 63 behind, still in window
  EXPECT_EQ(FleetReplay::DUP, r.check(70, false));
  r.mark(1000);
  EXPECT_EQ(FleetReplay::STALE, r.check(70, false));
  EXPECT_EQ(1000u, r.high);
  EXPECT_EQ(1u, r.bits);
}

// ---------------------------------------------------------------------------
// classification

TEST(FleetLevels, Classification) {
  EXPECT_EQ(FLEET_LVL_READ, fleet::commandLevel("get flood.max"));
  EXPECT_EQ(FLEET_LVL_READ, fleet::commandLevel("ver"));
  EXPECT_EQ(FLEET_LVL_READ, fleet::commandLevel("filter stats"));
  EXPECT_EQ(FLEET_LVL_READ, fleet::commandLevel("fleet stats"));
  EXPECT_EQ(FLEET_LVL_CONFIG, fleet::commandLevel("set flood.max 48"));
  EXPECT_EQ(FLEET_LVL_CONFIG, fleet::commandLevel("filter rate 5 10 60"));
  EXPECT_EQ(FLEET_LVL_CONFIG, fleet::commandLevel("fleet tags a,b"));
  EXPECT_EQ(FLEET_LVL_ADMIN, fleet::commandLevel("reboot"));
  EXPECT_EQ(FLEET_LVL_ADMIN, fleet::commandLevel("set freq 869.6"));
  EXPECT_EQ(FLEET_LVL_ADMIN, fleet::commandLevel("set bridge.enabled on"));
  EXPECT_EQ(FLEET_LVL_ADMIN, fleet::commandLevel("someday new command"));   // fail closed
  EXPECT_EQ(FLEET_LVL_KEYS, fleet::commandLevel("fleet key del 0"));
  EXPECT_EQ(FLEET_LVL_KEYS, fleet::commandLevel("fleet off"));
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("password x"));
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("set prv.key 00"));
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("set guest.password x"));
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("erase"));
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("region load"));
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("fleet channel #x"));
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("fleet maxlevel keys"));
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("ab|password x"));    // CLI prefix trick
  EXPECT_EQ(FLEET_LVL_NEVER, fleet::commandLevel("  password x"));
  EXPECT_TRUE(fleet::isTerminalCommand("reboot"));
  EXPECT_TRUE(fleet::isTerminalCommand("start ota"));
  EXPECT_FALSE(fleet::isTerminalCommand("rebooter"));
}

// ---------------------------------------------------------------------------
// end to end through Fleet

TEST_F(FleetTest, RunsSignedJobOnceDeferred) {
  auto b = makeJob(admin, 1, "nl-ut", "set flood.max 48;get flood.max");
  deliver(b);
  EXPECT_TRUE(host.executed.empty());        // nothing runs in the receive path
  run();
  ASSERT_EQ(2u, host.executed.size());
  EXPECT_EQ("set flood.max 48", host.executed[0]);
  EXPECT_EQ("get flood.max", host.executed[1]);
  EXPECT_EQ(1u, fleet.stats().run);
  EXPECT_GE(host.replay_saves, 1);

  deliver(b);   // re-send: ignored
  run();
  EXPECT_EQ(2u, host.executed.size());
  EXPECT_EQ(1u, fleet.stats().dup);
}

TEST_F(FleetTest, OneCommandPerLoopPass) {
  deliver(makeJob(admin, 1, "*", "ver;board;clock"));
  fleet.loop(NOW, ++ms);
  EXPECT_EQ(1u, host.executed.size());
  fleet.loop(NOW, ++ms);
  EXPECT_EQ(2u, host.executed.size());
}

TEST_F(FleetTest, BadSignatureRejected) {
  auto b = makeJob(admin, 1, "*", "ver");
  b[b.size() - 1] ^= 1;
  deliver(b);
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(1u, fleet.stats().bad_sig);
}

TEST_F(FleetTest, TamperedScriptRejected) {
  auto b = makeJob(admin, 1, "*", "set flood.max 48");
  b[b.size() - 65] = '9';
  deliver(b);
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(1u, fleet.stats().bad_sig);
}

TEST_F(FleetTest, WrongChannelOrDomainRejected) {
  uint8_t other[FLEET_CHAN_ID_LEN] = { 9, 9, 9, 9, 9, 9, 9, 9 };
  deliver(makeJob(admin, 1, "*", "ver", 0, 0, 0, other));
  deliver(makeJob(admin, 2, "*", "ver", 0, 0, 0, nullptr, "DMCFLEET2"));
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(2u, fleet.stats().bad_sig);
}

TEST_F(FleetTest, UnknownKeyIgnoredWithoutVerify) {
  deliver(makeJob(stranger, 1, "*", "ver"));
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(1u, fleet.stats().bad);
  EXPECT_EQ(0u, fleet.stats().bad_sig);
}

TEST_F(FleetTest, UntargetedIgnored) {
  deliver(makeJob(admin, 1, "nl-gld", "ver"));
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(1u, fleet.stats().untargeted);
}

TEST_F(FleetTest, OffMeansDeaf) {
  cli("fleet off");
  deliver(makeJob(admin, 1, "*", "ver"));
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(0u, fleet.stats().rx);
}

TEST_F(FleetTest, LevelDeniesWholeJob) {
  cli("fleet maxlevel config");
  deliver(makeJob(admin, 1, "*", "set flood.max 48;reboot", FLEET_ACK_ERRORS));
  run();
  EXPECT_TRUE(host.executed.empty());        // no partial execution
  EXPECT_EQ(1u, fleet.stats().denied);
  ASSERT_EQ(1u, host.acks.size());
  EXPECT_EQ(0u, host.acks[0].line.find("#1 deny a0a1a2 abababab"));
}

TEST_F(FleetTest, NeverCommandsDeniedEvenForKeysLevel) {
  deliver(makeJob(recovery, 1, "*", "password hunter2"));
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(1u, fleet.stats().denied);
}

static std::string b64(const uint8_t* p, size_t n) {
  static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  uint32_t acc = 0; int bits = 0;
  for (size_t i = 0; i < n; i++) {
    acc = (acc << 8) | p[i]; bits += 8;
    while (bits >= 6) { bits -= 6; out += A[(acc >> bits) & 63]; }
  }
  if (bits) out += A[(acc << (6 - bits)) & 63];
  return out;
}

TEST(FleetParse, Base64Keys) {
  Keys k(9);
  uint8_t out[32];
  std::string e = b64(k.pub, 32);
  ASSERT_EQ(43u, e.size());
  ASSERT_TRUE(fleet::fromBase64(out, 32, e.c_str()));
  EXPECT_EQ(0, memcmp(out, k.pub, 32));
  EXPECT_TRUE(fleet::fromBase64(out, 32, (e + "=").c_str()));
  EXPECT_FALSE(fleet::fromBase64(out, 32, e.substr(1).c_str()));
  EXPECT_FALSE(fleet::fromBase64(out, 32, ("!" + e.substr(1)).c_str()));
}

TEST_F(FleetTest, RecoveryKeyRotatesOperationalKey) {
  Keys fresh(0x44);
  std::string script = "fleet key set 0 " + b64(fresh.pub, 32) + " admin";
  ASSERT_LE(script.size() + 1, (size_t)FLEET_TEXT_MAX);   // fits one job with target "*"
  deliver(makeJob(recovery, 1, "*", script.c_str()));
  run();
  ASSERT_EQ(1u, host.executed.size());
  // running it through the CLI (as MyMesh does) installs the key
  EXPECT_EQ(0u, cli(host.executed[0]).find("OK"));
  EXPECT_EQ(0, memcmp(fleet.prefs().slots[0].pub, fresh.pub, 32));
  // the operational key cannot rotate keys
  deliver(makeJob(fresh, 1, "*", script.c_str()));
  run();
  EXPECT_EQ(1u, host.executed.size());
  EXPECT_EQ(1u, fleet.stats().denied);
}

TEST_F(FleetTest, ExpiredRejectedOnlyWithPlausibleClock) {
  deliver(makeJob(admin, 1, "*", "ver", FLEET_ACK_ERRORS, NOW - 10));
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(1u, fleet.stats().expired);

  // unset clock (1970-ish): expiry can't be judged, counter window still applies
  deliver(makeJob(admin, 2, "*", "ver", 0, NOW - 10), nullptr, 0, 5000);
  run(20, 5000);
  EXPECT_EQ(1u, host.executed.size());
}

TEST_F(FleetTest, ScheduledJobWaitsForRunAt) {
  deliver(makeJob(admin, 1, "*", "set flood.max 40", 0, 0, NOW + 60));
  run(5, NOW);
  EXPECT_TRUE(host.executed.empty());
  run(5, NOW + 61);
  EXPECT_EQ(1u, host.executed.size());
}

TEST_F(FleetTest, ScheduledJobNeedsClock) {
  deliver(makeJob(admin, 1, "*", "ver", FLEET_ACK_ERRORS, 0, NOW + 60), nullptr, 0, 5000);
  run(5, 5000);
  EXPECT_TRUE(host.executed.empty());
  ASSERT_EQ(1u, host.acks.size());
  EXPECT_NE(std::string::npos, host.acks[0].line.find(" noclock "));
}

TEST_F(FleetTest, StrictRejectsOutOfOrder) {
  deliver(makeJob(admin, 5, "*", "ver"));
  run();
  deliver(makeJob(admin, 4, "*", "board", FLEET_F_STRICT));
  run();
  EXPECT_EQ(1u, host.executed.size());
  deliver(makeJob(admin, 3, "*", "board"));   // not strict: older-but-unseen runs
  run();
  EXPECT_EQ(2u, host.executed.size());
}

TEST_F(FleetTest, AckAllGoesBackAlongReversedPath) {
  uint8_t path[3] = { 0x10, 0x20, 0x30 };   // flood path: first forwarder first
  deliver(makeJob(admin, 7, "*", "get name", FLEET_ACK_ALL), path, 3);
  run(100);   // 2 s per hop before the ack goes
  ASSERT_EQ(1u, host.acks.size());
  EXPECT_EQ("#7 ok a0a1a2 abababab OK get name", host.acks[0].line);
  ASSERT_EQ(3u, host.acks[0].path.size());
  EXPECT_EQ(0x30, host.acks[0].path[0]);   // last forwarder is our next hop
  EXPECT_EQ(0x10, host.acks[0].path[2]);
  EXPECT_EQ(3, host.acks[0].path_len);
}

TEST_F(FleetTest, ReversesMultiBytePathHashes) {
  uint8_t path[4] = { 0x10, 0x11, 0x20, 0x21 };   // 2-byte hashes, 2 hops
  uint8_t enc = (1 << 6) | 2;
  deliver(makeJob(admin, 7, "*", "ver", FLEET_ACK_ALL), path, enc);
  run(400);   // per-hop ack delay
  ASSERT_EQ(1u, host.acks.size());
  std::vector<uint8_t> want = { 0x20, 0x21, 0x10, 0x11 };
  EXPECT_EQ(want, host.acks[0].path);
}

TEST_F(FleetTest, AckErrorsOnlyOnFailure) {
  host.fail_cmd = "set nope 1";
  deliver(makeJob(admin, 1, "*", "ver", FLEET_ACK_ERRORS));
  run();
  EXPECT_TRUE(host.acks.empty());
  deliver(makeJob(admin, 2, "*", "ver;set nope 1", FLEET_ACK_ERRORS));
  run();
  ASSERT_EQ(1u, host.acks.size());
  EXPECT_EQ("#2 err a0a1a2 abababab Error: nope", host.acks[0].line);
  EXPECT_EQ(1u, fleet.stats().failed);
}

TEST_F(FleetTest, AckDoneOnResend) {
  deliver(makeJob(admin, 1, "*", "ver"));
  run();
  deliver(makeJob(admin, 1, "*", "ver", FLEET_F_ACK_DONE));
  run();
  EXPECT_EQ(1u, host.executed.size());
  ASSERT_EQ(1u, host.acks.size());
  EXPECT_EQ("#1 done a0a1a2 abababab", host.acks[0].line);
}

TEST_F(FleetTest, AckSuppressedWhileGated) {
  host.ack_allowed = false;
  deliver(makeJob(admin, 1, "*", "ver", FLEET_ACK_ALL));
  run();
  EXPECT_EQ(1u, host.executed.size());   // job still runs
  EXPECT_TRUE(host.acks.empty());
  EXPECT_EQ(1u, fleet.stats().ack_suppressed);
}

TEST_F(FleetTest, AckIsTruncated) {
  std::string longcmd = "get " + std::string(70, 'x');
  deliver(makeJob(admin, 1, "*", longcmd.c_str(), FLEET_ACK_ALL));
  run();
  ASSERT_EQ(1u, host.acks.size());
  EXPECT_LE(host.acks[0].line.size(), (size_t)FLEET_ACK_MAX);
}

TEST_F(FleetTest, TerminalCommandRunsAfterAck) {
  deliver(makeJob(admin, 1, "*", "set flood.max 48;reboot", FLEET_ACK_ALL));
  run(3);
  EXPECT_EQ(1u, host.executed.size());
  EXPECT_EQ(1u, fleet.stats().run);       // recorded before the reboot
  run(10);
  ASSERT_EQ(1u, host.acks.size());
  EXPECT_EQ(1u, host.executed.size());    // still waiting after the ack
  run(60);
  ASSERT_EQ(2u, host.executed.size());
  EXPECT_EQ("reboot", host.executed[1]);
}

TEST_F(FleetTest, TerminalMustBeLast) {
  deliver(makeJob(admin, 1, "*", "reboot;ver"));
  run();
  EXPECT_TRUE(host.executed.empty());
  EXPECT_EQ(1u, fleet.stats().denied);
}

TEST_F(FleetTest, BusyWhileRunning) {
  deliver(makeJob(admin, 1, "*", "ver;ver;ver", FLEET_ACK_ERRORS));
  deliver(makeJob(admin, 2, "*", "board", FLEET_ACK_ERRORS));
  run();
  EXPECT_EQ(1u, fleet.stats().busy);
  EXPECT_EQ(3u, host.executed.size());
  deliver(makeJob(admin, 2, "*", "board"));   // re-send catches it: not marked done
  run();
  EXPECT_EQ(4u, host.executed.size());
}

TEST_F(FleetTest, VerifyBudget) {
  for (uint32_t c = 1; c <= FLEET_VERIFY_PER_MIN + 2; c++) {
    auto b = makeJob(admin, c, "*", "ver");
    b[b.size() - 1] ^= 1;   // bad sig: costs a verify, never queues
    deliver(b);
  }
  EXPECT_EQ((uint32_t)FLEET_VERIFY_PER_MIN, fleet.stats().bad_sig);
  EXPECT_EQ(2u, fleet.stats().rl_verify);
  ms += 61000;
  auto b = makeJob(admin, 99, "*", "ver");
  deliver(b);
  run();
  EXPECT_EQ(1u, host.executed.size());
}

TEST_F(FleetTest, ExecRateLimit) {
  for (uint32_t c = 1; c <= FLEET_EXEC_PER_HOUR + 1; c++) {
    deliver(makeJob(admin, c, "*", "ver"));
    run(3);
    ms += 11000;   // keep inside the verify budget
  }
  EXPECT_EQ((size_t)FLEET_EXEC_PER_HOUR, host.executed.size());
  EXPECT_EQ(1u, fleet.stats().rl_exec);
}

TEST_F(FleetTest, ReplacingKeyResetsItsReplayState) {
  deliver(makeJob(admin, 1, "*", "ver"));
  run();
  EXPECT_EQ(1u, fleet.replay()[0].high);
  Keys fresh(0x55);
  cli(std::string("fleet key set 0 ") + hex(fresh.pub, 32) + " admin");
  EXPECT_EQ(0u, fleet.replay()[0].high);
  deliver(makeJob(admin, 2, "*", "ver"));   // old key no longer pinned
  run();
  EXPECT_EQ(1u, host.executed.size());
  deliver(makeJob(fresh, 1, "*", "ver"));
  run();
  EXPECT_EQ(2u, host.executed.size());
}

TEST_F(FleetTest, CliValidation) {
  EXPECT_EQ(0u, cli("fleet tags BAD").find("Error"));
  EXPECT_EQ(0u, cli("fleet key set 2 00 admin").find("Error"));
  EXPECT_EQ(0u, cli("fleet key set 0 abcd admin").find("Error"));
  EXPECT_EQ(0u, cli("fleet maxlevel never").find("Error"));
  EXPECT_EQ(0u, cli("fleet channel xyz").find("Error"));
  EXPECT_EQ(0u, cli("fleet").find("fleet on ch:set keys:2 tags:nl-ut,solar max:keys"));
  EXPECT_EQ(0u, cli("fleet key").find("0:"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
