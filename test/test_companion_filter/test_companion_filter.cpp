#include <gtest/gtest.h>

#include <cstring>
#include <string>

// Receive-side filter of the companion firmware, plus the repeater-filter
// helpers it shares (malformed scan, rule and path-list editing, age parsing).
// Everything here is free of radio, filesystem and clock, so it runs on `native`.
#include "../../examples/companion_radio/CompanionFilter.h"

// A clock that has been set (after MessageAge::CLOCK_SET_AFTER): Sep 2026.
static const uint32_t NOW = 1790000000UL;

// Decrypted GRP_TXT plaintext: 4-byte timestamp, flags byte (txt_type << 2), body.
static int plaintext(uint8_t* buf, uint32_t ts, const char* body, uint8_t txt_type = 0) {
  memcpy(buf, &ts, 4);
  buf[4] = (uint8_t)(txt_type << 2);
  size_t n = strlen(body);
  memcpy(buf + 5, body, n);
  return (int)(5 + n);
}

static std::string cmd(CompanionFilter& f, const char* command, bool* changed = nullptr) {
  char reply[CFILTER_REPLY_SIZE];
  memset(reply, 'X', sizeof(reply));
  bool c = f.handleCommand(command, reply, NOW);
  if (changed) *changed = c;
  return std::string(reply);
}

static mesh::Packet floodPacket(uint8_t type, const uint8_t* path, uint8_t hash_size, uint8_t hash_count) {
  mesh::Packet p;
  memset(&p, 0, sizeof(p));
  p.header = (uint8_t)((type << PH_TYPE_SHIFT) | ROUTE_TYPE_FLOOD);
  p.setPathHashSizeAndCount(hash_size, hash_count);
  memcpy(p.path, path, (size_t)hash_size * hash_count);
  p.payload_len = 20;
  return p;
}

// ---- MessageContent (shared malformed scan) -------------------------------------

TEST(MessageContent, AcceptsPlainTextWithAPlausibleStamp) {
  uint8_t buf[64];
  uint8_t reason = 0xFF;
  EXPECT_TRUE(MessageContent::validate(buf, plaintext(buf, NOW, "Alice: hi"), NOW, &reason));
}

TEST(MessageContent, RejectsShortZeroStampEmptyAndBadUtf8) {
  uint8_t buf[64];
  uint8_t reason;

  EXPECT_FALSE(MessageContent::validate(buf, 5, NOW, &reason));
  EXPECT_EQ(MALFORMED_SHORT, reason);

  EXPECT_FALSE(MessageContent::validate(buf, plaintext(buf, 0, "Alice: hi"), NOW, &reason));
  EXPECT_EQ(MALFORMED_TIMESTAMP, reason);

  int len = plaintext(buf, NOW, "");
  buf[len++] = 0;   // a NUL right after the flags byte: no text at all
  EXPECT_FALSE(MessageContent::validate(buf, len, NOW, &reason));
  EXPECT_EQ(MALFORMED_EMPTY, reason);

  len = plaintext(buf, NOW, "Alice: ");
  buf[len++] = 0xC0;   // overlong lead byte
  buf[len++] = 0xAF;
  EXPECT_FALSE(MessageContent::validate(buf, len, NOW, &reason));
  EXPECT_EQ(MALFORMED_UTF8, reason);
}

TEST(MessageContent, JudgesStampsOnlyOnceTheClockIsSet) {
  uint8_t buf[64];
  uint8_t reason;
  uint32_t two_weeks = 14UL * 24UL * 3600UL;

  EXPECT_FALSE(MessageContent::validate(buf, plaintext(buf, NOW - two_weeks, "A: b"), NOW, &reason));
  EXPECT_EQ(MALFORMED_TIMESTAMP, reason);
  EXPECT_TRUE(MessageContent::validate(buf, plaintext(buf, NOW - two_weeks, "A: b"), 1000, &reason))
      << "an unset clock judges no stamp";
}

TEST(MessageContent, LeavesNonPlainTextTypesAlone) {
  uint8_t buf[64];
  uint8_t reason;
  int len = plaintext(buf, NOW, "", 1);
  buf[len++] = 0xFF;
  EXPECT_TRUE(MessageContent::validate(buf, len, NOW, &reason));
}

TEST(MessageContent, Utf8RejectsSurrogatesAndAcceptsEmoji) {
  const uint8_t surrogate[] = { 0xED, 0xA0, 0x80 };
  const uint8_t emoji[] = { 0xF0, 0x9F, 0x94, 0x8B };
  EXPECT_FALSE(MessageContent::isValidUTF8(surrogate, sizeof(surrogate)));
  EXPECT_TRUE(MessageContent::isValidUTF8(emoji, sizeof(emoji)));
}

// ---- shared list editing -------------------------------------------------------

TEST(FilterRulesEdit, AddsIntoTheFirstFreeSlotAndRejectsDuplicates) {
  SenderRule rules[FILTER_SENDER_RULES] = {};

  EXPECT_TRUE(FilterRules::addRule(rules, FILTER_SENDER_RULES, "Bot*", 0, 100));
  EXPECT_FALSE(FilterRules::addRule(rules, FILTER_SENDER_RULES, "Bot*", 0, 100));
  EXPECT_STREQ("Bot*", rules[0].name);

  EXPECT_EQ(0, FilterRules::removeRule(rules, FILTER_SENDER_RULES, "Bot*"));
  EXPECT_EQ(-1, FilterRules::removeRule(rules, FILTER_SENDER_RULES, "Bot*"));
  EXPECT_EQ('\0', rules[0].name[0]);
}

TEST(FilterRulesEdit, RejectsOverlongPatternsAndAFullList) {
  TextRule rules[FILTER_TEXT_RULES] = {};
  std::string longest(FILTER_TEXT_LEN - 1, 'x');
  std::string too_long(FILTER_TEXT_LEN, 'x');

  EXPECT_TRUE(FilterRules::addRule(rules, FILTER_TEXT_RULES, longest.c_str(), 30, 50));
  EXPECT_EQ(30, rules[0].secs);
  EXPECT_EQ(50, rules[0].prob);
  EXPECT_FALSE(FilterRules::addRule(rules, FILTER_TEXT_RULES, too_long.c_str(), 0, 100));
  EXPECT_FALSE(FilterRules::addRule(rules, FILTER_TEXT_RULES, "", 0, 100));

  for (int i = 1; i < FILTER_TEXT_RULES; i++) {
    std::string p = "p" + std::to_string(i);
    ASSERT_TRUE(FilterRules::addRule(rules, FILTER_TEXT_RULES, p.c_str(), 0, 100));
  }
  EXPECT_FALSE(FilterRules::addRule(rules, FILTER_TEXT_RULES, "one more", 0, 100));
  EXPECT_TRUE(FilterRules::anyRule(rules, FILTER_TEXT_RULES));
}

TEST(FilterPathEdit, AddRemoveReportTheCanonicalPrefix) {
  PathPrefix list[FILTER_PATH_COUNT] = {};
  char hex[2 * FILTER_PATH_MAX_LEN + 1];

  EXPECT_TRUE(FilterPath::add(list, FILTER_PATH_COUNT, "a1b2", hex));
  EXPECT_STREQ("A1B2", hex);
  EXPECT_FALSE(FilterPath::add(list, FILTER_PATH_COUNT, "A1B2", hex)) << "duplicate";
  EXPECT_STREQ("A1B2", hex) << "a duplicate still parsed, so it is not a syntax error";

  EXPECT_FALSE(FilterPath::add(list, FILTER_PATH_COUNT, "xyz", hex));
  EXPECT_STREQ("", hex) << "empty marks a bad prefix";

  EXPECT_TRUE(FilterPath::remove(list, FILTER_PATH_COUNT, "a1b2", hex));
  EXPECT_FALSE(FilterPath::remove(list, FILTER_PATH_COUNT, "a1b2", hex));
}

TEST(MessageAgeParse, AcceptsMinutesOrOff) {
  uint16_t mins = 99;
  EXPECT_TRUE(MessageAge::parseMins("off", &mins));
  EXPECT_EQ(0, mins);
  EXPECT_TRUE(MessageAge::parseMins("60", &mins));
  EXPECT_EQ(60, mins);
  EXPECT_TRUE(MessageAge::parseMins("10080", &mins));
  EXPECT_FALSE(MessageAge::parseMins("10081", &mins));
  EXPECT_FALSE(MessageAge::parseMins("-1", &mins));
  EXPECT_FALSE(MessageAge::parseMins("1h", &mins));
  EXPECT_FALSE(MessageAge::parseMins("", &mins));
}

// ---- CompanionFilter: verdicts -------------------------------------------------

TEST(CompanionFilter, IsOffByDefaultAndPassesEverything) {
  CompanionFilter f;
  uint8_t buf[64];
  int len = plaintext(buf, 0, "Bot: junk");
  f.prefs().malformed = true;
  ASSERT_TRUE(FilterRules::addRule(f.prefs().sender_rules, FILTER_SENDER_RULES, "Bot", 0, 100));

  EXPECT_FALSE(f.wantsGroupText());
  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, len, NOW, 1000, 0));
}

TEST(CompanionFilter, DropsMalformedText) {
  CompanionFilter f;
  f.prefs().enabled = true;
  f.prefs().malformed = true;
  uint8_t buf[64];

  EXPECT_TRUE(f.wantsGroupText());
  EXPECT_EQ(CFilterVerdict::DROP, f.checkGroupText(buf, plaintext(buf, 0, "A: b"), NOW, 1000, 0));
  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, plaintext(buf, NOW, "A: b"), NOW, 1000, 0));
  EXPECT_EQ(1u, f.counters().malformed);
  EXPECT_EQ(1u, f.counters().malformed_reason[MALFORMED_TIMESTAMP]);
}

TEST(CompanionFilter, DropsTextOlderThanTheAgeLimit) {
  CompanionFilter f;
  f.prefs().enabled = true;
  f.prefs().age_mins = 30;
  uint8_t buf[64];

  EXPECT_EQ(CFilterVerdict::DROP, f.checkGroupText(buf, plaintext(buf, NOW - 31 * 60, "A: b"), NOW, 1000, 0));
  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, plaintext(buf, NOW - 29 * 60, "A: b"), NOW, 1000, 0));
  EXPECT_EQ(1u, f.counters().age);
}

TEST(CompanionFilter, HidesBySenderAndTextRules) {
  CompanionFilter f;
  f.prefs().enabled = true;
  ASSERT_TRUE(FilterRules::addRule(f.prefs().sender_rules, FILTER_SENDER_RULES, "Bot*", 0, 100));
  ASSERT_TRUE(FilterRules::addRule(f.prefs().text_rules, FILTER_TEXT_RULES, "^!ping", 0, 100));
  uint8_t buf[64];

  EXPECT_EQ(CFilterVerdict::HIDE, f.checkGroupText(buf, plaintext(buf, NOW, "BotNL: weather"), NOW, 1000, 0));
  EXPECT_EQ(CFilterVerdict::HIDE, f.checkGroupText(buf, plaintext(buf, NOW, "Alice: !ping"), NOW, 1000, 0));
  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, plaintext(buf, NOW, "Alice: hi !ping"), NOW, 1000, 0));
  EXPECT_EQ(1u, f.counters().sender);
  EXPECT_EQ(1u, f.counters().text);
}

TEST(CompanionFilter, ThrottleRuleLetsOneMessagePerWindowThrough) {
  CompanionFilter f;
  f.prefs().enabled = true;
  ASSERT_TRUE(FilterRules::addRule(f.prefs().sender_rules, FILTER_SENDER_RULES, "Beacon", 60, 100));
  uint8_t buf[64];
  int len = plaintext(buf, NOW, "Beacon: tick");

  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, len, NOW, 1000, 0));
  EXPECT_EQ(CFilterVerdict::HIDE, f.checkGroupText(buf, len, NOW, 30000, 0));
  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, len, NOW, 61000, 0));
}

TEST(CompanionFilter, JunkChecksRunBeforePersonalRules) {
  CompanionFilter f;
  f.prefs().enabled = true;
  f.prefs().malformed = true;
  ASSERT_TRUE(FilterRules::addRule(f.prefs().sender_rules, FILTER_SENDER_RULES, "Bot", 0, 100));
  uint8_t buf[64];

  EXPECT_EQ(CFilterVerdict::DROP, f.checkGroupText(buf, plaintext(buf, 0, "Bot: x"), NOW, 1000, 0))
      << "junk is dropped (not forwarded), not merely hidden";
}

TEST(CompanionFilter, PathBlockDropsGroupAndAdvertFloodsOnly) {
  CompanionFilter f;
  f.prefs().enabled = true;
  char hex[2 * FILTER_PATH_MAX_LEN + 1];
  ASSERT_TRUE(FilterPath::add(f.prefs().path_block, FILTER_PATH_COUNT, "A1", hex));
  const uint8_t path[] = { 0x10, 0xA1 };

  mesh::Packet grp = floodPacket(PAYLOAD_TYPE_GRP_TXT, path, 1, 2);
  mesh::Packet adv = floodPacket(PAYLOAD_TYPE_ADVERT, path, 1, 2);
  mesh::Packet dat = floodPacket(PAYLOAD_TYPE_GRP_DATA, path, 1, 2);
  mesh::Packet dm = floodPacket(PAYLOAD_TYPE_TXT_MSG, path, 1, 2);

  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&grp));
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&adv));
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&dat));
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&dm)) << "traffic addressed to us is never path-blocked";
  EXPECT_EQ(3u, f.counters().path);

  const uint8_t clean[] = { 0x10, 0x20 };
  mesh::Packet ok = floodPacket(PAYLOAD_TYPE_GRP_TXT, clean, 1, 2);
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&ok));

  f.prefs().enabled = false;
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&grp));
}

TEST(CompanionFilter, PathBlockByAFullRepeaterIdCatchesMultiByteFloods) {
  // What a user copies from the app is a repeater's ID, 4-8 hex digits. It
  // must catch that repeater on 2- and 3-byte traffic, but is never cut down
  // to one byte, where it would also hit unrelated repeaters.
  CompanionFilter f;
  f.prefs().enabled = true;
  EXPECT_EQ("> Filter: path A1B2C3D4 added", cmd(f, "filter path add a1b2c3d4"));

  const uint8_t path1[] = { 0x10, 0xA1 };
  const uint8_t path2[] = { 0x10, 0x20, 0xA1, 0xB2 };
  mesh::Packet one = floodPacket(PAYLOAD_TYPE_GRP_TXT, path1, 1, 2);
  mesh::Packet two = floodPacket(PAYLOAD_TYPE_ADVERT, path2, 2, 2);

  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&one));
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&two));
  EXPECT_EQ("A1B2C3D4: 1", cmd(f, "filter stats path"));
}

TEST(CompanionFilter, RemembersRecentlyJudgedPacketsSoRelayedCopiesAreNotRecounted) {
  CompanionFilter f;
  uint8_t h[MAX_HASH_SIZE] = { 1 };

  EXPECT_FALSE(f.alreadyJudged(h));
  EXPECT_TRUE(f.alreadyJudged(h));

  for (int i = 0; i < CFILTER_JUDGED_COUNT; i++) {
    uint8_t other[MAX_HASH_SIZE] = { 2, (uint8_t)i };
    EXPECT_FALSE(f.alreadyJudged(other));
  }
  EXPECT_FALSE(f.alreadyJudged(h)) << "the oldest entry is evicted";
}

// ---- CompanionFilter: CLI ------------------------------------------------------

TEST(CompanionFilterCli, RecognisesOnlyTheFilterCommand) {
  EXPECT_TRUE(CompanionFilter::isCommand("filter"));
  EXPECT_TRUE(CompanionFilter::isCommand("filter on"));
  EXPECT_FALSE(CompanionFilter::isCommand("filters"));
  EXPECT_FALSE(CompanionFilter::isCommand("get name"));
}

TEST(CompanionFilterCli, OnOffAndSummary) {
  CompanionFilter f;
  bool changed;

  EXPECT_EQ("> Filter: on", cmd(f, "filter on", &changed));
  EXPECT_TRUE(changed);
  EXPECT_TRUE(f.prefs().enabled);
  EXPECT_EQ("> Filter on: Hidden [ Malformed: 0 | Age: 0 | Path: 0 | Sender: 0 | Text: 0 ]", cmd(f, "filter", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: off", cmd(f, "filter off"));
  EXPECT_FALSE(f.prefs().enabled);
}

TEST(CompanionFilterCli, MalformedAndAge) {
  CompanionFilter f;
  bool changed;

  EXPECT_EQ("> Filter: malformed scan on", cmd(f, "filter malformed on", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("> Filter: malformed text scan on", cmd(f, "filter malformed"));
  EXPECT_EQ("> Filter: syntax error 'filter malformed <on | off>'", cmd(f, "filter malformed maybe", &changed));
  EXPECT_FALSE(changed);

  EXPECT_EQ("> Filter: OK", cmd(f, "filter age 45"));
  EXPECT_EQ(45, f.prefs().age_mins);
  EXPECT_EQ("> Filter: error <minutes> range is 1-10080, or off", cmd(f, "filter age 99999", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Message age: max 45m, dropped 0", cmd(f, "filter age"));
  EXPECT_EQ("> Filter: OK", cmd(f, "filter age off"));
  EXPECT_EQ("> Filter: message age limit off", cmd(f, "filter age"));
}

TEST(CompanionFilterCli, PathList) {
  CompanionFilter f;

  EXPECT_EQ("None", cmd(f, "filter path list"));
  EXPECT_EQ("> Filter: path A1 added", cmd(f, "filter path add a1"));
  EXPECT_EQ("Failed", cmd(f, "filter path add A1"));
  EXPECT_EQ("> Filter: error path prefix is 2-8 hex digits", cmd(f, "filter path add q"));
  EXPECT_EQ("A1", cmd(f, "filter path list"));
  EXPECT_EQ("> Filter: path A1 removed", cmd(f, "filter path remove A1"));
}

TEST(CompanionFilterCli, SenderAndTextRules) {
  CompanionFilter f;

  EXPECT_EQ("> Filter: sender Bot* added", cmd(f, "filter sender add Bot*"));
  EXPECT_EQ("> Filter: text ^!ping added", cmd(f, "filter text add ^!ping 30 50"));
  EXPECT_EQ("Bot* block", cmd(f, "filter sender list"));
  EXPECT_EQ("^!ping throttle 30s 50%", cmd(f, "filter text list"));
  EXPECT_EQ("> Filter: error <secs> range is 0-65535, <prob> range is 1-100", cmd(f, "filter text add x 1 0"));
  EXPECT_EQ("> Filter: sender Bot* removed", cmd(f, "filter sender remove Bot*"));
  EXPECT_EQ("Failed", cmd(f, "filter sender remove Bot*"));
}

// `filter ... list` is clipped at the reply size. This one never is, so a client can show every rule.
TEST(CompanionFilterCli, GetGivesOneWholeRule) {
  CompanionFilter f;
  bool changed;
  cmd(f, "filter sender add Bot*");
  for (int i = 0; i < 8; i++) {
    std::string c = "filter text add " + std::string(FILTER_TEXT_LEN - 1, 'a' + i) + " 65535 99";
    cmd(f, c.c_str());
  }

  EXPECT_EQ("> 0 100 0 0 Bot*", cmd(f, "filter sender get 1", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> 65535 99 0 0 " + std::string(FILTER_TEXT_LEN - 1, 'h'), cmd(f, "filter text get 8"));
  EXPECT_EQ("> empty", cmd(f, "filter sender get 2"));
  EXPECT_EQ("> Filter: error <rule> range is 1-" + std::to_string(FILTER_SENDER_RULES), cmd(f, "filter sender get 0"));
  std::string past = "filter sender get " + std::to_string(FILTER_SENDER_RULES + 1);
  EXPECT_EQ("> Filter: error <rule> range is 1-" + std::to_string(FILTER_SENDER_RULES), cmd(f, past.c_str()));
  EXPECT_EQ("> Filter: error <rule> range is 1-" + std::to_string(FILTER_TEXT_RULES), cmd(f, "filter text get x"));
  EXPECT_EQ("> Filter: error <rule> range is 1-" + std::to_string(FILTER_TEXT_RULES), cmd(f, "filter text get 1x"));
}

TEST(CompanionFilterCli, GetCountsWhatTheRuleHidAndLetThrough) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter sender add A 60");
  uint8_t buf[64];
  for (int i = 0; i < 3; i++) f.checkGroupText(buf, plaintext(buf, NOW, "A: b"), NOW, 1000 + i, 0);

  EXPECT_EQ("> 60 100 2 1 A", cmd(f, "filter sender get 1"));
}

TEST(CompanionFilterCli, StatsTopics) {
  CompanionFilter f;
  f.prefs().enabled = true;
  f.prefs().malformed = true;
  uint8_t buf[64];
  f.checkGroupText(buf, plaintext(buf, 0, "A: b"), NOW, 1000, 0);

  EXPECT_EQ("> Blocked 1 [ short:0 time:1 empty:0 utf8:0 ]", cmd(f, "filter stats malformed"));
  EXPECT_EQ("> filter stats [ malformed | age | path | sender | text ]", cmd(f, "filter stats"));
  EXPECT_EQ("> Filter: command error", cmd(f, "filter bogus"));
}

TEST(CompanionFilterCli, ResetClearsEveryPreference) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter malformed on");
  cmd(f, "filter sender add Bot");

  EXPECT_EQ("> Filter: preferences reset", cmd(f, "filter reset"));
  EXPECT_FALSE(f.prefs().enabled);
  EXPECT_FALSE(f.prefs().malformed);
  EXPECT_FALSE(FilterRules::anyRule(f.prefs().sender_rules, FILTER_SENDER_RULES));
}

TEST(CompanionFilterCli, EveryReplyFitsTheBuffer) {
  CompanionFilter f;
  for (int i = 0; i < 8; i++) {
    std::string c = "filter text add " + std::string(FILTER_TEXT_LEN - 3, 'a' + i) + " 65535 99";
    cmd(f, c.c_str());
  }
  std::string r = cmd(f, "filter text list");
  EXPECT_LT(r.size(), (size_t)CFILTER_REPLY_SIZE);
  EXPECT_EQ("..", r.substr(r.size() - 2)) << "a clipped list must say so";
}

// ---- made-up hops (filter forged) ----------------------------------------------

static mesh::Packet forgedPacket(uint8_t type = PAYLOAD_TYPE_GRP_TXT) {
  static const uint8_t path[] = { 0xFB, 0x74, 0x01, 0x1E, 0x04, 0x90, 0xAA, 0xBB };
  return floodPacket(type, path, 2, 4);
}

TEST(CompanionFilterForged, DropsChannelFloodsThatStartWithListedHops) {
  CompanionFilter f;
  cmd(f, "filter on");
  mesh::Packet txt = forgedPacket(), dat = forgedPacket(PAYLOAD_TYPE_GRP_DATA);
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&txt)) << "the list starts empty";

  cmd(f, "filter forged add 011e,0490,fb74");
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&txt));
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&dat));
  EXPECT_EQ(2u, f.counters().forged);
  EXPECT_EQ(0u, f.counters().path);

  cmd(f, "filter off");
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&txt));
}

TEST(CompanionFilterForged, LeavesOtherTrafficAlone) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter forged add 011e,0490,fb74");

  mesh::Packet adv = forgedPacket(PAYLOAD_TYPE_ADVERT), dm = forgedPacket(PAYLOAD_TYPE_TXT_MSG);
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&adv));
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&dm));

  mesh::Packet direct = forgedPacket();
  direct.header = (uint8_t)((PAYLOAD_TYPE_GRP_TXT << PH_TYPE_SHIFT) | ROUTE_TYPE_DIRECT);
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&direct));

  const uint8_t two_listed[] = { 0xFB, 0x74, 0x01, 0x1E, 0xAA, 0xBB };
  mesh::Packet real = floodPacket(PAYLOAD_TYPE_GRP_TXT, two_listed, 2, 3);
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&real));
  cmd(f, "filter forged run 2");
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&real));
}

// The same replies as the repeater, so tools read both.
TEST(CompanionFilterForged, Cli) {
  CompanionFilter f;
  bool changed;
  EXPECT_EQ("> filter forged [ list [from] | clear | add <hash,hash,...> | remove <hash,...> | run <2-8> ]",
            cmd(f, "filter forged"));
  EXPECT_EQ("> Filter: forged list empty, inactive", cmd(f, "filter stats forged"));
  EXPECT_EQ("> Filter: forged added 3, already listed 0, total 3/128", cmd(f, "filter forged add 011e,01c8,0490", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("> Filter: forged added 0, already listed 1, total 3/128", cmd(f, "filter forged add 011e", &changed));
  EXPECT_FALSE(changed) << "nothing new to save";
  EXPECT_EQ("011E,01C8,0490", cmd(f, "filter forged list", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Forged: 3 hashes, run 3, dropped 0", cmd(f, "filter stats forged"));
  EXPECT_EQ("> Filter: error forged hash is 4 or 6 hex digits, comma separated", cmd(f, "filter forged add 01", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: forged run 4", cmd(f, "filter forged run 4", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("> Filter: forged run 4", cmd(f, "filter forged run", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: error forged run is 2-8", cmd(f, "filter forged run 9"));
  EXPECT_EQ("> Filter: forged removed 1, not listed 0, total 2/128", cmd(f, "filter forged remove 01C8"));
  EXPECT_EQ("> Filter: forged list cleared", cmd(f, "filter forged clear", &changed));
  EXPECT_TRUE(changed);
}

static std::string fillForged(CompanionFilter& f, int count) {
  std::string all;
  for (int i = 0; i < count; i++) {
    char hash[8];
    snprintf(hash, sizeof(hash), "%06X", 0xA00000 + i);
    cmd(f, (std::string("filter forged add ") + hash).c_str());
    all += (i ? "," : "") + std::string(hash);
  }
  return all;
}

static std::string readForged(CompanionFilter& f) {
  std::string all, from = "1";
  for (int page = 0; page < 20; page++) {
    std::string r = cmd(f, ("filter forged list " + from).c_str());
    size_t more = r.find(",more: ");
    EXPECT_LT(r.size(), (size_t)CFILTER_REPLY_SIZE);
    all += r.substr(0, more);
    if (more == std::string::npos) return all;
    from = r.substr(more + 7);
    all += ",";
  }
  return all;
}

TEST(CompanionFilterForged, AFullListIsReadInPages) {
  CompanionFilter f;
  std::string all = fillForged(f, FILTER_FORGED_COUNT);
  EXPECT_EQ(all, readForged(f));
  EXPECT_EQ("> Filter: error forged list is full (128/128), nothing added", cmd(f, "filter forged add BEEF"));
}

// The command is cut at the size of a reply. Half a list must not pass for a whole one.
TEST(CompanionFilterForged, ACommandThatIsTooLongChangesNothing) {
  CompanionFilter f;
  std::string c = "filter forged add ";
  while (c.size() < CFILTER_REPLY_SIZE + 4) c += "0123,";
  c += "4567";
  bool changed;
  EXPECT_EQ("> Filter: error command too long", cmd(f, c.c_str(), &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("None", cmd(f, "filter forged list"));
}

// ---- adverts of one node (filter key) ------------------------------------------

static mesh::Packet advertPacket() {
  const uint8_t path[] = { 0x10 };
  return floodPacket(PAYLOAD_TYPE_ADVERT, path, 1, 1);
}

TEST(CompanionFilterKey, HidesTheAdvertsOfOneNode) {
  CompanionFilter f;
  uint8_t key[PUB_KEY_SIZE] = { 0xA1, 0xB2, 0xC3, 0xD4, 0xE5 }, other[PUB_KEY_SIZE] = { 0xA1, 0xB2, 0xC3, 0xD5 };
  mesh::Packet adv = advertPacket();

  cmd(f, "filter key add a1b2c3d4");
  EXPECT_FALSE(f.hidesAdvert(&adv, key, 1000)) << "the filter itself is off";
  cmd(f, "filter on");
  EXPECT_TRUE(f.hidesAdvert(&adv, key, 1000));
  EXPECT_FALSE(f.hidesAdvert(&adv, other, 1000));
  EXPECT_EQ("A1B2C3D4 block: 1", cmd(f, "filter stats key"));
  EXPECT_EQ(1u, f.keyDrops());

  adv.header = (uint8_t)((PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT) | ROUTE_TYPE_DIRECT);
  EXPECT_FALSE(f.hidesAdvert(&adv, key, 1000)) << "direct traffic is never filtered";
}

// Judged only once the mesh has checked the signature, and still repeated, so nobody can use up
// another node's turn with adverts in its name.
TEST(CompanionFilterKey, AnAdvertIsNotDroppedForItsKey) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter key add 00000000");
  mesh::Packet adv = advertPacket();
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&adv));
}

TEST(CompanionFilterKey, SecondsLetOneThroughAndTheLongestPrefixDecides) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter key add a1b2c3d4");
  cmd(f, "filter key add a1b2c3d4e5 60");
  uint8_t key[PUB_KEY_SIZE] = { 0xA1, 0xB2, 0xC3, 0xD4, 0xE5 };
  mesh::Packet adv = advertPacket();

  EXPECT_FALSE(f.hidesAdvert(&adv, key, 1000));
  EXPECT_TRUE(f.hidesAdvert(&adv, key, 30000));
  EXPECT_FALSE(f.hidesAdvert(&adv, key, 61000));
}

TEST(CompanionFilterKey, Cli) {
  CompanionFilter f;
  bool changed;
  EXPECT_EQ("> filter key [ list [from] | clear | add <hex 8-16 digits> [secs] | remove <hex> ]", cmd(f, "filter key"));
  EXPECT_EQ("None", cmd(f, "filter key list"));
  EXPECT_EQ("> Filter: key A1B2C3D4 added", cmd(f, "filter key add a1b2c3d4", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("> Filter: key 1122334455667788 added", cmd(f, "filter key add 1122334455667788 600"));
  EXPECT_EQ("A1B2C3D4 block, 1122334455667788 600s", cmd(f, "filter key list"));
  EXPECT_EQ("> Filter: error key prefix is 8-16 hex digits", cmd(f, "filter key add a1b2c3", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: error <secs> range is 0-65535 (0 = block)", cmd(f, "filter key add a1b2c3d4 70000"));
  EXPECT_EQ("> Filter: key A1B2C3D4 removed", cmd(f, "filter key remove A1B2C3D4", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("Failed", cmd(f, "filter key remove A1B2C3D4", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: key rules cleared", cmd(f, "filter key clear"));
  EXPECT_EQ("None", cmd(f, "filter key list"));
}

TEST(CompanionFilterKey, HoldsEightRulesAndPagesThem) {
  CompanionFilter f;
  for (int i = 0; i < CFILTER_KEY_COUNT; i++) {
    std::string c = "filter key add 112233445566770" + std::to_string(i) + " 65535";
    ASSERT_NE(std::string::npos, cmd(f, c.c_str()).find("added"));
  }
  EXPECT_EQ("> Filter: error key list is full", cmd(f, "filter key add 99999999"));
  std::string r = cmd(f, "filter key list");
  size_t more = r.find(", more: ");
  ASSERT_NE(std::string::npos, more) << r;
  EXPECT_LT(r.size(), (size_t)CFILTER_REPLY_SIZE);
  std::string next = cmd(f, ("filter key list " + r.substr(more + 8)).c_str());
  EXPECT_NE(std::string::npos, next.find("1122334455667707 65535s")) << next;
}

// ---- senders that always come through (filter allow) ---------------------------

TEST(CompanionFilterAllow, LetsASenderPastTheSenderAndTextRules) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter sender add *");
  cmd(f, "filter allow add PA1*");
  uint8_t buf[64];
  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, plaintext(buf, NOW, "PA1XYZ: hi"), NOW, 1000, 0));
  EXPECT_EQ(CFilterVerdict::HIDE, f.checkGroupText(buf, plaintext(buf, NOW, "Eve: hi"), NOW, 1000, 0));
  EXPECT_EQ("PA1*@any: 1", cmd(f, "filter stats allow"));
}

TEST(CompanionFilterAllow, DoesNotLetJunkThrough) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter malformed on");
  cmd(f, "filter age 10");
  cmd(f, "filter allow add Bob");
  uint8_t buf[64];
  EXPECT_EQ(CFilterVerdict::DROP, f.checkGroupText(buf, plaintext(buf, 0, "Bob: hi"), NOW, 1000, 0));
  EXPECT_EQ(CFilterVerdict::DROP, f.checkGroupText(buf, plaintext(buf, NOW - 3600, "Bob: hi"), NOW, 1000, 0));
}

TEST(CompanionFilterAllow, OnItsOwnNeedsNoDecryption) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter allow add Bob");
  EXPECT_FALSE(f.wantsGroupText());
}

TEST(CompanionFilterAllow, Cli) {
  CompanionFilter f;
  bool changed;
  EXPECT_EQ("> filter allow [ list | add <sender> | remove <sender> ]", cmd(f, "filter allow"));
  EXPECT_EQ("None", cmd(f, "filter allow list"));
  EXPECT_EQ("None", cmd(f, "filter stats allow"));
  EXPECT_EQ("> Filter: allow PA1XYZ on any added", cmd(f, "filter allow add PA1XYZ", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("Failed", cmd(f, "filter allow add PA1XYZ", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: allow Bob on any added", cmd(f, "filter allow add Bob any"));
  EXPECT_EQ("PA1XYZ@any,Bob@any", cmd(f, "filter allow list"));
  EXPECT_EQ("> filter allow [ list | add <sender> | remove <sender> ]", cmd(f, "filter allow add Eve Public", &changed))
      << "an exception here is for every channel";
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: error <sender> max 15 chars", cmd(f, "filter allow add 1234567890123456"));
  EXPECT_EQ("> Filter: error bad <pattern> syntax", cmd(f, "filter allow add a||b"));
  EXPECT_EQ("> Filter: allow PA1XYZ on any removed", cmd(f, "filter allow remove PA1XYZ", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("Failed", cmd(f, "filter allow remove PA1XYZ"));
}

TEST(CompanionFilterAllow, EightLongOnesFitOneReply) {
  CompanionFilter f;
  std::string all;
  for (int i = 0; i < FILTER_ALLOW_COUNT; i++) {
    std::string name = "1234567890" + std::to_string(i);
    cmd(f, ("filter allow add " + name).c_str());
    all += (i ? "," : "") + name + "@any";
  }
  EXPECT_EQ(all, cmd(f, "filter allow list"));
}

TEST(CompanionFilterAllow, ANewExceptionStartsCountingAtZero) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter sender add *");
  cmd(f, "filter allow add Bob");
  uint8_t buf[64];
  f.checkGroupText(buf, plaintext(buf, NOW, "Bob: hi"), NOW, 1000, 0);
  cmd(f, "filter allow remove Bob");
  cmd(f, "filter allow add Eve");
  EXPECT_EQ("Eve@any: 0", cmd(f, "filter stats allow"));
}

// One exception per reply, in full: its count and the pattern, as `filter sender get`.
TEST(CompanionFilterAllow, GetGivesOneWholeException) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter sender add *");
  cmd(f, "filter allow add a@b,c");
  uint8_t buf[64];
  f.checkGroupText(buf, plaintext(buf, NOW, "a@b,c: hi"), NOW, 1000, 0);
  EXPECT_EQ("> 1 a@b,c", cmd(f, "filter allow get 1"));
  EXPECT_EQ("> empty", cmd(f, "filter allow get 2"));
  EXPECT_EQ("> Filter: error <rule> range is 1-8", cmd(f, "filter allow get 9"));
}

// ---- filter path first ---------------------------------------------------------

TEST(CompanionFilter, PathFirstLooksOnlyWhereAPacketEnteredTheMesh) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter path add A1B2");
  const uint8_t late[] = { 0x10, 0x20, 0x30, 0x40, 0xA1, 0xB2 }, early[] = { 0x10, 0x20, 0xA1, 0xB2 };
  mesh::Packet passed_on = floodPacket(PAYLOAD_TYPE_GRP_TXT, late, 2, 3), entered = floodPacket(PAYLOAD_TYPE_GRP_TXT, early, 2, 2);

  bool changed;
  EXPECT_EQ("> Filter: path match any hop", cmd(f, "filter path first"));
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&passed_on));
  EXPECT_EQ("> Filter: path match first 2 hops", cmd(f, "filter path first 2", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ(CFilterVerdict::PASS, f.checkPath(&passed_on));
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&entered));
  EXPECT_EQ("A1B2: 2", cmd(f, "filter stats path")) << "read by tools: no second line";
  EXPECT_EQ("> Filter: error path first is 1-3 or off", cmd(f, "filter path first 4", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: path match first 1 hop", cmd(f, "filter path first 1"));
  EXPECT_EQ("> Filter: path match any hop", cmd(f, "filter path first off"));
}

// ---- help groups, as on the repeater -------------------------------------------

TEST(CompanionFilterCli, HelpGroupsNameEveryRule) {
  CompanionFilter f;
  EXPECT_EQ("> filter [age|echo]\n> filter stats [age|echo]", cmd(f, "filter help limits"));
  EXPECT_EQ("> filter [path|key|forged]\n> filter stats [path|key|forged]", cmd(f, "filter help route"));
  EXPECT_EQ("> filter [sender|text|rules|sig|allow|malformed]\n> filter stats [sender|text|sig|allow|malformed]", cmd(f, "filter help content"));
  EXPECT_EQ("> Filter: command error", cmd(f, "filter help channels")) << "a companion has no such rules";
}

TEST(CompanionFilterCli, RepliesThatToolsReadStayAsTheyWere) {
  CompanionFilter f;
  cmd(f, "filter forged add 011e");
  cmd(f, "filter key add a1b2c3d4");
  cmd(f, "filter allow add Bob");
  EXPECT_EQ("> Filter off: Hidden [ Malformed: 0 | Age: 0 | Path: 0 | Sender: 0 | Text: 0 ]", cmd(f, "filter"));
  EXPECT_EQ("> filter [ help | on | off | reset | stats | malformed | age | path | sender | text ]", cmd(f, "filter help"));
  EXPECT_EQ("> filter stats [ malformed | age | path | sender | text ]", cmd(f, "filter stats"));
  EXPECT_EQ("> filter path [ list | add | remove ] <hex prefix, 2-8 digits>", cmd(f, "filter path"));
}

TEST(CompanionFilterCli, ResetClearsTheNewerRulesToo) {
  CompanionFilter f;
  cmd(f, "filter forged add 011e");
  cmd(f, "filter forged run 5");
  cmd(f, "filter key add a1b2c3d4");
  cmd(f, "filter allow add Bob");
  cmd(f, "filter path first 2");
  cmd(f, "filter reset");
  EXPECT_EQ("None", cmd(f, "filter forged list"));
  EXPECT_EQ("> Filter: forged run 3", cmd(f, "filter forged run"));
  EXPECT_EQ("None", cmd(f, "filter key list"));
  EXPECT_EQ("None", cmd(f, "filter allow list"));
  EXPECT_EQ("> Filter: path match any hop", cmd(f, "filter path first"));
}

// ---- CompanionFilter: persisted preferences -------------------------------------

class MemStream : public Stream {
  std::string _data;
  size_t _pos = 0;

  size_t printNum(const char* fmt, long long v) {
    char t[24];
    snprintf(t, sizeof(t), fmt, v);
    return Print::print(t);
  }

public:
  size_t write(uint8_t b) override { _data.push_back((char)b); return 1; }
  size_t print(unsigned char v, int) override { return printNum("%lld", v); }
  size_t print(int v, int) override { return printNum("%lld", v); }
  size_t print(unsigned int v, int) override { return printNum("%lld", v); }
  size_t print(long v, int) override { return printNum("%lld", v); }
  size_t print(unsigned long v, int) override { return printNum("%lld", (long long)v); }
  int available() override { return (int)(_data.size() - _pos); }
  int read() override { return _pos < _data.size() ? (uint8_t)_data[_pos++] : -1; }
  int peek() override { return _pos < _data.size() ? (uint8_t)_data[_pos] : -1; }
  const std::string& str() const { return _data; }
};

TEST(CompanionFilterPrefs, RoundTripsThroughJson) {
  CompanionFilter a;
  cmd(a, "filter on");
  cmd(a, "filter malformed on");
  cmd(a, "filter age 120");
  cmd(a, "filter path add A1B2");
  cmd(a, "filter path add 3C");
  cmd(a, "filter sender add Bot*");
  cmd(a, "filter sender add Alice 30 50");
  cmd(a, "filter text add \"quoted\\");

  MemStream s;
  ASSERT_TRUE(a.prefs().saveSerial(s));

  CompanionFilter b;
  ASSERT_TRUE(b.prefs().loadSerial(s)) << s.str();
  b.prefs().sanitize();

  EXPECT_TRUE(b.prefs().enabled);
  EXPECT_TRUE(b.prefs().malformed);
  EXPECT_EQ(120, b.prefs().age_mins);
  EXPECT_EQ(cmd(a, "filter path list"), cmd(b, "filter path list"));
  EXPECT_EQ(cmd(a, "filter sender list"), cmd(b, "filter sender list"));
  EXPECT_EQ(cmd(a, "filter text list"), cmd(b, "filter text list"));
  EXPECT_STREQ("\"quoted\\", b.prefs().text_rules[0].text);
}

#ifndef DMC_NO_FILTER_BIG_RULES
// ---- many rules, long patterns ---------------------------------------------------

// All pages of `command <from>` in one line, the way a client puts them together.
static std::string pages(CompanionFilter& f, const std::string& command, const std::string& sep) {
  std::string all, next = "1";
  for (int i = 0; i < 100; i++) {
    std::string r = cmd(f, (command + " " + next).c_str());
    EXPECT_LT(r.size(), (size_t)CFILTER_REPLY_SIZE);
    size_t more = r.rfind(sep + "more: ");
    if (!all.empty()) all += sep;
    if (more == std::string::npos) return all + r;
    all += r.substr(0, more);
    next = r.substr(more + sep.size() + 6);
  }
  ADD_FAILURE() << "the pages never end";
  return all;
}

static std::string numbered(int i, size_t len) {
  std::string p = "p" + std::to_string(100 + i);
  return p + std::string(len - p.size(), 'x');
}

static void fill(CompanionFilter& f) {
  for (int i = 0; i < FILTER_SENDER_RULES; i++) {
    std::string p = numbered(i, FILTER_SENDER_LEN - 1);
    ASSERT_EQ("> Filter: sender " + p + " added", cmd(f, ("filter sender add " + p + " 65535 99").c_str()));
  }
  for (int i = 0; i < FILTER_TEXT_RULES; i++) {
    std::string p = numbered(i, FILTER_TEXT_LEN - 1);
    ASSERT_EQ("> Filter: text " + p + " added", cmd(f, ("filter text add " + p + " 65535 99").c_str()));
  }
}

TEST(CompanionFilterManyRules, HoldsAndHidesWithTheLastRule) {
  CompanionFilter f;
  cmd(f, "filter on");
  for (int i = 0; i < FILTER_TEXT_RULES; i++) cmd(f, ("filter text add " + numbered(i, FILTER_TEXT_LEN - 1)).c_str());
  EXPECT_EQ("Failed", cmd(f, "filter text add one"));

  uint8_t buf[160];
  std::string msg = "Ann: hi " + numbered(FILTER_TEXT_RULES - 1, FILTER_TEXT_LEN - 1);
  EXPECT_EQ(CFilterVerdict::HIDE, f.checkGroupText(buf, plaintext(buf, NOW, msg.c_str()), NOW, 1000, 0));
  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, plaintext(buf, NOW, "Ann: hi"), NOW, 1000, 0));
  EXPECT_EQ("> 0 100 1 0 " + numbered(FILTER_TEXT_RULES - 1, FILTER_TEXT_LEN - 1),
            cmd(f, ("filter text get " + std::to_string(FILTER_TEXT_RULES)).c_str()));
}

TEST(CompanionFilterManyRules, ListsInPages) {
  CompanionFilter f;
  fill(f);
  std::string list, stats;
  for (int i = 0; i < FILTER_TEXT_RULES; i++) {
    if (i > 0) { list += ","; stats += ", "; }
    list += numbered(i, FILTER_TEXT_LEN - 1) + " throttle 65535s 99%";
    stats += numbered(i, FILTER_TEXT_LEN - 1) + ": 0";
  }
  EXPECT_EQ(list, pages(f, "filter text list", ","));
  EXPECT_EQ(stats, pages(f, "filter stats text", ", "));
}

TEST(CompanionFilterManyRules, TellsWhatFitsAndClears) {
  CompanionFilter f;
  fill(f);
  std::string s = std::to_string(FILTER_SENDER_RULES), t = std::to_string(FILTER_TEXT_RULES);
  EXPECT_EQ("> Rules: sender " + s + "/" + s + " max 48, text " + t + "/" + t + " max 64, cut short 0", cmd(f, "filter rules"));
  bool changed = false;
  EXPECT_EQ("> Filter: text rules cleared", cmd(f, "filter text clear", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("None", cmd(f, "filter text list"));
  EXPECT_EQ("> Filter: sender rules cleared", cmd(f, "filter sender clear"));
  EXPECT_EQ("> Rules: sender 0/" + s + " max 48, text 0/" + t + " max 64, cut short 0", cmd(f, "filter rules"));
}

TEST(CompanionFilterManyRules, SurviveARestart) {
  CompanionFilter a, b;
  fill(a);
  MemStream s;
  ASSERT_TRUE(a.prefs().saveSerial(s));
  ASSERT_TRUE(b.prefs().loadSerial(s));
  b.prefs().sanitize();
  EXPECT_EQ(pages(a, "filter sender list", ","), pages(b, "filter sender list", ","));
  EXPECT_EQ(pages(a, "filter text list", ","), pages(b, "filter text list", ","));
}

TEST(CompanionFilterManyRules, QuotesAndBackslashesSurviveARestart) {
  CompanionFilter a, b;
  std::string quotes(FILTER_TEXT_LEN - 1, '"'), slashes;
  for (int i = 0; i < (FILTER_TEXT_LEN - 1) / 2; i++) slashes += "\\\\";
  ASSERT_EQ("> Filter: text " + quotes + " added", cmd(a, ("filter text add " + quotes).c_str()));
  ASSERT_EQ("> Filter: text " + slashes + " added", cmd(a, ("filter text add " + slashes).c_str()));
  MemStream s;
  ASSERT_TRUE(a.prefs().saveSerial(s));
  ASSERT_TRUE(b.prefs().loadSerial(s)) << s.str();
  EXPECT_EQ(quotes, b.prefs().text_rules[0].text);
  EXPECT_EQ(slashes, b.prefs().text_rules[1].text);
}

// Older firmware reads "sender" and "text": 8 slots, and it cuts a longer pattern
// off. Half a pattern hides more than the whole one, so those are kept elsewhere.
TEST(CompanionFilterManyRules, OlderFirmwareNeverSeesHalfAPattern) {
  CompanionFilter f;
  cmd(f, "filter sender add Bot*");
  cmd(f, "filter sender add averylongsendername");
  cmd(f, "filter text add short");
  cmd(f, "filter text add this-is-longer-than-23-chars");
  for (int i = 2; i < 9; i++) cmd(f, ("filter text add t" + std::to_string(i)).c_str());
  MemStream s;
  ASSERT_TRUE(f.prefs().saveSerial(s));
  const std::string& j = s.str();
  size_t sender = j.find("sender:"), text = j.find("text:"), sender2 = j.find("sender2:"), text2 = j.find("text2:");
  ASSERT_NE(std::string::npos, sender2) << j;
  ASSERT_NE(std::string::npos, text2) << j;
  EXPECT_LT(j.find("Bot*"), sender2);
  EXPECT_LT(sender, sender2);
  EXPECT_GT(j.find("averylongsendername"), sender2);
  EXPECT_LT(j.find("short"), text2);
  EXPECT_LT(text, text2);
  EXPECT_LT(j.find("\"t7\""), text2) << j;
  EXPECT_GT(j.find("this-is-longer"), text2);
  EXPECT_GT(j.find("\"t8\""), text2) << "the ninth slot does not exist there";
}

// The way back: an unknown object is skipped whole, and what follows is still read.
TEST(CompanionFilterManyRules, AnUnknownObjectIsSkipped) {
  CompanionFilter a, b;
  cmd(a, "filter sender add Bot*");
  cmd(a, "filter first 3");
  cmd(a, "filter text add this-is-longer-than-23-chars");
  cmd(a, "filter dryrun on");
  MemStream s, t;
  ASSERT_TRUE(a.prefs().saveSerial(s));
  std::string j = s.str();
  size_t at = j.find("text2");
  ASSERT_NE(std::string::npos, at);
  j.replace(at, 5, "other");
  for (char c : j) t.write((uint8_t)c);
  ASSERT_TRUE(b.prefs().loadSerial(t)) << j;
  EXPECT_EQ("Bot* block", cmd(b, "filter sender list"));
  EXPECT_EQ("None", cmd(b, "filter text list"));
  EXPECT_TRUE(b.prefs().dryrun);
}

// Asked of a new file before the old one goes.
TEST(CompanionFilterManyRules, KnowsAFileThatIsNotWhole) {
  CompanionFilter f;
  fill(f);
  MemStream s, half, none;
  ASSERT_TRUE(f.prefs().saveSerial(s));
  for (size_t i = 0; i < s.str().size() / 2; i++) half.write((uint8_t)s.str()[i]);
  EXPECT_TRUE(CompanionFilterPrefs::isWhole(s));
  EXPECT_FALSE(CompanionFilterPrefs::isWhole(half));
  EXPECT_FALSE(CompanionFilterPrefs::isWhole(none));
}

TEST(CompanionFilterManyRules, AFileWithoutLongRulesLooksAsBefore) {
  CompanionFilter f;
  cmd(f, "filter sender add Bot*");
  MemStream s;
  ASSERT_TRUE(f.prefs().saveSerial(s));
  EXPECT_EQ(std::string::npos, s.str().find("sender2"));
  EXPECT_EQ(std::string::npos, s.str().find("text2"));
}
#endif

// ---- counting without hiding (filter dryrun) ------------------------------------

TEST(CompanionFilterDryRun, CountsAndHidesNothing) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter forged add 011e,0490,fb74");
  cmd(f, "filter key add a1b2c3d4");
  uint8_t key[PUB_KEY_SIZE] = { 0xA1, 0xB2, 0xC3, 0xD4 };
  uint8_t path[] = { 0x11 };
  mesh::Packet txt = forgedPacket(), adv = floodPacket(PAYLOAD_TYPE_ADVERT, path, 1, 1);

  EXPECT_EQ(CFilterVerdict::DROP, f.enforced(f.checkPath(&txt)));
  EXPECT_TRUE(f.hidesAdvert(&adv, key, 1000));
  cmd(f, "filter dryrun on");
  // The verdict stays, so that a message still counts for one rule only. It is not carried out.
  EXPECT_EQ(CFilterVerdict::DROP, f.checkPath(&txt));
  EXPECT_EQ(CFilterVerdict::PASS, f.enforced(CFilterVerdict::DROP));
  EXPECT_EQ(CFilterVerdict::PASS, f.enforced(CFilterVerdict::HIDE));
  EXPECT_FALSE(f.hidesAdvert(&adv, key, 2000));
  EXPECT_EQ(2u, f.counters().forged);
  EXPECT_EQ(2u, f.keyDrops());
  cmd(f, "filter dryrun off");
  EXPECT_EQ(CFilterVerdict::HIDE, f.enforced(CFilterVerdict::HIDE));
}

TEST(CompanionFilterDryRun, Cli) {
  CompanionFilter f;
  bool changed = true;
  EXPECT_EQ("> Filter: dry-run off", cmd(f, "filter dryrun", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: dry-run on", cmd(f, "filter dryrun on", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("> Filter: dry-run on", cmd(f, "filter dryrun"));
  EXPECT_EQ("> Filter off: Hidden [ Malformed: 0 | Age: 0 | Path: 0 | Sender: 0 | Text: 0 ] (dry-run)", cmd(f, "filter"));
  EXPECT_EQ("> Filter: syntax error 'filter dryrun <on | off>'", cmd(f, "filter dryrun maybe", &changed));
  EXPECT_FALSE(changed);
  EXPECT_TRUE(f.prefs().dryrun);
  cmd(f, "filter reset");
  EXPECT_EQ("> Filter: dry-run off", cmd(f, "filter dryrun"));
}

TEST(CompanionFilterDryRun, IsSavedOnlyWhenOn) {
  CompanionFilter a, b;
  MemStream off, on;
  ASSERT_TRUE(a.prefs().saveSerial(off));
  EXPECT_EQ(std::string::npos, off.str().find("dryrun"));
  cmd(a, "filter dryrun on");
  ASSERT_TRUE(a.prefs().saveSerial(on));
  ASSERT_TRUE(b.prefs().loadSerial(on));
  EXPECT_TRUE(b.prefs().dryrun);
}

// What the version before `filter forged` wrote. It loads unchanged, and saving it gives the same file.
TEST(CompanionFilterPrefs, AFileOfAnOlderVersionStaysTheSame) {
  const std::string old =
      "{on:true,malformed:true,age:120,path:\"02A1B20000013C000000000000000000000000000000000000000000000000000000000000000000\","
      "sender:{0:{p:\"Bot*\",secs:0,prob:100},1:{p:\"Alice\",secs:30,prob:50}},text:{0:{p:\"^!ping\",secs:0,prob:100}}}";
  MemStream s, again;
  for (char c : old) s.write((uint8_t)c);

  CompanionFilter f;
  ASSERT_TRUE(f.prefs().loadSerial(s));
  f.prefs().sanitize();
  EXPECT_EQ("A1B2,3C", cmd(f, "filter path list"));
  EXPECT_EQ("Bot* block,Alice throttle 30s 50%", cmd(f, "filter sender list"));
  EXPECT_EQ("None", cmd(f, "filter forged list"));
  EXPECT_EQ("> Filter: forged run 3", cmd(f, "filter forged run"));
  EXPECT_EQ("None", cmd(f, "filter key list"));
  EXPECT_EQ("None", cmd(f, "filter allow list"));
  EXPECT_EQ("> Filter: path match any hop", cmd(f, "filter path first"));

  ASSERT_TRUE(f.prefs().saveSerial(again));
  EXPECT_EQ(old, again.str());
}

TEST(CompanionFilterPrefs, TheNewerRulesRoundTrip) {
  CompanionFilter a, b;
  fillForged(a, FILTER_FORGED_COUNT - 1);
  cmd(a, "filter forged add 011e");   // 2 bytes: sits before the 3-byte ones
  cmd(a, "filter forged run 4");
  for (int i = 0; i < CFILTER_KEY_COUNT; i++) {
    cmd(a, ("filter key add 112233445566770" + std::to_string(i) + " 65535").c_str());
    cmd(a, ("filter allow add \"sender\\" + std::to_string(i)).c_str());
  }
  cmd(a, "filter key remove 1122334455667703");
  cmd(a, "filter allow remove \"sender\\5");
  cmd(a, "filter path first 3");

  MemStream s;
  ASSERT_TRUE(a.prefs().saveSerial(s));
  ASSERT_TRUE(b.prefs().loadSerial(s)) << s.str();
  b.prefs().sanitize();

  EXPECT_EQ(readForged(a), readForged(b));
  EXPECT_EQ(0u, readForged(b).find("011E,A00000,"));
  EXPECT_EQ("> Forged: 128 hashes, run 4, dropped 0", cmd(b, "filter stats forged"));
  EXPECT_EQ(cmd(a, "filter key list"), cmd(b, "filter key list"));
  EXPECT_EQ(cmd(a, "filter key list 6"), cmd(b, "filter key list 6"));
  EXPECT_NE("None", cmd(b, "filter allow list"));
  EXPECT_EQ(cmd(a, "filter allow list"), cmd(b, "filter allow list"));
  EXPECT_EQ("> Filter: path match first 3 hops", cmd(b, "filter path first"));
}

TEST(CompanionFilterPrefs, SanitizeRepairsTheNewerRules) {
  CompanionFilter f;
  CompanionFilterPrefs& p = f.prefs();
  p.path_first = 9;
  p.key_rules[0].len = 9;
  p.key_rules[1].len = 2;
  p.forged.count2 = 100;
  p.forged.count3 = 100;
  p.forged.run = 0;
  strcpy(p.allow_rules[0].name, "Bob");   // as loaded: only the name is in the file
  p.sanitize();

  EXPECT_EQ(0, p.path_first);
  EXPECT_EQ("None", cmd(f, "filter key list"));
  EXPECT_EQ("None", cmd(f, "filter forged list"));
  EXPECT_EQ("> Filter: forged run 3", cmd(f, "filter forged run"));
  EXPECT_EQ("Bob@any", cmd(f, "filter allow list"));
}

TEST(CompanionFilterPrefs, EmptyListsSaveAndLoad) {
  CompanionFilter a;
  MemStream s;
  ASSERT_TRUE(a.prefs().saveSerial(s));

  CompanionFilter b;
  cmd(b, "filter sender add Stale");
  b.prefs().reset();
  ASSERT_TRUE(b.prefs().loadSerial(s)) << s.str();
  EXPECT_FALSE(b.prefs().enabled);
  EXPECT_FALSE(FilterRules::anyRule(b.prefs().sender_rules, FILTER_SENDER_RULES));
}

TEST(CompanionFilterPrefs, SanitizeClampsHandEditedValues) {
  CompanionFilter f;
  f.prefs().age_mins = 60000;
  f.prefs().path_block[0].len = 9;
  f.prefs().sender_rules[0].name[0] = 'x';
  f.prefs().sender_rules[0].prob = 0;

  f.prefs().sanitize();

  EXPECT_EQ(FILTER_AGE_MAX_MINS, f.prefs().age_mins);
  EXPECT_EQ(0, f.prefs().path_block[0].len);
  EXPECT_EQ(100, f.prefs().sender_rules[0].prob);
}

// Same reply as the repeater for a pattern that does not parse, rather than a
// bare "Failed" that reads like a full list.
TEST(CompanionFilterCli, BadPatternSaysSo) {
  CompanionFilter f;
  EXPECT_EQ("> Filter: error bad <pattern> syntax", cmd(f, "filter sender add Bot[1-"));
  EXPECT_EQ("> Filter: error bad <pattern> syntax", cmd(f, "filter text add a||b"));
  EXPECT_EQ("None", cmd(f, "filter sender list"));
}

// Per-slot counters belong to the rule in the slot: a new rule must not show
// the drops of the one it replaced.
TEST(CompanionFilterCli, ANewRuleDoesNotInheritTheCountsOfARemovedOne) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter sender add Bot*");
  cmd(f, "filter text add buy 60");
  uint8_t buf[64];
  ASSERT_EQ(CFilterVerdict::HIDE, f.checkGroupText(buf, plaintext(buf, NOW, "BotNL: hi"), NOW, 1000, 0));
  ASSERT_EQ(CFilterVerdict::PASS, f.checkGroupText(buf, plaintext(buf, NOW, "Alice: buy"), NOW, 1000, 0));
  ASSERT_EQ("Bot*: 1", cmd(f, "filter stats sender"));
  ASSERT_EQ("buy: 0 (pass 1)", cmd(f, "filter stats text"));

  cmd(f, "filter sender remove Bot*");
  cmd(f, "filter sender add Eve");
  cmd(f, "filter text remove buy");
  cmd(f, "filter text add sell");
  EXPECT_EQ("Eve: 0", cmd(f, "filter stats sender"));
  EXPECT_EQ("sell: 0", cmd(f, "filter stats text"));
}

TEST(CompanionFilterCli, ANewPathPrefixDoesNotInheritTheCountsOfARemovedOne) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter path add A1");
  const uint8_t path[] = { 0xA1 };
  mesh::Packet grp = floodPacket(PAYLOAD_TYPE_GRP_TXT, path, 1, 1);
  ASSERT_EQ(CFilterVerdict::DROP, f.checkPath(&grp));
  cmd(f, "filter path remove A1");
  cmd(f, "filter path add B2");
  EXPECT_EQ("B2: 0", cmd(f, "filter stats path"));
}

// The hook may ask the mesh's duplicate table (which counts a duplicate) only
// where Mesh::onRecvPacket() would ask it itself; then the count is unchanged.
TEST(CompanionFilter, AsksTheDuplicateTableOnlyWhereTheMeshWould) {
  uint8_t self[PUB_KEY_SIZE];
  memset(self, 0xA5, sizeof(self));
  const uint8_t path[] = { 0x10 };

  mesh::Packet grp = floodPacket(PAYLOAD_TYPE_GRP_TXT, path, 1, 1);
  grp.payload_len = 20;
  EXPECT_TRUE(CompanionFilter::meshChecksSeen(&grp, self));
  grp.payload_len = 3;   // the mesh logs "incomplete data packet" and never asks
  EXPECT_FALSE(CompanionFilter::meshChecksSeen(&grp, self));

  mesh::Packet dat = floodPacket(PAYLOAD_TYPE_GRP_DATA, path, 1, 1);
  dat.payload_len = 20;
  EXPECT_TRUE(CompanionFilter::meshChecksSeen(&dat, self));

  mesh::Packet adv = floodPacket(PAYLOAD_TYPE_ADVERT, path, 1, 1);
  adv.payload_len = PUB_KEY_SIZE + 4 + SIGNATURE_SIZE + 10;
  memset(adv.payload, 0x11, PUB_KEY_SIZE);
  EXPECT_TRUE(CompanionFilter::meshChecksSeen(&adv, self));
  memcpy(adv.payload, self, PUB_KEY_SIZE);   // our own advert: the mesh returns before asking
  EXPECT_FALSE(CompanionFilter::meshChecksSeen(&adv, self));
  memset(adv.payload, 0x11, PUB_KEY_SIZE);
  adv.payload_len = PUB_KEY_SIZE + 4 + SIGNATURE_SIZE - 1;   // incomplete advert
  EXPECT_FALSE(CompanionFilter::meshChecksSeen(&adv, self));

  mesh::Packet dm = floodPacket(PAYLOAD_TYPE_TXT_MSG, path, 1, 1);
  EXPECT_FALSE(CompanionFilter::meshChecksSeen(&dm, self)) << "not a type the filter judges";
}

// ---- echoes --------------------------------------------------------------------

static const uint32_t MINUTE_MS = 60000;

static CFilterVerdict hear(CompanionFilter& f, const char* body, uint32_t now_ms, uint32_t channel = 1) {
  uint8_t buf[200];
  return f.checkGroupText(buf, plaintext(buf, NOW, body), NOW, now_ms, 0, nullptr, channel);
}

TEST(CompanionFilterEcho, IsOffByDefault) {
  CompanionFilter f;
  cmd(f, "filter on");
  EXPECT_FALSE(f.wantsGroupText());
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 0));
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 1));
  EXPECT_EQ("> Filter: echo off", cmd(f, "filter echo"));
}

TEST(CompanionFilterEcho, HidesTheSameMessageWithinTheWindow) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  EXPECT_TRUE(f.wantsGroupText());
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 1000));
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Alice: hi", 2000));
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Alice: hi  ", 3000)) << "spaces at the end";
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Alice : hi", 4000)) << "a space after the name";
  EXPECT_EQ("> Echo: max 60m, hidden 3", cmd(f, "filter echo"));
  EXPECT_EQ("> Echo: max 60m, hidden 3", cmd(f, "filter stats echo"));
}

TEST(CompanionFilterEcho, LeavesOtherMessagesAlone) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 0));
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Bob: hi", 0)) << "another sender";
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi!", 0)) << "another text";
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: h i", 0)) << "a space inside the text";
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 0, 0x0101)) << "another channel";
}

TEST(CompanionFilterEcho, ShowsARepeatedMessageOncePerWindow) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  uint32_t start = 0xFFFFFFFFUL - 30 * MINUTE_MS;   // millis() wraps halfway
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Bot: weather", start));
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Bot: weather", start + 59 * MINUTE_MS));
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Bot: weather", start + 60 * MINUTE_MS));
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Bot: weather", start + 61 * MINUTE_MS));
}

TEST(CompanionFilterEcho, AMessageThatARuleHidDoesNotHideTheRealOne) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  cmd(f, "filter text add \\s\\s$");
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Alice: hi  ", 0));
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 1));
}

TEST(CompanionFilterEcho, AMessageThatASignatureHidIsNotRemembered) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  cmd(f, "filter sig add sender=Alice text=hi");
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Alice: hi", 0));
  cmd(f, "filter sig remove 1");
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 1));
  EXPECT_EQ("> Echo: max 60m, hidden 0", cmd(f, "filter echo"));
}

TEST(CompanionFilterEcho, AnEchoDoesNotUseUpAThrottle) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  cmd(f, "filter sender add Bot* 300");
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Bot1: weather", 1000));
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Bot1: weather", 302000));
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Bot1: storm", 310000));
}

TEST(CompanionFilterEcho, AnOldMessageIsGoneBeforeTheClockWraps) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  hear(f, "Bot: test", 1000);
  hear(f, "Alice: hi", 61 * MINUTE_MS);
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Bot: test", 2000)) << "49.7 days later";
}

TEST(CompanionFilterEcho, AppliesToAllowedSendersToo) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  cmd(f, "filter sender add *");
  cmd(f, "filter allow add Alice");
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 0));
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Alice: hi", 1));
}

TEST(CompanionFilterEcho, TheOldestMessageMakesRoom) {
  CompanionFilter f;
  cmd(f, "filter on");
  cmd(f, "filter echo 60");
  for (int i = 0; i <= FILTER_ECHO_COUNT; i++) hear(f, ("Alice: " + std::to_string(i)).c_str(), i);
  EXPECT_EQ(CFilterVerdict::HIDE, hear(f, "Alice: 1", 1000));
  EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: 0", 1000));
}

TEST(CompanionFilterEcho, Cli) {
  CompanionFilter f;
  bool changed = false;
  EXPECT_EQ("> Filter: OK", cmd(f, "filter echo 1440", &changed));
  EXPECT_TRUE(changed);
  for (const char* bad : { "filter echo 1441", "filter echo x", "filter echo -1" }) {
    EXPECT_EQ("> Filter: error <minutes> range is 1-1440, or off", cmd(f, bad, &changed)) << bad;
    EXPECT_FALSE(changed);
  }
  EXPECT_EQ(1440, f.prefs().echo_mins);
  cmd(f, "filter echo off");
  EXPECT_EQ(0, f.prefs().echo_mins);
}

TEST(CompanionFilterEcho, ForgetsWhenItIsSwitchedOffOrReset) {
  for (const char* off : { "filter echo off", "filter reset" }) {
    CompanionFilter f;
    cmd(f, "filter on");
    cmd(f, "filter echo 60");
    hear(f, "Alice: hi", 0);
    cmd(f, off);
    cmd(f, "filter on");
    cmd(f, "filter echo 60");
    EXPECT_EQ(CFilterVerdict::PASS, hear(f, "Alice: hi", 1)) << off;
  }
}

TEST(CompanionFilterEcho, IsSavedOnlyWhenOn) {
  CompanionFilter a, b;
  MemStream off, on;
  ASSERT_TRUE(a.prefs().saveSerial(off));
  EXPECT_EQ(std::string::npos, off.str().find("echo"));
  cmd(a, "filter echo 60");
  ASSERT_TRUE(a.prefs().saveSerial(on));
  ASSERT_TRUE(b.prefs().loadSerial(on));
  EXPECT_EQ(60, b.prefs().echo_mins);
  b.prefs().echo_mins = 5000;
  b.prefs().sanitize();
  EXPECT_EQ(FILTER_ECHO_MAX_MINS, b.prefs().echo_mins);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
