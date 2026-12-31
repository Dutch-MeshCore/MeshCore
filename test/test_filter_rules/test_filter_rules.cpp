#include <gtest/gtest.h>

#include <cstring>
#include <string>

// Header-only sender/text rule engine of the repeater packet filter: group
// text parsing, pattern matching and the ordered first-match evaluation with
// per-rule throttle budgets and probabilistic dosing. Pure functions, so they
// run on `native`.
#include "../../examples/simple_repeater/ChannelKey.h"
#include "../../examples/simple_repeater/SenderRules.h"

// Builds a decrypted GRP_TXT plaintext: 4-byte timestamp, 1 flags byte
// (txt_type << 2), then "Sender: text".
static int plaintext(uint8_t* buf, const char* body, uint8_t txt_type = 0) {
  buf[0] = 0x78; buf[1] = 0x56; buf[2] = 0x34; buf[3] = 0x12;
  buf[4] = (uint8_t)(txt_type << 2);
  size_t n = strlen(body);
  memcpy(buf + 5, body, n);
  return (int)(5 + n);
}

static std::string str(const char* s, size_t n) { return std::string(s, n); }

// ---- parsing -------------------------------------------------------------------

TEST(FilterRulesParse, SplitsSenderAndTextAtTheFirstColonSpace) {
  uint8_t buf[80];
  int len = plaintext(buf, "SpamBot: BEACON 123: go");
  FilterRules::GroupText gt;

  ASSERT_TRUE(FilterRules::parseGroupText(buf, len, &gt));

  EXPECT_EQ("SpamBot", str(gt.sender, gt.sender_len));
  EXPECT_EQ("BEACON 123: go", str(gt.text, gt.text_len));
}

TEST(FilterRulesParse, RejectsNonPlainTextAndMalformedBodies) {
  uint8_t buf[80];
  FilterRules::GroupText gt;

  EXPECT_FALSE(FilterRules::parseGroupText(buf, plaintext(buf, "SpamBot: hi", 1), &gt)) << "not plain text";
  EXPECT_FALSE(FilterRules::parseGroupText(buf, plaintext(buf, "no separator"), &gt));
  EXPECT_FALSE(FilterRules::parseGroupText(buf, plaintext(buf, ": empty sender"), &gt));
  EXPECT_FALSE(FilterRules::parseGroupText(buf, 4, &gt)) << "too short";
  EXPECT_FALSE(FilterRules::parseGroupText(nullptr, 20, &gt));
}

TEST(FilterRulesParse, AcceptsAnEmptyTextAfterTheSeparator) {
  uint8_t buf[80];
  int len = plaintext(buf, "Alice: ");
  FilterRules::GroupText gt;

  ASSERT_TRUE(FilterRules::parseGroupText(buf, len, &gt));

  EXPECT_EQ("Alice", str(gt.sender, gt.sender_len));
  EXPECT_EQ(0u, gt.text_len);
}

// ---- matching ------------------------------------------------------------------

TEST(FilterRulesMatch, NameIsExactUnlessThePatternEndsWithAStar) {
  EXPECT_TRUE(FilterRules::matchName("SpamBot", "SpamBot", 7));
  EXPECT_FALSE(FilterRules::matchName("SpamBot", "SpamBot2", 8));
  EXPECT_FALSE(FilterRules::matchName("SpamBot", "spambot", 7)) << "case-sensitive";
  EXPECT_TRUE(FilterRules::matchName("Spam*", "SpamBot2", 8));
  EXPECT_FALSE(FilterRules::matchName("Spam*", "MySpam", 6));
  EXPECT_TRUE(FilterRules::matchName("*", "Anyone", 6)) << "lone star matches every sender";
  EXPECT_FALSE(FilterRules::matchName("", "Anyone", 6)) << "empty pattern never matches";
}

TEST(FilterRulesMatch, TextIsSubstringUnlessAnchoredWithACaret) {
  EXPECT_TRUE(FilterRules::matchText("BEACON", "hello BEACON 123", 16));
  EXPECT_FALSE(FilterRules::matchText("beacon", "hello BEACON 123", 16)) << "case-sensitive";
  EXPECT_TRUE(FilterRules::matchText("^BEACON", "BEACON 123", 10));
  EXPECT_FALSE(FilterRules::matchText("^BEACON", "hello BEACON", 12));
  EXPECT_FALSE(FilterRules::matchText("BEACON", "BEACO", 5)) << "pattern longer than text";
  EXPECT_FALSE(FilterRules::matchText("", "anything", 8));
}

// ---- evaluation ------------------------------------------------------------------

static SenderRule rule(const char* name, uint16_t secs = 0, uint8_t prob = 100) {
  SenderRule r;
  memset(&r, 0, sizeof(r));
  strncpy(r.name, name, sizeof(r.name) - 1);
  r.secs = secs;
  r.prob = prob;
  return r;
}

struct Eval {
  uint32_t last_pass[FILTER_SENDER_RULES] = {};
  uint32_t passes[FILTER_SENDER_RULES] = {};

  int run(const SenderRule* rules, int count, const char* sender, uint32_t now_ms, uint8_t rnd100 = 0) {
    size_t n = strlen(sender);
    return FilterRules::evaluate(rules, count, now_ms, rnd100, last_pass, passes,
                                 [&](const SenderRule& r) { return FilterRules::matchName(r.name, sender, n); });
  }
};

TEST(FilterRulesEvaluate, FirstMatchingBlockRuleDropsAndReportsItsSlot) {
  SenderRule rules[3] = { rule("Alice"), rule("Bot*"), rule("Bot1") };
  Eval e;

  EXPECT_EQ(1, e.run(rules, 3, "Bot1", 1000));
  EXPECT_EQ(-1, e.run(rules, 3, "Carol", 1000));
}

TEST(FilterRulesEvaluate, SkipsEmptySlots) {
  SenderRule rules[3] = { rule(""), rule(""), rule("Bob") };
  Eval e;

  EXPECT_EQ(2, e.run(rules, 3, "Bob", 1000));
}

TEST(FilterRulesEvaluate, ThrottleLetsOneMatchPerWindowThroughAndDropsTheExcess) {
  SenderRule rules[1] = { rule("Bob", 60) };
  Eval e;

  EXPECT_EQ(-1, e.run(rules, 1, "Bob", 1000)) << "first match after boot is a free pass";
  EXPECT_EQ(0, e.run(rules, 1, "Bob", 1000 + 30000)) << "inside the window: dropped";
  EXPECT_EQ(0, e.run(rules, 1, "Bob", 1000 + 59999));
  EXPECT_EQ(-1, e.run(rules, 1, "Bob", 1000 + 60000)) << "window elapsed: passes again";
  EXPECT_EQ(0, e.run(rules, 1, "Bob", 1000 + 60001)) << "the pass started a new window";

  EXPECT_EQ(2u, e.passes[0]);
}

TEST(FilterRulesEvaluate, OverRateFiringsDoNotExtendTheWindow) {
  SenderRule rules[1] = { rule("Bob", 10) };
  Eval e;
  ASSERT_EQ(-1, e.run(rules, 1, "Bob", 5000));
  for (uint32_t t = 5100; t < 15000; t += 100) ASSERT_EQ(0, e.run(rules, 1, "Bob", t));

  EXPECT_EQ(-1, e.run(rules, 1, "Bob", 15000)) << "exactly one pass per window however hard it is pushed";
}

TEST(FilterRulesEvaluate, AThrottledPassStepsAsideSoALaterRuleStillDecides) {
  SenderRule rules[2] = { rule("Bob", 60), rule("*") };
  Eval e;

  EXPECT_EQ(1, e.run(rules, 2, "Bob", 1000)) << "Bob's free pass falls through to the catch-all block";
  EXPECT_EQ(1u, e.passes[0]);
}

TEST(FilterRulesEvaluate, ProbabilityDecidesOnlyThatShareOfMatches) {
  SenderRule rules[1] = { rule("Bob", 0, 30) };
  Eval e;

  EXPECT_EQ(0, e.run(rules, 1, "Bob", 1000, 0)) << "roll 0 < 30: rule decides";
  EXPECT_EQ(0, e.run(rules, 1, "Bob", 1000, 29));
  EXPECT_EQ(-1, e.run(rules, 1, "Bob", 1000, 30)) << "roll 30 >= 30: rule steps aside";
  EXPECT_EQ(-1, e.run(rules, 1, "Bob", 1000, 99));
}

TEST(FilterRulesEvaluate, AFailedRollNeverTouchesTheThrottleBudget) {
  SenderRule rules[1] = { rule("Bob", 60, 50) };
  Eval e;

  EXPECT_EQ(-1, e.run(rules, 1, "Bob", 1000, 99)) << "failed roll: stepped aside";
  EXPECT_EQ(0u, e.passes[0]);
  EXPECT_EQ(-1, e.run(rules, 1, "Bob", 1001, 0)) << "passed roll: this is the free pass";
  EXPECT_EQ(1u, e.passes[0]);
  EXPECT_EQ(0, e.run(rules, 1, "Bob", 1002, 0));
}

TEST(FilterRulesEvaluate, ThrottleSurvivesMillisWrapAround) {
  SenderRule rules[1] = { rule("Bob", 60) };
  Eval e;
  ASSERT_EQ(-1, e.run(rules, 1, "Bob", 0xFFFFFFFFu - 1000));

  EXPECT_EQ(0, e.run(rules, 1, "Bob", 500)) << "1500 ms later, across the wrap, still inside the window";
  EXPECT_EQ(-1, e.run(rules, 1, "Bob", 60000));
}

// ---- rule parsing from CLI arguments ---------------------------------------------

TEST(FilterRulesArgs, ParsesOptionalSecondsAndProbability) {
  uint16_t secs = 99;
  uint8_t prob = 0;

  EXPECT_TRUE(FilterRules::parseArgs(nullptr, nullptr, &secs, &prob));
  EXPECT_EQ(0, secs);
  EXPECT_EQ(100, prob);

  EXPECT_TRUE(FilterRules::parseArgs("60", nullptr, &secs, &prob));
  EXPECT_EQ(60, secs);
  EXPECT_EQ(100, prob);

  EXPECT_TRUE(FilterRules::parseArgs("0", "35", &secs, &prob));
  EXPECT_EQ(0, secs);
  EXPECT_EQ(35, prob);
}

TEST(FilterRulesArgs, RejectsOutOfRangeValues) {
  uint16_t secs;
  uint8_t prob;

  EXPECT_FALSE(FilterRules::parseArgs("65536", nullptr, &secs, &prob));
  EXPECT_FALSE(FilterRules::parseArgs("-1", nullptr, &secs, &prob));
  EXPECT_FALSE(FilterRules::parseArgs("abc", nullptr, &secs, &prob));
  EXPECT_FALSE(FilterRules::parseArgs("60", "0", &secs, &prob)) << "0% is a disabled rule; use remove";
  EXPECT_FALSE(FilterRules::parseArgs("60", "101", &secs, &prob));
}

// ---- extended patterns -----------------------------------------------------------

static bool name(const char* pat, const char* s) { return FilterRules::matchName(pat, s, strlen(s)); }
static bool text(const char* pat, const char* s) { return FilterRules::matchText(pat, s, strlen(s)); }

TEST(FilterPatterns, PlainPatternsKeepTheirMeaning) {
  EXPECT_FALSE(FilterRules::isExtended("Spam*"));
  EXPECT_FALSE(FilterRules::isExtended("^BEACON"));
  EXPECT_FALSE(FilterRules::isExtended("www.spam.nl"));
  EXPECT_FALSE(FilterRules::isExtended("buy now!"));
  EXPECT_TRUE(text("www.spam.nl", "go to www.spam.nl"));
  EXPECT_FALSE(text("www.spam.nl", "go to wwwXspamXnl")) << "a lone '.' stays literal";
  EXPECT_TRUE(name("Bot?", "Bot?"));
  EXPECT_FALSE(name("Bot?", "Bot1"));
  EXPECT_TRUE(text("a*b", "xa*by")) << "a '*' inside a text pattern stays literal";
}

TEST(FilterPatterns, CharacterClasses) {
  EXPECT_TRUE(name("Bot[0-9]", "Bot7"));
  EXPECT_FALSE(name("Bot[0-9]", "BotX"));
  EXPECT_FALSE(name("Bot[0-9]", "Bot77")) << "a sender pattern is matched whole";
  EXPECT_TRUE(name("[A-Z]bot", "Qbot"));
  EXPECT_TRUE(name("Bot[^0-9]", "BotX"));
  EXPECT_FALSE(name("Bot[^0-9]", "Bot3"));
  EXPECT_TRUE(name("x[-_]y", "x-y")) << "a leading '-' is a member";
  EXPECT_TRUE(name("x[a-]y", "x-y")) << "a trailing '-' is a member";
  EXPECT_TRUE(name("x[]]y", "x]y")) << "a ']' right after '[' is a member";
  EXPECT_TRUE(text("[Bb]uy", "please buy"));
}

TEST(FilterPatterns, Counts) {
  EXPECT_TRUE(name("Bot[0-9]{3}", "Bot123"));
  EXPECT_FALSE(name("Bot[0-9]{3}", "Bot12"));
  EXPECT_FALSE(name("Bot[0-9]{3}", "Bot1234"));
  EXPECT_TRUE(name("Bot[0-9]{1,3}", "Bot1"));
  EXPECT_TRUE(name("Bot[0-9]{1,3}", "Bot123"));
  EXPECT_FALSE(name("Bot[0-9]{1,3}", "Bot"));
  EXPECT_TRUE(name("Bot[0-9]{2,}", "Bot123456"));
  EXPECT_TRUE(name("ab{2}c", "abbc"));
  EXPECT_TRUE(text("BEACON.{0,8}#", "BEACON 1234 #"));
  EXPECT_FALSE(text("BEACON.{0,3}#", "BEACON 1234 #"));
  EXPECT_TRUE(name("Bot[0-9]{0,3}x*", "Bot12xyz")) << "a trailing '*' still makes a prefix";
}

TEST(FilterPatterns, EndAnchor) {
  EXPECT_TRUE(text("!!!$", "buy now!!!"));
  EXPECT_FALSE(text("!!!$", "!!! buy now"));
  EXPECT_TRUE(text("^ping$", "ping"));
  EXPECT_FALSE(text("^ping$", "ping me"));
  EXPECT_TRUE(text("costs 5\\$", "costs 5$ only")) << "an escaped '$' is literal";
  EXPECT_TRUE(text("5$ off", "get 5$ off")) << "a '$' not at the end is literal";
}

TEST(FilterPatterns, Alternation) {
  EXPECT_TRUE(text("buy|sell", "we sell stuff"));
  EXPECT_TRUE(text("buy|sell", "buy it"));
  EXPECT_FALSE(text("buy|sell", "rent it"));
  EXPECT_TRUE(text("^ping$|^test$", "test"));
  EXPECT_FALSE(text("^ping$|^test$", "a test"));
  EXPECT_TRUE(name("Spam*|Bot[0-9]", "SpamKing"));
  EXPECT_TRUE(name("Spam*|Bot[0-9]", "Bot4"));
  EXPECT_FALSE(name("Spam*|Bot[0-9]", "Alice"));
  EXPECT_TRUE(text("[|]", "a|b")) << "a '|' inside a class is a member";
  EXPECT_TRUE(text("a\\|b", "a|b")) << "an escaped '|' is literal";
}

TEST(FilterPatterns, Escapes) {
  EXPECT_TRUE(name("Bob\\*", "Bob*")) << "an escaped trailing '*' is literal";
  EXPECT_FALSE(name("Bob\\*", "Bobby"));
  EXPECT_TRUE(text("\\[x\\]", "say [x]"));
  EXPECT_TRUE(text("a\\{2}", "a{2}"));
}

TEST(FilterPatterns, SpaceEscape) {
  // the CLI splits at spaces, so `\s` is the only way to put one in a pattern
  EXPECT_TRUE(text("koop\\snu", "koop nu goedkoop"));
  EXPECT_TRUE(text("koop\\snu", "koop\tnu")) << "a tab counts as a space";
  EXPECT_FALSE(text("koop\\snu", "koopsnu")) << "`\\s` is no longer a literal 's'";
  EXPECT_FALSE(text("koop\\snu", "koopnu"));
  EXPECT_TRUE(text("koop\\s{1,3}nu", "koop   nu")) << "`\\s` takes a count";
  EXPECT_TRUE(name("Spam\\s", "Spam ")) << "a sender ending in a space";
  EXPECT_FALSE(name("Spam\\s", "Spam"));
  EXPECT_TRUE(name(".{0,64}\\s", "Anyone ")) << "any sender ending in a space";
  EXPECT_FALSE(name(".{0,64}\\s", "Anyone"));
  EXPECT_TRUE(text("\\s$", "trailing ")) << "end anchor after `\\s`";
  EXPECT_TRUE(text("a[\\s_]b", "a b"));
  EXPECT_TRUE(text("a[\\s_]b", "a_b"));
  EXPECT_FALSE(text("a[^\\s]b", "a b")) << "`\\s` inside a negated class";
  EXPECT_TRUE(text("a[^\\s]b", "axb"));
  EXPECT_TRUE(text("a\\\\s", "a\\s")) << "an escaped backslash before s stays literal";
  EXPECT_TRUE(FilterRules::validPattern("koop\\snu\\s"));
}

// The CLI splits a command on spaces, so a pattern can never hold a literal
// space: `\s` is the only way to match one.
TEST(FilterPatterns, WhitespaceEscape) {
  EXPECT_TRUE(FilterRules::isExtended("\\s"));
  EXPECT_TRUE(name(".{0,64}\\s", "Spammer ")) << "a name ending in a space";
  EXPECT_TRUE(name(".{0,64}\\s", "Tab\t"));
  EXPECT_TRUE(name(".{0,64}\\s", "Newline\n")) << "line breaks count as whitespace too";
  EXPECT_TRUE(name(".{0,64}\\s", "Return\r"));
  EXPECT_FALSE(name(".{0,64}\\s", "Spammer"));
  EXPECT_FALSE(name(".{0,64}\\s", "s")) << "\\s is no longer a literal 's'";
  EXPECT_FALSE(name(".{0,64}\\s", "Ren\xC3\xA9")) << "multi-byte endings are not whitespace";
  EXPECT_TRUE(name("\\s*", " Leading")) << "a name starting with a space";
  EXPECT_FALSE(name("\\s*", "Leading"));
  EXPECT_TRUE(name("Mr\\sX", "Mr X"));
  EXPECT_TRUE(text("hello\\sworld", "say hello world"));
  EXPECT_TRUE(text("\\s{3}", "a   b")) << "\\s takes a count";
  EXPECT_FALSE(text("\\s{3}", "a  b"));
  EXPECT_TRUE(text("@\\[.{1,32}\\s\\]", "@[Spammer ] hi")) << "a mention of such a name";
  EXPECT_FALSE(text("@\\[.{1,32}\\s\\]", "@[Spammer] hi"));
  EXPECT_TRUE(text("\\s$", "trailing ")) << "text ending in whitespace";
  EXPECT_FALSE(text("\\s$", "no trailing"));
  EXPECT_TRUE(text("a[\\s_]b", "a b"))  << "\\s inside a class";
  EXPECT_TRUE(text("a[\\s_]b", "a_b"));
  EXPECT_FALSE(text("a[\\s_]b", "asb"));
  EXPECT_TRUE(name("x[^\\s]y", "xzy")) << "\\s inside a negated class";
  EXPECT_FALSE(name("x[^\\s]y", "x y"));
  EXPECT_TRUE(text("a\\\\s", "a\\s")) << "an escaped backslash before 's' stays literal";
  EXPECT_TRUE(FilterRules::validPattern(".{0,64}\\s"));
  EXPECT_TRUE(FilterRules::validPattern("[\\s]"));
}

TEST(FilterPatterns, Validation) {
  EXPECT_TRUE(FilterRules::validPattern("plain text"));
  EXPECT_TRUE(FilterRules::validPattern("Bot[0-9]{1,3}*"));
  EXPECT_TRUE(FilterRules::validPattern("^a|b$"));
  EXPECT_FALSE(FilterRules::validPattern("Bot[0-9")) << "unclosed class";
  EXPECT_FALSE(FilterRules::validPattern("a{2")) << "unclosed count";
  EXPECT_FALSE(FilterRules::validPattern("a{3,1}")) << "max below min";
  EXPECT_FALSE(FilterRules::validPattern("a{0}"));
  EXPECT_FALSE(FilterRules::validPattern("a{99}")) << "past the count limit";
  EXPECT_FALSE(FilterRules::validPattern("{2}")) << "nothing to count";
  EXPECT_FALSE(FilterRules::validPattern("a||b")) << "empty alternative";
  EXPECT_TRUE(FilterRules::validPattern("x\\")) << "a trailing backslash is literal";
  EXPECT_TRUE(text("quoted\\", "say quoted\\ now"));
  EXPECT_FALSE(FilterRules::validPattern(""));

  SenderRule rules[2] = {};
  EXPECT_FALSE(FilterRules::addRule(rules, 2, "Bot[0-9", 0, 100)) << "addRule refuses a broken pattern";
  EXPECT_TRUE(FilterRules::addRule(rules, 2, "Bot[0-9]", 0, 100));
}

TEST(FilterPatterns, ABrokenPatternNeverMatches) {
  EXPECT_FALSE(name("Bot[0-9", "Bot[0-9"));
  EXPECT_FALSE(text("a{2", "a{2"));
}

TEST(FilterPatterns, StepBudgetStopsRunawayBacktracking) {
  // Nested counts over a long text that never ends in 'x': without a budget
  // this backtracks combinatorially. With it the match gives up quickly.
  std::string s(150, 'a');
  const char* pat = "a{0,9}a{0,9}a{0,9}x";   // 19 chars, fits a text rule
  ASSERT_TRUE(FilterRules::validPattern(pat));
  EXPECT_FALSE(FilterRules::matchText(pat, s.c_str(), s.size()));
  // and the same budget still finds an honest match on the same input
  std::string t = s + "x";
  EXPECT_TRUE(FilterRules::matchText("a{3}x$", t.c_str(), t.size()));
}

// ---- allow exceptions ------------------------------------------------------------

TEST(FilterAllow, AddFindRemove) {
  AllowRule rules[FILTER_ALLOW_COUNT] = {};
  EXPECT_TRUE(FilterRules::addAllow(rules, FILTER_ALLOW_COUNT, "Alice", 0x11, false));
  EXPECT_TRUE(FilterRules::addAllow(rules, FILTER_ALLOW_COUNT, "Bot[0-9]", 0, true));
  EXPECT_FALSE(FilterRules::addAllow(rules, FILTER_ALLOW_COUNT, "Alice", 0x11, false)) << "duplicate";
  EXPECT_TRUE(FilterRules::addAllow(rules, FILTER_ALLOW_COUNT, "Alice", 0x22, false)) << "same sender, other channel";
  EXPECT_FALSE(FilterRules::addAllow(rules, FILTER_ALLOW_COUNT, "Bot[0", 0, true)) << "broken pattern";

  EXPECT_EQ(0, FilterRules::findAllow(rules, FILTER_ALLOW_COUNT, 0x11, "Alice", 5));
  EXPECT_EQ(2, FilterRules::findAllow(rules, FILTER_ALLOW_COUNT, 0x22, "Alice", 5));
  EXPECT_EQ(-1, FilterRules::findAllow(rules, FILTER_ALLOW_COUNT, 0x33, "Alice", 5)) << "not on that channel";
  EXPECT_EQ(1, FilterRules::findAllow(rules, FILTER_ALLOW_COUNT, 0x33, "Bot7", 4)) << "any channel";

  EXPECT_EQ(-1, FilterRules::removeAllow(rules, FILTER_ALLOW_COUNT, "Alice", 0, true)) << "scope must match";
  EXPECT_EQ(0, FilterRules::removeAllow(rules, FILTER_ALLOW_COUNT, "Alice", 0x11, false));
  EXPECT_EQ(-1, FilterRules::findAllow(rules, FILTER_ALLOW_COUNT, 0x11, "Alice", 5));
}

// ---- CLI parsers -------------------------------------------------------------------

TEST(ChannelKeyParse, AcceptsOnly128Or256BitHex) {
  uint8_t key[32];
  EXPECT_EQ(16, ChannelKey::parseHex("8b3387e9c5cdea6ac9e5edbaa115cd72", key));
  EXPECT_EQ(0x8B, key[0]);
  EXPECT_EQ(0x72, key[15]);
  EXPECT_EQ(0, key[16]) << "zero-padded";
  EXPECT_EQ(32, ChannelKey::parseHex("00112233445566778899AABBCCDDEEFF00112233445566778899aabbccddeeff", key));
  EXPECT_EQ(0xFF, key[31]);
  EXPECT_EQ(0, ChannelKey::parseHex("8b3387e9", key)) << "too short";
  EXPECT_EQ(0, ChannelKey::parseHex("8b3387e9c5cdea6ac9e5edbaa115cd7g", key)) << "not hex";
  EXPECT_EQ(0, ChannelKey::parseHex("8b3387e9c5cdea6ac9e5edbaa115cd72a", key)) << "odd length";
  EXPECT_EQ(0, ChannelKey::parseHex(nullptr, key));
}

TEST(SnrGateParse, DecibelsInQuarterSteps) {
  int8_t q;
  ASSERT_TRUE(SnrGate::parse("-7.5", &q));
  EXPECT_EQ(-30, q);
  ASSERT_TRUE(SnrGate::parse("4.25", &q));
  EXPECT_EQ(17, q);
  ASSERT_TRUE(SnrGate::parse("0", &q));
  EXPECT_EQ(0, q);
  ASSERT_TRUE(SnrGate::parse("-7.1", &q));
  EXPECT_EQ(-29, q) << "rounded down: -7.25";
  ASSERT_TRUE(SnrGate::parse("-30", &q));
  EXPECT_EQ(-120, q);
  ASSERT_TRUE(SnrGate::parse("+20", &q));
  EXPECT_EQ(80, q);
  ASSERT_TRUE(SnrGate::parse("off", &q));
  EXPECT_EQ(FILTER_SNR_OFF, q);
  EXPECT_FALSE(SnrGate::parse("-31", &q));
  EXPECT_FALSE(SnrGate::parse("21", &q));
  EXPECT_FALSE(SnrGate::parse("abc", &q));
  EXPECT_FALSE(SnrGate::parse("-", &q));
  EXPECT_FALSE(SnrGate::parse("5.", &q));
  EXPECT_FALSE(SnrGate::parse("5.123", &q));
  EXPECT_FALSE(SnrGate::parse("", &q));
}

TEST(SnrGateFormat, PrintsQuarterDecibels) {
  char buf[12];
  SnrGate::format(buf, sizeof(buf), -30); EXPECT_STREQ("-7.5", buf);
  SnrGate::format(buf, sizeof(buf), 17);  EXPECT_STREQ("4.25", buf);
  SnrGate::format(buf, sizeof(buf), -1);  EXPECT_STREQ("-0.25", buf);
  SnrGate::format(buf, sizeof(buf), 8);   EXPECT_STREQ("2", buf);
}

TEST(SnrGate, DropsOnlyBelowTheMinimum) {
  EXPECT_FALSE(SnrGate::tooWeak(-120, FILTER_SNR_OFF)) << "off";
  EXPECT_TRUE(SnrGate::tooWeak(-31, -30));
  EXPECT_FALSE(SnrGate::tooWeak(-30, -30)) << "at the minimum is enough";
  EXPECT_FALSE(SnrGate::tooWeak(10, -30));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
