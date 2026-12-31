#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

// The larger sender and text rule lists: how many rules and how long, reading
// them back in pages, where they are stored, an update from and a return to
// older firmware, a damaged file, and the work limit on one message.
#include "../../examples/simple_repeater/Filter.h"

// src/Identity.cpp needs the ed25519 library, which the native env does not
// build. ClientACL only needs the default constructor.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }

namespace {

const char* const SENDERS = "/filter_senders";
const char* const TEXTS = "/filter_texts";

class FixedClock : public mesh::RTCClock {
  uint32_t _now = 1700000000;
public:
  uint32_t getCurrentTime() override { return _now; }
  void setCurrentTime(uint32_t time) override { _now = time; }
};

// A flood GRP_TXT "<sender>: <text>" on Public.
mesh::Packet publicText(const std::string& body) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_GRP_TXT << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memset(p.payload, 0, sizeof(p.payload));
  uint8_t plain[180] = { 0x00, 0xF1, 0x53, 0x65, 0x00 };
  memcpy(plain + 5, body.data(), body.size());
  p.payload[0] = PUBLIC_CHANNEL_HASH;
  p.payload_len = PATH_HASH_SIZE + mesh::Utils::encryptThenMAC(PUBLIC_CHANNEL_SECRET, &p.payload[PATH_HASH_SIZE], plain,
                                                               (int)(5 + body.size()));
  p._snr = 40;
  return p;
}

std::string numbered(const char* stem, int i, size_t len = 0) {
  char n[8];
  snprintf(n, sizeof(n), "%02d", i);
  std::string s = std::string(stem) + n;
  if (s.size() < len) s += std::string(len - s.size(), 'x');
  return s;
}

struct RuleLimitsTest : ::testing::Test {
  ClientACL acl;
  FixedClock clock;
  FsMock fs{true};
  Filter filter{acl, clock};

  void SetUp() override {
    ASSERT_TRUE(filter.load(&fs));
    run("filter on");
    run("filter rate 5 0 60");   // no rate limit on group text
  }

  std::string runOn(Filter& f, const std::string& cmd) {
    char buf[160];
    char reply[FILTER_REPLY_SIZE + 1];
    memset(reply, 0x7E, sizeof(reply));
    reply[0] = '\0';
    strncpy(buf, cmd.c_str(), sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    f.handleCommand(&fs, buf, reply);
    EXPECT_EQ(0x7E, reply[FILTER_REPLY_SIZE]) << "wrote past the reply buffer: " << cmd;
    return reply;
  }
  std::string run(const std::string& cmd) { return runOn(filter, cmd); }

  bool relaysOn(Filter& f, const std::string& body) {
    mesh::Packet p = publicText(body);
    return f.allowPacketForward(&p);
  }
  bool relays(const std::string& body) { return relaysOn(filter, body); }

  // Every entry of a list read with `<cmd> 1`, `<cmd> <more>`, ...
  std::vector<std::string> pages(Filter& f, const std::string& cmd, const std::string& sep, int* replies = nullptr) {
    std::vector<std::string> out;
    std::string from = "1";
    for (int i = 0; i < 100; i++) {
      std::string r = runOn(f, cmd + " " + from);
      if (replies != nullptr) *replies = i + 1;
      from.clear();
      size_t at = 0;
      while (at <= r.size()) {
        size_t end = r.find(sep, at);
        if (end == std::string::npos) end = r.size();
        std::string item = r.substr(at, end - at);
        at = end + sep.size();
        if (item.rfind("more: ", 0) == 0) from = item.substr(6);
        else out.push_back(item);
      }
      if (from.empty()) return out;
    }
    ADD_FAILURE() << "the pages never end";
    return out;
  }

  // What firmware from before the larger lists leaves in /filter_prefs after a save.
  void saveAsOlderFirmware(const FilterPrefs& p) {
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(&p);
    fs.raw(FILTER_PREFS_FILE).assign(raw, raw + OLD_SIZE);
  }
  FilterPrefs prefsFile() {
    FilterPrefs p;
    std::vector<uint8_t>& raw = fs.raw(FILTER_PREFS_FILE);
    memcpy(&p, raw.data(), std::min(raw.size(), sizeof(p)));
    return p;
  }
  static const size_t OLD_SIZE = 3756;   // up to and with `filter forged dm`
};

}  // namespace

// ---- how many and how long ------------------------------------------------------

TEST_F(RuleLimitsTest, SixtyFourOfEach) {
  for (int i = 0; i < 64; i++) {
    ASSERT_EQ("> Filter: text " + numbered("t", i) + " added", run("filter text add " + numbered("t", i)));
    ASSERT_EQ("> Filter: sender " + numbered("s", i) + " added", run("filter sender add " + numbered("s", i)));
  }
  EXPECT_EQ("Failed", run("filter text add more"));
  EXPECT_EQ("Failed", run("filter sender add more"));
  EXPECT_FALSE(relays("Ann: say t63"));
  EXPECT_FALSE(relays("s63: hi"));
  EXPECT_TRUE(relays("Ann: hi"));
}

TEST_F(RuleLimitsTest, LongestPatterns) {
  std::string sender(48, 'n'), text(64, 't');
  EXPECT_EQ("> Filter: sender " + sender + " added", run("filter sender add " + sender + " 65535 99"));
  EXPECT_EQ("> Filter: text " + text + " added", run("filter text add " + text));
  EXPECT_EQ("> Filter: error <pattern> max 48 chars", run("filter sender add " + sender + "n"));
  EXPECT_EQ("> Filter: error <pattern> max 64 chars", run("filter text add " + text + "t"));
  EXPECT_FALSE(relays("Ann: " + text));
  EXPECT_TRUE(relays("Ann: " + text.substr(1)));
  EXPECT_EQ("> Filter: text " + text + " removed", run("filter text remove " + text));
  EXPECT_TRUE(relays("Ann: " + text));
}

// The exceptions are kept in /filter_prefs and stay as they were.
TEST_F(RuleLimitsTest, AllowKeepsItsOwnLimit) {
  EXPECT_EQ("> Filter: error <sender> max 15 chars", run("filter allow add " + std::string(16, 'a')));
  EXPECT_EQ("> Filter: allow " + std::string(15, 'a') + " on any added", run("filter allow add " + std::string(15, 'a')));
}

TEST_F(RuleLimitsTest, RulesCommandGivesUseAndLimits) {
  EXPECT_EQ("> Rules: sender 0/64 max 48, text 0/64 max 64, cut short 0", run("filter rules"));
  run("filter sender add Bob");
  run("filter text add a");
  run("filter text add b");
  EXPECT_EQ("> Rules: sender 1/64 max 48, text 2/64 max 64, cut short 0", run("filter rules"));
}

TEST_F(RuleLimitsTest, ClearEmptiesOneList) {
  run("filter sender add Bob");
  for (int i = 0; i < 20; i++) run("filter text add " + numbered("t", i));
  EXPECT_FALSE(relays("Ann: t00"));
  EXPECT_EQ("> Filter: text rules cleared", run("filter text clear"));
  EXPECT_EQ("None", run("filter text list"));
  EXPECT_EQ("Bob block", run("filter sender list"));
  EXPECT_TRUE(relays("Ann: t00"));
  run("filter text add t00");
  EXPECT_EQ("t00: 0", run("filter stats text")) << "a new rule starts at zero";

  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ("t00 block", runOn(after, "filter text list"));
}

// ---- pages ------------------------------------------------------------------------

// Existing tools read `list` without a number: the same reply as before, ending in `..`.
TEST_F(RuleLimitsTest, ListWithoutANumberReadsAsBefore) {
  run("filter text add ab");
  run("filter text add cd 60 50");
  EXPECT_EQ("ab block,cd throttle 60s 50%", run("filter text list"));
  for (int i = 0; i < 40; i++) run("filter text add " + numbered("t", i));
  std::string r = run("filter text list");
  EXPECT_EQ("..", r.substr(r.size() - 2));
  EXPECT_EQ(std::string::npos, r.find("more:"));
}

TEST_F(RuleLimitsTest, PagesGiveEveryRuleOnceAndInOrder) {
  std::vector<std::string> want, want_stats;
  for (int i = 0; i < 64; i++) {
    std::string p = numbered("t", i, i % 3 == 0 ? 64 : 10);
    run("filter text add " + p + (i % 2 ? " 65535 99" : ""));
    want.push_back(p + (i % 2 ? " throttle 65535s 99%" : " block"));
    want_stats.push_back(p + ": 0");
  }
  EXPECT_EQ(want, pages(filter, "filter text list", ","));
  EXPECT_EQ(want_stats, pages(filter, "filter stats text", ", "));
}

TEST_F(RuleLimitsTest, PagesSkipEmptySlots) {
  for (int i = 0; i < 30; i++) run("filter sender add " + numbered("name", i, 40));
  for (int i = 0; i < 30; i += 2) run("filter sender remove " + numbered("name", i, 40));
  std::vector<std::string> got = pages(filter, "filter sender list", ",");
  ASSERT_EQ(15u, got.size());
  EXPECT_EQ(numbered("name", 29, 40) + " block", got.back());
}

TEST_F(RuleLimitsTest, PagesPastTheEndAndOfAnEmptyList) {
  EXPECT_EQ("None", run("filter text list 1"));
  run("filter text add ab");
  EXPECT_EQ("ab block", run("filter text list 1"));
  EXPECT_EQ("ab block", run("filter text list 0"));
  EXPECT_EQ("None", run("filter text list 2"));
  EXPECT_EQ("ab block", run("filter text list x"));
}

// ---- storage ------------------------------------------------------------------------

TEST_F(RuleLimitsTest, AllRulesSurviveAReboot) {
  for (int i = 0; i < 64; i++) {
    run("filter text add " + numbered("t", i, 64) + " 65535 99");
    run("filter sender add " + numbered("s", i, 48));
  }
  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ(pages(filter, "filter text list", ","), pages(after, "filter text list", ","));
  EXPECT_EQ(pages(filter, "filter sender list", ","), pages(after, "filter sender list", ","));
  EXPECT_EQ(64u, pages(after, "filter text list", ",").size());
}

// Up to 8 short rules are kept where they always were: nothing changes for a
// repeater that has no more than that, also not when it goes back to older firmware.
TEST_F(RuleLimitsTest, AShortListNeedsNoFileOfItsOwn) {
  for (int i = 0; i < 8; i++) run("filter text add " + numbered("t", i, 23));
  EXPECT_FALSE(fs.exists(TEXTS));
  FilterPrefs p = prefsFile();
  EXPECT_EQ(numbered("t", 7, 23), p.text_rules[7].text);

  run("filter text add ninth");
  EXPECT_TRUE(fs.exists(TEXTS));
  EXPECT_FALSE(fs.exists(SENDERS));
  run("filter text remove ninth");
  EXPECT_FALSE(fs.exists(TEXTS)) << "back to a short list";

  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ(8u, pages(after, "filter text list", ",").size());
}

TEST_F(RuleLimitsTest, SettingsOfOlderFirmwareAreTakenOver) {
  FilterPrefs p;
  p.filter_enabled = 1;
  strcpy(p.sender_rules[2].name, "Bot*");
  p.sender_rules[2].secs = 60;
  p.sender_rules[2].prob = 50;
  strcpy(p.text_rules[7].text, "twenty-three-characters");
  p.text_rules[7].prob = 100;
  p.forged_dm = 1;
  saveAsOlderFirmware(p);

  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ("Bot* throttle 60s 50%", runOn(after, "filter sender list"));
  EXPECT_EQ("twenty-three-characters block", runOn(after, "filter text list"));
  EXPECT_EQ("> Filter: forged dm on", runOn(after, "filter forged dm"));
}

// Older firmware reads /filter_prefs only: the first 8 rules that fit its fields.
// Never a clipped one, which would match far more than it should.
TEST_F(RuleLimitsTest, OlderFirmwareFindsTheRulesItCanHold) {
  run("filter text add " + std::string(24, 'L'));
  for (int i = 0; i < 12; i++) run("filter text add " + numbered("t", i));
  run("filter sender add " + std::string(16, 'S'));
  run("filter sender add Bob 30 40");
  FilterPrefs p = prefsFile();
  for (int i = 0; i < 8; i++) EXPECT_EQ(numbered("t", i), p.text_rules[i].text);
  EXPECT_STREQ("Bob", p.sender_rules[0].name);
  EXPECT_EQ(30, p.sender_rules[0].secs);
  EXPECT_EQ(40, p.sender_rules[0].prob);
  EXPECT_STREQ("", p.sender_rules[1].name);
}

// A short trip back to older firmware that saves something there: what it changed
// in the rules it knew counts, and the rules it did not know are kept.
TEST_F(RuleLimitsTest, ChangesMadeByOlderFirmwareAreMerged) {
  std::string longer(40, 'L');
  run("filter text add " + longer);
  for (int i = 0; i < 10; i++) run("filter text add " + numbered("t", i));   // t00-t07 fit the old fields
  FilterPrefs p = prefsFile();
  memset(&p.text_rules[1], 0, sizeof(p.text_rules[1]));   // t01 removed there
  strcpy(p.text_rules[1].text, "new");                    // another in its place
  p.text_rules[1].prob = 100;
  p.text_rules[2].secs = 90;                              // t02 throttled
  saveAsOlderFirmware(p);

  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  std::vector<std::string> want = { longer + " block", "t00 block", "new block", "t02 throttle 90s", "t03 block",
                                    "t04 block", "t05 block", "t06 block", "t07 block", "t08 block", "t09 block" };
  EXPECT_EQ(want, pages(after, "filter text list", ","));

  // any save then writes both files again, and they agree
  runOn(after, "filter snr off");
  Filter again(acl, clock);
  ASSERT_TRUE(again.load(&fs));
  EXPECT_EQ(want, pages(again, "filter text list", ","));
}

TEST_F(RuleLimitsTest, ADamagedFileFallsBackToTheRulesInThePrefs) {
  for (int i = 0; i < 20; i++) run("filter text add " + numbered("t", i));
  const std::vector<uint8_t> good = fs.raw(TEXTS);

  // any byte changed, a file cut short, a longer one, an empty one
  std::vector<std::vector<uint8_t>> bad;
  for (size_t i = 0; i < good.size(); i++) {
    bad.push_back(good);
    bad.back()[i] ^= 0x10;
  }
  bad.push_back(std::vector<uint8_t>(good.begin(), good.end() - 1));
  bad.push_back(std::vector<uint8_t>(good.begin(), good.begin() + 3));
  bad.push_back(std::vector<uint8_t>(5000, 0xFF));
  bad.push_back(std::vector<uint8_t>());
  for (size_t b = 0; b < bad.size(); b++) {
    fs.raw(TEXTS) = bad[b];
    Filter after(acl, clock);
    ASSERT_TRUE(after.load(&fs));
    std::vector<std::string> got = pages(after, "filter text list", ",");
    ASSERT_EQ(8u, got.size()) << b;
    EXPECT_EQ("t07 block", got.back()) << b;
  }
}

TEST_F(RuleLimitsTest, AMissingFileFallsBackToTheRulesInThePrefs) {
  for (int i = 0; i < 20; i++) run("filter text add " + numbered("t", i));
  fs.remove(TEXTS);
  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ(8u, pages(after, "filter text list", ",").size());
}

// The new list is written beside the old one, which goes only when the new one is
// complete. So whatever is on flash when the power fails, one whole list is there.
TEST_F(RuleLimitsTest, APowerCutWhileSavingKeepsOneWholeList) {
  for (int i = 0; i < 20; i++) run("filter text add " + numbered("t", i));
  const std::vector<uint8_t> before = fs.raw(TEXTS), prefs = fs.raw(FILTER_PREFS_FILE);
  run("filter text add last");
  const std::vector<uint8_t> now = fs.raw(TEXTS);
  const std::string tmp = std::string(TEXTS) + ".new";
  ASSERT_FALSE(fs.exists(tmp.c_str()));
  ASSERT_EQ(prefs, fs.raw(FILTER_PREFS_FILE));

  auto rules = [&]() {
    Filter after(acl, clock);
    EXPECT_TRUE(after.load(&fs));
    return pages(after, "filter text list", ",").size();
  };
  // while the new file is written
  fs.raw(TEXTS) = before;
  fs.raw(tmp.c_str()) = std::vector<uint8_t>(now.begin(), now.begin() + now.size() / 2);
  EXPECT_EQ(20u, rules());
  // written, the old one still there
  fs.raw(TEXTS) = before;
  fs.raw(tmp.c_str()) = now;
  EXPECT_EQ(20u, rules());
  // the old one gone, the new one not renamed yet
  fs.remove(TEXTS);
  fs.raw(tmp.c_str()) = now;
  EXPECT_EQ(21u, rules());
}

// Rules 9 and up do not rewrite the 3.7 KB of /filter_prefs, nor the other list.
TEST_F(RuleLimitsTest, OnlyWhatChangedIsWritten) {
  for (int i = 0; i < 10; i++) run("filter text add " + numbered("t", i));
  for (int i = 0; i < 10; i++) run("filter sender add " + numbered("s", i));
  fs.writes.clear();
  run("filter text add another");
  EXPECT_EQ(0, fs.writes[FILTER_PREFS_FILE]);
  EXPECT_EQ(1, fs.writes[std::string(TEXTS) + ".new"]);
  EXPECT_EQ(0, fs.writes[std::string(SENDERS) + ".new"]);
  fs.writes.clear();
  run("filter snr off");
  EXPECT_EQ(1, fs.writes[FILTER_PREFS_FILE]);
  EXPECT_EQ(0, fs.writes[std::string(TEXTS) + ".new"]);
}

TEST_F(RuleLimitsTest, AFullFlashIsReportedAndChangesNothing) {
  for (int i = 0; i < 20; i++) run("filter text add " + numbered("t", i));
  const std::vector<uint8_t> before = fs.raw(TEXTS);
  fs.limitWrites(50);
  EXPECT_EQ("> Filter: error rules not saved, storage full", run("filter text add extra"));
  fs.unlimitWrites();
  EXPECT_EQ(before, fs.raw(TEXTS));
  EXPECT_FALSE(fs.exists((std::string(TEXTS) + ".new").c_str()));
  EXPECT_EQ(20u, pages(filter, "filter text list", ",").size());
  EXPECT_TRUE(relays("Ann: extra"));
  EXPECT_EQ("> Filter: text extra added", run("filter text add extra"));
}

TEST_F(RuleLimitsTest, ResetRemovesTheListsAndTheirFiles) {
  for (int i = 0; i < 20; i++) {
    run("filter text add " + numbered("t", i));
    run("filter sender add " + numbered("s", i));
  }
  run("filter reset");
  EXPECT_FALSE(fs.exists(TEXTS));
  EXPECT_FALSE(fs.exists(SENDERS));
  EXPECT_EQ("None", run("filter text list"));
  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_EQ("None", runOn(after, "filter text list"));
  EXPECT_EQ("None", runOn(after, "filter sender list"));
}

// ---- matching ------------------------------------------------------------------------

TEST_F(RuleLimitsTest, LongPatternOfPhrases) {
  EXPECT_EQ("> Filter: text goedemorgen\\sallemaal|wie\\sis\\ser\\swakker|test\\s[0-9]{1,3}$ added",
            run("filter text add goedemorgen\\sallemaal|wie\\sis\\ser\\swakker|test\\s[0-9]{1,3}$"));
  EXPECT_FALSE(relays("Ann: nou goedemorgen allemaal!"));
  EXPECT_FALSE(relays("Ann: wie is er wakker"));
  EXPECT_FALSE(relays("Ann: test 42"));
  EXPECT_TRUE(relays("Ann: test 42 en zo"));
  EXPECT_TRUE(relays("Ann: goedemorgen"));
}

// 32 alternatives against the longest text: the last one must still be tried.
TEST_F(RuleLimitsTest, ManyAlternativesAgainstALongText) {
  std::string p;
  for (int i = 0; i < 31; i++) p += std::string(1, (char)('A' + i % 26)) + "|";
  p += "z";
  run("filter text add " + p);
  EXPECT_FALSE(relays("n: " + std::string(150, 'a') + "z"));
  EXPECT_EQ("> Rules: sender 0/64 max 48, text 1/64 max 64, cut short 0", run("filter rules"));
}

// Patterns made to be slow: the message is relayed after a bounded amount of work,
// and the radio says that it gave up.
TEST_F(RuleLimitsTest, WorkOnOneMessageIsLimited) {
  for (int i = 0; i < 64; i++) {
    std::string p = "a{0,60}a{0,60}a{0,60}a{0,60}a{0,60}" + numbered("!", i);
    ASSERT_EQ("> Filter: text " + p + " added", run("filter text add " + p));
  }
  FilterRules::Budget budget;
  std::string text(150, 'a');
  int patterns = 0;
  for (int i = 0; i < 64 && budget.left > 0; i++, patterns++) {
    FilterRules::matchText(("a{0,60}a{0,60}a{0,60}a{0,60}a{0,60}" + numbered("!", i)).c_str(), text.data(), text.size(), &budget);
  }
  EXPECT_LT(patterns, 64) << "all patterns together stay within one budget";
  EXPECT_TRUE(budget.cut);

  EXPECT_TRUE(relays("Ann: " + text));
  EXPECT_EQ("> Rules: sender 0/64 max 48, text 64/64 max 64, cut short 1", run("filter rules"));
  filter.resetStats();
  EXPECT_EQ("> Rules: sender 0/64 max 48, text 64/64 max 64, cut short 0", run("filter rules"));
}

// 64 rules of ordinary phrases, some with a class or a count, are all tried.
TEST_F(RuleLimitsTest, OrdinaryRulesStayWithinTheLimit) {
  for (int i = 0; i < 64; i++) {
    std::string p = "[Gg]oede\\s" + numbered("m", i) + "|[Hh]oi\\s.{0,8}iedereen|wie\\sis\\ser|" + numbered("q", i);
    ASSERT_EQ("> Filter: text " + p + " added", run("filter text add " + p));
    ASSERT_NE("Failed", run("filter sender add [Bb]ot[0-9]{1,3}" + numbered("x", i) + "|Spam*"));
  }
  std::string text = "Vandaag de antenne op het dak gezet, bereik is nu veel beter. Hoi allemaal, wie hoort mij in Gouda en omgeving? Graag een reactie, groet ";
  EXPECT_TRUE(relays("Botje: " + text));
  EXPECT_FALSE(relays("Botje: " + text + "q63"));
  EXPECT_NE(std::string::npos, run("filter rules").find("cut short 0"));
}

// Some flash drivers report a full flash only when the file is closed, or never.
TEST_F(RuleLimitsTest, AFileThatDidNotArriveDoesNotReplaceTheGoodOne) {
  for (int i = 0; i < 12; i++) run("filter text add " + numbered("a", i));
  fs.loseWrites("/filter_texts.new");
  EXPECT_EQ("> Filter: error rules not saved, storage full", run("filter text add b"));
  fs.keepWrites();
  Filter after(acl, clock);
  ASSERT_TRUE(after.load(&fs));
  EXPECT_NE(std::string::npos, runOn(after, "filter rules").find("text 12/64"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
