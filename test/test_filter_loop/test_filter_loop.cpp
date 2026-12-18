#include <gtest/gtest.h>

// Header-only loop check for the repeater packet filter.
#include "../../examples/simple_repeater/PathLoop.h"

TEST(FilterLoop, ChecksTwoAndThreeByteHashesOnly) {
  EXPECT_FALSE(FilterLoop::checks(0));
  EXPECT_FALSE(FilterLoop::checks(1));
  EXPECT_TRUE(FilterLoop::checks(2));
  EXPECT_TRUE(FilterLoop::checks(3));
  EXPECT_FALSE(FilterLoop::checks(4));
}

TEST(FilterLoop, DistinctTwoByteEntriesAreNoLoop) {
  const uint8_t path[] = { 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6 };
  EXPECT_FALSE(FilterLoop::hasRepeat(path, 2, 3));
}

TEST(FilterLoop, RepeatedTwoByteEntryIsALoop) {
  const uint8_t path[] = { 0xA1, 0xB2, 0xC3, 0xD4, 0xA1, 0xB2 };
  EXPECT_TRUE(FilterLoop::hasRepeat(path, 2, 3));
}

TEST(FilterLoop, AdjacentRepeatIsALoop) {
  const uint8_t path[] = { 0x10, 0x20, 0x30, 0x40, 0x30, 0x40 };
  EXPECT_TRUE(FilterLoop::hasRepeat(path, 2, 3));
}

TEST(FilterLoop, RepeatedThreeByteEntryIsALoop) {
  const uint8_t path[] = { 0x01, 0x02, 0x03, 0x0A, 0x0B, 0x0C, 0x01, 0x02, 0x03 };
  EXPECT_TRUE(FilterLoop::hasRepeat(path, 3, 3));
}

TEST(FilterLoop, ThreeByteEntriesSharingOnlyAPrefixAreNoLoop) {
  const uint8_t path[] = { 0x01, 0x02, 0x03, 0x01, 0x02, 0x04 };
  EXPECT_FALSE(FilterLoop::hasRepeat(path, 3, 2));
}

// Entries are compared on hash boundaries only: A1B2 C3A1 B2xx holds the bytes
// A1 B2 twice, but never as one entry.
TEST(FilterLoop, BytesAcrossEntryBoundariesAreNoLoop) {
  const uint8_t path[] = { 0xA1, 0xB2, 0xC3, 0xA1, 0xB2, 0x99 };
  EXPECT_FALSE(FilterLoop::hasRepeat(path, 2, 3));
}

// One byte is shared by 1 in 256 repeaters, so a repeat means nothing there.
TEST(FilterLoop, OneByteHashesAreNeverChecked) {
  const uint8_t path[] = { 0x42, 0x17, 0x42 };
  EXPECT_FALSE(FilterLoop::hasRepeat(path, 1, 3));
}

TEST(FilterLoop, ShortPathsAreNoLoop) {
  const uint8_t path[] = { 0xA1, 0xB2 };
  EXPECT_FALSE(FilterLoop::hasRepeat(path, 2, 0));
  EXPECT_FALSE(FilterLoop::hasRepeat(path, 2, 1));
  EXPECT_FALSE(FilterLoop::hasRepeat(nullptr, 2, 3));
}

// Only entries inside hash_count are read: bytes past the path do not count.
TEST(FilterLoop, BytesPastTheCountAreIgnored) {
  const uint8_t path[] = { 0xA1, 0xB2, 0xC3, 0xD4, 0xA1, 0xB2 };
  EXPECT_FALSE(FilterLoop::hasRepeat(path, 2, 2));
}

TEST(FilterLoop, LongestTwoByteLoopIsFound) {
  uint8_t path[64];
  for (int i = 0; i < 32; i++) {
    path[2 * i] = (uint8_t)i;
    path[2 * i + 1] = 0x80;
  }
  EXPECT_FALSE(FilterLoop::hasRepeat(path, 2, 32));
  path[62] = 0;   // last entry now equals the first
  EXPECT_TRUE(FilterLoop::hasRepeat(path, 2, 32));
}
