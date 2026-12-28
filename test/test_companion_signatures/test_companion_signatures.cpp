#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "../../examples/companion_radio/CompanionFilter.h"

static const uint32_t NOW = 1790000000UL;

// As in the tests of the filter itself.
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

static std::string cmd(CompanionFilter& f, const std::string& line, bool* changed = nullptr) {
  char reply[CFILTER_REPLY_SIZE + 1];
  memset(reply, 'X', sizeof(reply));
  bool c = f.handleCommand(line.c_str(), reply, NOW);
  EXPECT_EQ('X', reply[CFILTER_REPLY_SIZE]) << "past the end of the reply";
  if (changed) *changed = c;
  return reply;
}

// A channel message that came over a route of 2-byte hashes.
static CFilterVerdict judge(CompanionFilter& f, const char* body, std::initializer_list<uint16_t> route = {}) {
  mesh::Packet p;
  memset(&p, 0, sizeof(p));
  p.header = (uint8_t)((PAYLOAD_TYPE_GRP_TXT << PH_TYPE_SHIFT) | ROUTE_TYPE_FLOOD);
  p.setPathHashSizeAndCount(2, (uint8_t)route.size());
  int at = 0;
  for (uint16_t hash : route) { p.path[at++] = hash >> 8; p.path[at++] = (uint8_t)hash; }
  uint8_t data[200] = {0};
  memcpy(data, &NOW, 4);
  memcpy(&data[5], body, strlen(body));
  return f.checkGroupText(data, 5 + (int)strlen(body), NOW, 1000, 0, &p);
}

static void on(CompanionFilter& f, const char* conditions) {
  cmd(f, "filter on");
  ASSERT_EQ("> Filter: signature 1 added", cmd(f, std::string("filter sig add ") + conditions));
}

TEST(Signature, HidesOnlyWhenEveryConditionMatches) {
  CompanionFilter f;
  on(f, "sender=Win* text=prize path=A1 hops=2-4");
  EXPECT_TRUE(f.wantsGroupText());
  EXPECT_EQ(CFilterVerdict::HIDE, judge(f, "Winner: your prize", {0xB200, 0xA1C3}));
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Alice: your prize", {0xB200, 0xA1C3}));
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Winner: hello", {0xB200, 0xA1C3}));
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Winner: your prize", {0xB200, 0xB2C3}));
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Winner: your prize", {0xA1C3}));
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Winner: your prize", {0xA1C3, 1, 2, 3, 4}));
}

TEST(Signature, OneConditionIsEnough) {
  CompanionFilter f;
  on(f, "hops=0");
  EXPECT_EQ(CFilterVerdict::HIDE, judge(f, "Alice: hi"));
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Alice: hi", {1}));
}

TEST(Signature, FollowsPathFirst) {
  CompanionFilter f;
  on(f, "text=hi path=A1C3");
  EXPECT_EQ(CFilterVerdict::HIDE, judge(f, "Alice: hi", {0xB200, 0xA1C3}));
  cmd(f, "filter path first 1");
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Alice: hi", {0xB200, 0xA1C3}));
}

TEST(Signature, WithoutARouteAConditionOnItDoesNotMatch) {
  CompanionFilter f;
  on(f, "text=hi hops=0-63");
  uint8_t data[] = "\0\0\0\0\0A: hi";
  memcpy(data, &NOW, 4);
  EXPECT_EQ(CFilterVerdict::PASS, f.checkGroupText(data, 10, NOW, 1000, 0));
}

TEST(Signature, OffAllowedAndDryRun) {
  CompanionFilter f;
  on(f, "text=hi");
  cmd(f, "filter allow add Alice");
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Alice: hi"));
  EXPECT_EQ(CFilterVerdict::HIDE, judge(f, "Bob: hi"));
  cmd(f, "filter dryrun on");
  EXPECT_EQ(CFilterVerdict::PASS, f.enforced(judge(f, "Bob: hi")));
  EXPECT_EQ("> 2 text=hi", cmd(f, "filter sig get 1"));
  EXPECT_EQ("1: 2", cmd(f, "filter stats sig"));
  cmd(f, "filter off");
  EXPECT_FALSE(f.wantsGroupText());
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, "Bob: hi"));
}

TEST(SignatureCli, AddGetListRemove) {
  CompanionFilter f;
  bool changed;
  EXPECT_EQ("None", cmd(f, "filter sig list"));
  EXPECT_EQ("None", cmd(f, "filter stats sig"));
  // In any order, with any number of spaces.
  EXPECT_EQ("> Filter: signature 1 added", cmd(f, "filter sig  add hops=3-3  path=a1b2 text=buy\\snow sender=Bot*", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("> 0 sender=Bot* text=buy\\snow path=A1B2 hops=3", cmd(f, "filter sig get 1", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("Failed", cmd(f, "filter sig add sender=Bot* text=buy\\snow path=A1B2 hops=3", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: signature 2 added", cmd(f, "filter sig add text=a=b"));
  EXPECT_EQ("1 sender=Bot* text=buy\\snow path=A1B2 hops=3, 2 text=a=b", cmd(f, "filter sig list"));
  EXPECT_EQ("> Filter: signature 1 removed", cmd(f, "filter sig remove 1", &changed));
  EXPECT_TRUE(changed);
  EXPECT_EQ("Failed", cmd(f, "filter sig remove 1"));
  EXPECT_EQ("> empty", cmd(f, "filter sig get 1"));
  EXPECT_EQ("2 text=a=b", cmd(f, "filter sig list")) << "the others keep their number";
}

TEST(SignatureCli, SaysWhatIsWrong) {
  CompanionFilter f;
  const std::string help = Signatures::HELP;
  for (const char* line : {"filter sig", "filter sig add", "filter sig what", "filter sig get", "filter sig add sender", "filter sig add sender=",
                           "filter sig add who=me", "filter sig add text=a text=b"}) EXPECT_EQ(help, cmd(f, line)) << line;
  EXPECT_EQ("> Filter: error sender max 15 chars", cmd(f, "filter sig add sender=1234567890123456"));
  EXPECT_EQ("> Filter: error text max 23 chars", cmd(f, "filter sig add text=123456789012345678901234"));
  EXPECT_EQ("> Filter: error bad <pattern> syntax", cmd(f, "filter sig add text=[a"));
  EXPECT_EQ("> Filter: error path prefix is 2-8 hex digits", cmd(f, "filter sig add path=XY"));
  for (const char* hops : {"64", "3-1", "-3", "3-", "a", "1000", "1-2-3"})
    EXPECT_EQ("> Filter: error hops is 0-63, or a range such as 0-3", cmd(f, std::string("filter sig add hops=") + hops)) << hops;
  for (const char* n : {"0", "9", "x"}) EXPECT_EQ("> Filter: error <n> range is 1-8", cmd(f, std::string("filter sig get ") + n)) << n;
  EXPECT_EQ("None", cmd(f, "filter sig list")) << "nothing was added";
  std::string long_line = "filter sig add text=hi " + std::string(200, 'x');
  EXPECT_EQ("> Filter: error command too long", cmd(f, long_line));
}

TEST(SignatureCli, EightLongOnesComeInWholePieces) {
  CompanionFilter f;
  for (int i = 1; i <= 8; i++) {
    EXPECT_EQ("> Filter: signature " + std::to_string(i) + " added",
              cmd(f, "filter sig add sender=12345678901234" + std::to_string(i) + " text=12345678901234567890123 path=A1B2C3D4 hops=10-63"));
  }
  EXPECT_EQ("Failed", cmd(f, "filter sig add text=nine"));
  int seen = 0, from = 1;
  for (int turns = 0; from > 0 && turns < 10; turns++) {
    std::string page = cmd(f, "filter sig list " + std::to_string(from));
    for (size_t at = 0; (at = page.find("hops=10-63", at)) != std::string::npos; at++) seen++;
    size_t more = page.find(", more: ");
    from = more == std::string::npos ? 0 : std::stoi(page.substr(more + 8));
  }
  EXPECT_EQ(0, from);
  EXPECT_EQ(8, seen);
}

TEST(SignaturePrefs, RoundTripAndReset) {
  CompanionFilter a, b;
  MemStream plain, s;
  ASSERT_TRUE(a.prefs().saveSerial(plain));
  EXPECT_EQ(std::string::npos, std::string(plain.str()).find("sig")) << "a file without them is the one older versions wrote";
  cmd(a, "filter sig add sender=\"A\\sB\" text={x path=A1B2 hops=0");
  cmd(a, "filter sig add sender=Win* text=prize path=A1B2 hops=0-5");
  cmd(a, "filter sig add hops=0");
  std::string before = cmd(a, "filter sig list");
  ASSERT_TRUE(a.prefs().saveSerial(s));
  ASSERT_TRUE(b.prefs().loadSerial(s)) << s.str();
  b.prefs().sanitize();
  EXPECT_EQ(before, cmd(b, "filter sig list"));
  cmd(b, "filter reset");
  EXPECT_EQ("None", cmd(b, "filter sig list"));
}

TEST(SignaturePrefs, ADamagedOneIsLeftOut) {
  CompanionFilter f;
  for (int i = 0; i < 4; i++) cmd(f, "filter sig add text=ok" + std::to_string(i));
  Signature* list = f.prefs().signatures;
  strcpy(list[0].text, "[");
  list[1].path.len = 9;
  list[2].hops = 1;
  list[2].hops_max = 200;
  f.prefs().sanitize();
  EXPECT_EQ("4 text=ok3", cmd(f, "filter sig list"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
