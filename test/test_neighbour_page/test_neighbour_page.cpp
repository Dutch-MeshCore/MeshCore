// Host tests for the neighbours of the settings page: what the table keeps from
// an advert, the JSON of GET /api/neighbours, and when the snapshot is made,
// filled again and freed.
#include <gtest/gtest.h>

#include <string.h>

#include <string>
#include <vector>

#include "helpers/NeighbourPage.h"

using namespace NeighbourPage;

static std::string json(const Snapshot& s, size_t piece) {
  Writer w(&s);
  std::string out;
  std::vector<char> buf(piece);
  while (size_t n = w.read(buf.data(), piece)) { EXPECT_LE(n, piece); out.append(buf.data(), n); }
  return out;
}
static Snapshot one(const char* name) {   // key a1b2c3d4, snr4 -29, age 120, 52.19 / 5.12
  Snapshot s = {52090000, 5120000, 1, {}};
  const uint8_t key[] = {0xa1, 0xb2, 0xc3, 0xd4};
  memcpy(s.rows[0].key, key, 4);
  s.rows[0].snr4 = -29; s.rows[0].age = 120;
  setDetails(s.rows[0].details, name, true, 52190000, 5120000);
  return s;
}

TEST(NeighbourPage, WritesTheContract) {
  EXPECT_EQ(json(one("Utrecht"), 512),
    "{\"self\":[52090000,5120000],\"max\":50,\"list\":[{\"key\":\"a1b2c3d4\",\"name\":\"Utrecht\","
    "\"pos\":[52190000,5120000],\"snr4\":-29,\"age\":120}]}");
}
TEST(NeighbourPage, UnknownIsNull) {
  Snapshot s = one("");
  s.self_lat = s.self_lon = 0; s.rows[0].age = kUnknownAge;
  setDetails(s.rows[0].details, "", false, 0, 0);
  EXPECT_EQ(json(s, 512), "{\"self\":null,\"max\":50,\"list\":[{\"key\":\"a1b2c3d4\",\"name\":\"\","
                          "\"pos\":null,\"snr4\":-29,\"age\":null}]}");
  s.count = 0;
  EXPECT_EQ(json(s, 512), "{\"self\":null,\"max\":50,\"list\":[]}");
}
TEST(NeighbourPage, EscapesNames) {
  EXPECT_NE(json(one("a\"b\\c\n\x01<b>"), 512).find("\"name\":\"a\\\"b\\\\c\\u000a\\u0001<b>\""), std::string::npos);
}
TEST(NeighbourPage, FiftyLargestRowsInAnyPieceSize) {
  Snapshot s = {-90000000, -180000000, 50, {}};
  for (auto& r : s.rows) {
    r.snr4 = -128; r.age = kUnknownAge - 1;
    setDetails(r.details, std::string(40, '\x01').c_str(), true, -90000000, -180000000);
  }
  const std::string whole = json(s, 16384);
  EXPECT_EQ(whole.size(), 13699u);
  // Written out: a row that does not fit in the writer's buffer loses its last fields.
  std::string name, expected = "{\"self\":[-90000000,-180000000],\"max\":50,\"list\":[";
  for (int i = 0; i < 31; i++) name += "\\u0001";
  for (int i = 0; i < 50; i++) {
    expected += std::string(i ? "," : "") + "{\"key\":\"00000000\",\"name\":\"" + name +
                "\",\"pos\":[-90000000,-180000000],\"snr4\":-128,\"age\":4294967294}";
  }
  EXPECT_EQ(whole, expected + "]}");
  for (size_t piece : {1, 7, 272, 273, 274, 1430, 2872}) EXPECT_EQ(json(s, piece), whole) << piece;
}
TEST(NeighbourPage, NamesAreCutAtAWholeCharacter) {
  Details d;
  auto kept = [&d](const std::string& name) { setDetails(d, name.c_str(), false, 0, 0); return std::string(d.name); };
  const std::string longest = "NL-UTR-Domtoren-Noord-Repeater1";   // 31 bytes, the most an advert can carry
  ASSERT_EQ(longest.size(), 31u);
  EXPECT_EQ(kept(longest), longest);
  EXPECT_EQ(kept(longest + "2"), longest);
  EXPECT_EQ(kept(longest + longest), longest);
  const std::string e = "\xC3\xA9", euro = "\xE2\x82\xAC", mast = "\xF0\x9F\x93\xA1";   // 2, 3 and 4 bytes
  for (const std::string& c : {e, euro, mast}) {
    const std::string fits(31 - c.size(), 'a');
    EXPECT_EQ(kept(fits + c), fits + c);
    EXPECT_EQ(kept(fits + c + "b"), fits + c);
    for (size_t over = 1; over < c.size(); over++) {
      EXPECT_EQ(kept(fits + std::string(over, 'a') + c), fits + std::string(over, 'a'));
    }
  }
  setDetails(d, "ab\xFF" "cd", false, 0, 0);            EXPECT_STREQ(d.name, "ab");
}
TEST(NeighbourPage, AnAdvertReplacesEverything) {
  Details d;
  setDetails(d, "Old", true, 52000000, 5000000);
  setDetails(d, "New", false, 52000000, 5000000);
  EXPECT_STREQ(d.name, "New"); EXPECT_EQ(d.lat, 0); EXPECT_EQ(d.lon, 0);
  setDetails(d, "New", true, 90000001, 5000000);   EXPECT_EQ(d.lon, 0);   // no such place
  setDetails(d, "New", true, 5000000, -180000001); EXPECT_EQ(d.lat, 0);
  setDetails(d, "New", true, 0, 5000000);          EXPECT_EQ(d.lon, 5000000);  // on the equator
}
TEST(NeighbourPage, AgeNeedsOneClock) {
  const uint32_t unset = 1715770351, set = 1798000000;
  EXPECT_EQ(heardAge(set, set + 90), 90u);
  EXPECT_EQ(heardAge(unset, unset + 90), 90u);
  EXPECT_EQ(heardAge(unset, set), kUnknownAge);     // clock was set in between
  EXPECT_EQ(heardAge(set + 5, set), kUnknownAge);   // clock went back
  EXPECT_EQ(heardAge(0, set), kUnknownAge);
}
TEST(NeighbourPage, OneSnapshotWhileWatched) {
  const uint32_t t = 0xFFFFF000;   // millis() is about to start again at 0
  EXPECT_EQ(nextStep(false, false, 0, 0, t), Refresh::Keep);
  EXPECT_EQ(nextStep(false, false, t + kWatchMs, 0, t), Refresh::Build);
  EXPECT_EQ(nextStep(true, false, t + kWatchMs, t, t + kRefreshMs - 1), Refresh::Keep);
  EXPECT_EQ(nextStep(true, false, t + kWatchMs, t, t + kRefreshMs), Refresh::Build);
  EXPECT_EQ(nextStep(true, true, t + kWatchMs, t, t + kRefreshMs), Refresh::Keep);  // still being sent
  EXPECT_EQ(nextStep(true, true, t + kWatchMs, t, t + kWatchMs), Refresh::Free);
  EXPECT_EQ(nextStep(true, false, 0, t, t), Refresh::Free);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
