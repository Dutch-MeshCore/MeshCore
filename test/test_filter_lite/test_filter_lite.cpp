#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

// The filter rules a small-flash build leaves out (FilterFeatures.h,
// DMC_FILTER_LITE on STM32). Runs in both native envs: `native` builds every
// rule, `native_filter_lite` builds the STM32 set. A compiled-out rule
//   - answers its command and stats topic with "not supported on this board";
//   - is not listed by `filter help` or its groups;
//   - keeps its bytes in /filter_prefs and has no effect on what is relayed.
#include "../../examples/simple_repeater/Filter.h"

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

namespace {

#ifdef DMC_NO_FILTER_FLOW
const bool NO_FLOW = true;
#else
const bool NO_FLOW = false;
#endif
#ifdef DMC_NO_FILTER_WHITELIST
const bool NO_WHITELIST = true;
#else
const bool NO_WHITELIST = false;
#endif
#ifdef DMC_NO_FILTER_MULTIPART
const bool NO_MULTIPART = true;
#else
const bool NO_MULTIPART = false;
#endif
#ifdef DMC_NO_FILTER_UNSCOPED
const bool NO_UNSCOPED = true;
#else
const bool NO_UNSCOPED = false;
#endif
#ifdef DMC_NO_FILTER_ADVERT_TIME
const bool NO_ADVERT_TIME = true;
#else
const bool NO_ADVERT_TIME = false;
#endif
#ifdef DMC_NO_FILTER_WATCH
const bool NO_WATCH = true;
#else
const bool NO_WATCH = false;
#endif
#ifdef DMC_NO_FILTER_ALLOW
const bool NO_ALLOW = true;
#else
const bool NO_ALLOW = false;
#endif
#ifdef DMC_NO_FILTER_AGE
const bool NO_AGE = true;
#else
const bool NO_AGE = false;
#endif
#ifdef DMC_NO_FILTER_KEY
const bool NO_KEY = true;
#else
const bool NO_KEY = false;
#endif
#ifdef DMC_NO_FILTER_FORGED
const bool NO_FORGED = true;
#else
const bool NO_FORGED = false;
#endif
#ifdef DMC_NO_FILTER_AIR
const bool NO_AIR = true;
#else
const bool NO_AIR = false;
#endif
#ifdef DMC_NO_FILTER_PATH_FIRST
const bool NO_PATH_FIRST = true;
#else
const bool NO_PATH_FIRST = false;
#endif

class FixedClock : public mesh::RTCClock {
  uint32_t _now = 1700000000;
public:
  uint32_t getCurrentTime() override { return _now; }
  void setCurrentTime(uint32_t time) override { _now = time; }
};

const char* const GROUPS[] = { "limits", "route", "channels", "content" };

// The names between the brackets of every line that starts with `prefix`.
std::vector<std::string> listed(const std::string& reply, const std::string& prefix) {
  std::vector<std::string> out;
  size_t at = 0;
  while (at < reply.size()) {
    size_t end = reply.find('\n', at);
    if (end == std::string::npos) end = reply.size();
    std::string line = reply.substr(at, end - at);
    at = end + 1;
    if (line.compare(0, prefix.size(), prefix) != 0) continue;
    size_t open = line.find('['), close = line.find(']');
    if (open == std::string::npos || close == std::string::npos) continue;
    std::string names = line.substr(open + 1, close - open - 1);
    size_t p = 0;
    while (p <= names.size()) {
      size_t bar = names.find('|', p);
      if (bar == std::string::npos) bar = names.size();
      out.push_back(names.substr(p, bar - p));
      p = bar + 1;
    }
  }
  return out;
}

std::string absent(const std::string& name) { return "> Filter: " + name + " not supported on this board"; }

struct LiteTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override { ASSERT_TRUE(filter.load(&fs)); }

  std::string run(const std::string& cmd) {
    char buf[96];
    char reply[FILTER_REPLY_SIZE] = "";
    strncpy(buf, cmd.c_str(), sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    filter.handleCommand(&fs, buf, reply);
    return reply;
  }

  // Every command and stats topic the help groups list.
  std::vector<std::string> helpNames(const char* prefix) {
    std::vector<std::string> all;
    for (const char* g : GROUPS) {
      for (const std::string& n : listed(run(std::string("filter help ") + g), prefix)) all.push_back(n);
    }
    return all;
  }
  bool inHelp(const char* prefix, const std::string& name) {
    std::vector<std::string> all = helpNames(prefix);
    return std::find(all.begin(), all.end(), name) != all.end();
  }
};

// A flood GRP_TXT on `secret`'s channel.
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

}  // namespace

TEST_F(LiteTest, CompiledOutCommandsSaySo) {
  struct { bool off; const char* cmd; const char* name; } cases[] = {
    { NO_FLOW, "filter flow", "flow" },
    { NO_FLOW, "filter flow on", "flow" },
    { NO_FLOW, "filter flow req 5 60", "flow" },
    { NO_FLOW, "filter flow sweep 3 10", "flow" },
    { NO_FLOW, "filter flow dead 3 10", "flow" },
    { NO_WHITELIST, "filter whitelist", "whitelist" },
    { NO_WHITELIST, "filter whitelist add #test", "whitelist" },
    { NO_WHITELIST, "filter whitelist limit 20", "whitelist" },
    { NO_MULTIPART, "filter multipart", "multipart" },
    { NO_MULTIPART, "filter multipart on", "multipart" },
    { NO_UNSCOPED, "filter hops unscoped", "hops unscoped" },
    { NO_UNSCOPED, "filter hops unscoped 4 2", "hops unscoped" },
    { NO_ADVERT_TIME, "filter advert time", "advert time" },
    { NO_ADVERT_TIME, "filter advert time on", "advert time" },
    { NO_WATCH, "filter watch", "watch" },
    { NO_WATCH, "filter watch add #test", "watch" },
    { NO_ALLOW, "filter allow", "allow" },
    { NO_ALLOW, "filter allow add Bob", "allow" },
    { NO_AGE, "filter age", "age" },
    { NO_AGE, "filter age 60", "age" },
    { NO_PATH_FIRST, "filter path first", "path first" },
    { NO_PATH_FIRST, "filter path first 1", "path first" },
    { NO_KEY, "filter key", "key" },
    { NO_KEY, "filter key add 0123456789ABCDEF", "key" },
    { NO_FORGED, "filter forged", "forged" },
    { NO_FORGED, "filter forged add 011e", "forged" },
    { NO_FORGED, "filter forged dm on", "forged" },
    { NO_AIR, "filter air", "air" },
    { NO_AIR, "filter air gate on", "air" },
    { NO_AIR, "filter stats air gate", "air gate" },
  };
  for (const auto& c : cases) {
    if (c.off) {
      EXPECT_EQ(absent(c.name), run(c.cmd)) << c.cmd;
    } else {
      EXPECT_EQ(std::string::npos, run(c.cmd).find("not supported")) << c.cmd;
    }
  }
}

TEST_F(LiteTest, CompiledOutStatsTopicsSaySo) {
  struct { bool off; const char* topic; } cases[] = {
    { NO_FLOW, "flow" }, { NO_WHITELIST, "whitelist" }, { NO_MULTIPART, "multipart" }, { NO_UNSCOPED, "unscoped" },
    { NO_ALLOW, "allow" }, { NO_KEY, "key" }, { NO_FORGED, "forged" },
    { NO_FLOW, "sweep" }, { NO_FLOW, "dead" }, { NO_AGE, "age" },
  };
  for (const auto& c : cases) {
    std::string reply = run(std::string("filter stats ") + c.topic);
    if (c.off) {
      EXPECT_EQ(absent(c.topic), reply) << c.topic;
    } else {
      EXPECT_EQ(std::string::npos, reply.find("not supported")) << c.topic;
    }
  }
  // the advert time check has no topic of its own: its line in `stats advert`
  EXPECT_EQ(NO_ADVERT_TIME, run("filter stats advert").find("Advert time") == std::string::npos);
}

// The Toolbox reads the help groups to see what a board can do.
TEST_F(LiteTest, HelpListsOnlyWhatIsBuilt) {
  EXPECT_EQ(!NO_FLOW, inHelp("> filter [", "flow"));
  EXPECT_EQ(!NO_FLOW, inHelp("> filter stats [", "flow"));
  EXPECT_EQ(!NO_FLOW, inHelp("> filter stats [", "sweep"));
  EXPECT_EQ(!NO_FLOW, inHelp("> filter stats [", "dead"));
  EXPECT_EQ(!NO_WHITELIST, inHelp("> filter [", "whitelist"));
  EXPECT_EQ(!NO_WHITELIST, inHelp("> filter stats [", "whitelist"));
  EXPECT_EQ(!NO_MULTIPART, inHelp("> filter [", "multipart"));
  EXPECT_EQ(!NO_MULTIPART, inHelp("> filter stats [", "multipart"));
  EXPECT_EQ(!NO_UNSCOPED, inHelp("> filter stats [", "unscoped"));
  EXPECT_EQ(!NO_WATCH, inHelp("> filter [", "watch"));
  EXPECT_EQ(!NO_ALLOW, inHelp("> filter [", "allow"));
  EXPECT_EQ(!NO_ALLOW, inHelp("> filter stats [", "allow"));
  EXPECT_EQ(!NO_AGE, inHelp("> filter [", "age"));
  EXPECT_EQ(!NO_AGE, inHelp("> filter stats [", "age"));
  EXPECT_EQ(!NO_KEY, inHelp("> filter [", "key"));
  EXPECT_EQ(!NO_KEY, inHelp("> filter stats [", "key"));
  EXPECT_EQ(!NO_FORGED, inHelp("> filter [", "forged"));
  EXPECT_EQ(!NO_FORGED, inHelp("> filter stats [", "forged"));
  EXPECT_EQ(!NO_AIR, inHelp("> filter [", "air"));
  // the core rules stay on every board
  for (const char* n : { "hops", "rate", "snr", "age", "advert", "channel", "hash", "path", "loop", "sender", "text",
                         "malformed" }) {
    EXPECT_TRUE(inHelp("> filter [", n)) << n;
  }
  for (const char* t : { "hops", "rate", "snr", "age", "advert", "channel", "hash", "path", "loop", "sender", "text",
                         "malformed" }) {
    EXPECT_TRUE(inHelp("> filter stats [", t)) << t;
  }
}

TEST_F(LiteTest, NoCommandErrorForAnythingTheOldHelpListed) {
  for (const char* n : { "flow", "whitelist", "multipart", "loop", "snr", "age", "advert", "watch", "allow" }) {
    EXPECT_NE("> Filter: command error", run(std::string("filter ") + n)) << n;
  }
}

// /filter_prefs is the raw struct: a file written by a full build keeps the
// settings of the rules a lite build leaves out, through load and save, so
// moving it back to a full build loses nothing.
TEST_F(LiteTest, PrefsOfCompiledOutRulesSurviveLoadAndSave) {
  FilterPrefs p;
  p.flow.enabled = 1;
  p.flow.rules[0].burst = 7;
  p.flow.rules[0].secs = 90;
  p.whitelist_enabled = 1;
  strcpy(p.whitelist_channels[0].name, "#test");
  Filter::getChannelHash("#test", &p.whitelist_channels[0].channel);
  p.multipart_check = 1;
  p.unscoped_hops[PAYLOAD_TYPE_ADVERT] = 2;
  p.advert_time = 1;
  p.advert_skew_mins = 30;
  strcpy(p.watch_channels[0].name, "#watched");
  Filter::getChannelHash("#watched", &p.watch_channels[0].channel);
  strcpy(p.allow_rules[0].name, "Bob");
  p.allow_rules[0].any = 1;
  p.age_mins = 60;
  p.forged.run = 4;
  p.forged.count2 = 1;
  p.forged.hash[0][0] = 0xFB;
  p.forged.hash[0][1] = 0x74;
  p.forged_dm = 1;
  p.air.gate = 1;
  p.air.limit = 7;
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  raw.assign(reinterpret_cast<const uint8_t*>(&p), reinterpret_cast<const uint8_t*>(&p) + sizeof(p));

  ASSERT_TRUE(filter.load(&fs));
  run("filter on");   // saves

  ASSERT_EQ(sizeof(FilterPrefs), fs.raw(FILTER_PREFS_FILE).size());
  FilterPrefs q;
  memcpy(&q, fs.raw(FILTER_PREFS_FILE).data(), sizeof(q));
  EXPECT_EQ(1, q.filter_enabled);
  EXPECT_EQ(0, memcmp(&p.flow, &q.flow, sizeof(p.flow)));
  EXPECT_EQ(1, q.whitelist_enabled);
  EXPECT_STREQ("#test", q.whitelist_channels[0].name);
  EXPECT_EQ(1, q.multipart_check);
  EXPECT_EQ(2, q.unscoped_hops[PAYLOAD_TYPE_ADVERT]);
  EXPECT_EQ(1, q.advert_time);
  EXPECT_EQ(30, q.advert_skew_mins);
  EXPECT_STREQ("#watched", q.watch_channels[0].name);
  EXPECT_EQ(0, memcmp(p.watch_channels[0].channel.hash, q.watch_channels[0].channel.hash, 1));
  EXPECT_STREQ("Bob", q.allow_rules[0].name);
  EXPECT_EQ(1, q.allow_rules[0].any);
  EXPECT_EQ(60, q.age_mins);
  EXPECT_EQ(0, memcmp(&p.forged, &q.forged, sizeof(p.forged)));
  EXPECT_EQ(1, q.forged_dm);
  EXPECT_EQ(1, q.air.gate);
  EXPECT_EQ(7, q.air.limit);
}

// A whitelist left on in the prefs drops nothing when the whitelist is not built.
TEST_F(LiteTest, StoredWhitelistOnlyActsWhereItIsBuilt) {
  FilterPrefs p;
  p.filter_enabled = 1;
  p.whitelist_enabled = 1;
  strcpy(p.whitelist_channels[0].name, "#test");
  std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
  raw.assign(reinterpret_cast<const uint8_t*>(&p), reinterpret_cast<const uint8_t*>(&p) + sizeof(p));
  ASSERT_TRUE(filter.load(&fs));

  mesh::Packet pub = groupText(PUBLIC_CHANNEL_HASH, PUBLIC_CHANNEL_SECRET);
  EXPECT_EQ(NO_WHITELIST, filter.allowPacketForward(&pub));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
