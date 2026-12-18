#include <gtest/gtest.h>

// `filter path first <n>` in the header-only path block list: only the first
// n path entries (where a packet entered the mesh) are matched.
#include "../../examples/simple_repeater/PathBlock.h"

namespace {

PathPrefix prefix(const char* hex) {
  PathPrefix p;
  EXPECT_TRUE(FilterPath::parse(hex, &p)) << hex;
  return p;
}

}  // namespace

TEST(PathFirst, EntriesChecked) {
  EXPECT_EQ(5, FilterPath::entriesChecked(5, 0)) << "0 = every entry";
  EXPECT_EQ(1, FilterPath::entriesChecked(5, 1));
  EXPECT_EQ(3, FilterPath::entriesChecked(5, 3));
  EXPECT_EQ(2, FilterPath::entriesChecked(2, 3)) << "a shorter path is checked whole";
  EXPECT_EQ(0, FilterPath::entriesChecked(0, 2));
}

TEST(PathFirst, MatchesOnlyTheFirstHops) {
  const uint8_t path[] = { 0x10, 0x11, 0x20, 0x21, 0xA1, 0xB2, 0x30, 0x31 };   // 2-byte, 4 hops
  PathPrefix list[2] = { prefix("A1B2") };
  EXPECT_EQ(0, FilterPath::findMatchFirst(path, 2, 4, 0, list, 2)) << "any hop";
  EXPECT_EQ(-1, FilterPath::findMatchFirst(path, 2, 4, 2, list, 2)) << "third hop, first 2 only";
  EXPECT_EQ(0, FilterPath::findMatchFirst(path, 2, 4, 3, list, 2));
}

TEST(PathFirst, FirstHopIsTheEntryPoint) {
  const uint8_t path[] = { 0xA1, 0xB2, 0x20, 0x21 };
  PathPrefix list[1] = { prefix("A1") };
  EXPECT_EQ(0, FilterPath::findMatchFirst(path, 2, 2, 1, list, 1));
}

TEST(PathFirst, MatchesLaterReportsWhatTheModeLetThrough) {
  const uint8_t path[] = { 0x10, 0x20, 0xA1, 0x30 };   // 1-byte, 4 hops
  PathPrefix list[1] = { prefix("A1") };
  EXPECT_TRUE(FilterPath::matchesLater(path, 1, 4, 2, list, 1));
  EXPECT_FALSE(FilterPath::matchesLater(path, 1, 4, 3, list, 1)) << "inside the first 3: a drop, not a pass";
  EXPECT_FALSE(FilterPath::matchesLater(path, 1, 4, 0, list, 1)) << "any hop: nothing is later";
  EXPECT_FALSE(FilterPath::matchesLater(path, 1, 2, 2, list, 1)) << "the match is past the path's end";
}

TEST(PathFirst, OneByteRuleIsUnchanged) {
  // A 2-digit prefix matches a 1-byte entry; a longer one is never cut down to it.
  const uint8_t path[] = { 0xA1, 0x20, 0x30 };
  PathPrefix two[1] = { prefix("A1") };
  PathPrefix four[1] = { prefix("A1B2") };
  EXPECT_EQ(0, FilterPath::findMatchFirst(path, 1, 3, 1, two, 1));
  EXPECT_EQ(-1, FilterPath::findMatchFirst(path, 1, 3, 1, four, 1));
  EXPECT_FALSE(FilterPath::matchesLater(path, 1, 3, 1, four, 1));
}

TEST(PathFirst, LongPrefixMatchesAShorterHashInTheFirstHops) {
  const uint8_t path[] = { 0xA1, 0xB2, 0xC3, 0x01, 0x02, 0x03 };   // 3-byte, 2 hops
  PathPrefix list[1] = { prefix("A1B2C3D4") };
  EXPECT_EQ(0, FilterPath::findMatchFirst(path, 3, 2, 1, list, 1));
}

TEST(PathFirst, EntriesAreNotJoinedAcrossTheBoundary) {
  // first 1 of 2-byte entries: 10 A1 | B2 xx must not match A1B2
  const uint8_t path[] = { 0x10, 0xA1, 0xB2, 0x00 };
  PathPrefix list[1] = { prefix("A1B2") };
  EXPECT_EQ(-1, FilterPath::findMatchFirst(path, 2, 2, 1, list, 1));
  EXPECT_FALSE(FilterPath::matchesLater(path, 2, 2, 1, list, 1));
}

TEST(PathFirst, NullPathIsNoMatch) {
  PathPrefix list[1] = { prefix("A1") };
  EXPECT_EQ(-1, FilterPath::findMatchFirst(nullptr, 1, 3, 1, list, 1));
  EXPECT_FALSE(FilterPath::matchesLater(nullptr, 1, 3, 1, list, 1));
}
