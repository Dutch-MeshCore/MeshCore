#include <gtest/gtest.h>

// Header-only forwarding policies of the repeater packet filter that need no
// radio, filesystem or clock: the per-origin advert limiter and the path-prefix
// block list. Both are pure functions of their inputs so they run on `native`.
#include "../../examples/simple_repeater/AdvertLimiter.h"
#include "../../examples/simple_repeater/MessageAge.h"
#include "../../examples/simple_repeater/PathBlock.h"

static const uint32_t HOUR_MS = 3600UL * 1000UL;

// A 32-byte public key unique to `n`, filled like a real (random-looking) key.
static void origin(uint8_t* key, uint32_t n) {
  uint32_t x = n * 2654435761u + 0x12345u;
  for (int i = 0; i < ADVERT_KEY_LEN; i++) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    key[i] = (uint8_t)(x >> 24);
  }
  key[0] = (uint8_t)(n >> 24);
  key[1] = (uint8_t)(n >> 16);
  key[2] = (uint8_t)(n >> 8);
  key[3] = (uint8_t)n;
}

// ---- AdvertLimiter -----------------------------------------------------------

TEST(AdvertLimiter, IsOffByDefaultAndRecordsNothing) {
  AdvertLimiter lim;
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);

  EXPECT_EQ(0u, lim.getWindowHours());
  EXPECT_TRUE(lim.allow(key, 1000));
  EXPECT_TRUE(lim.allow(key, 1001));
  EXPECT_EQ(0, lim.getCount());
}

TEST(AdvertLimiter, FirstAdvertFromAnOriginPassesAndIsRemembered) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);

  EXPECT_TRUE(lim.allow(key, 1000));
  EXPECT_EQ(1, lim.getCount());
}

TEST(AdvertLimiter, RepeatWithinWindowIsDropped) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  EXPECT_FALSE(lim.allow(key, 1000 + HOUR_MS - 1));
  EXPECT_EQ(1, lim.getCount()) << "a dropped repeat must not take a new cache slot";
}

TEST(AdvertLimiter, RepeatPassesOnceTheWindowAndItsBucketAgeOut) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));
  uint32_t span = lim.getSpanMs();
  ASSERT_GE(span * (ADVERT_BUCKETS - 1), HOUR_MS) << "held back for at least the whole window";
  ASSERT_LE(span * (ADVERT_BUCKETS - 1), HOUR_MS + ADVERT_BUCKETS) << "and only a bucket span longer";

  EXPECT_FALSE(lim.allow(key, 1000 + HOUR_MS - 1));
  EXPECT_TRUE(lim.allow(key, 1000 + span * ADVERT_BUCKETS)) << "released once its bucket comes round again";
  EXPECT_FALSE(lim.allow(key, 1000 + span * ADVERT_BUCKETS + 10)) << "the pass must start a fresh window";
  EXPECT_EQ(1, lim.getCount());
}

TEST(AdvertLimiter, KeysThatShareTheFirstBytesAreDifferentOrigins) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t a[ADVERT_KEY_LEN], b[ADVERT_KEY_LEN];
  origin(a, 1);
  memcpy(b, a, sizeof(b));
  b[31] ^= 0x01;   // same first 31 bytes
  ASSERT_TRUE(lim.allow(a, 1000));

  EXPECT_TRUE(lim.allow(b, 1001)) << "the whole key identifies the origin";
}

TEST(AdvertLimiter, OriginsAreIndependent) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t a[ADVERT_KEY_LEN], b[ADVERT_KEY_LEN];
  origin(a, 1);
  origin(b, 2);
  ASSERT_TRUE(lim.allow(a, 1000));

  EXPECT_TRUE(lim.allow(b, 1001));
  EXPECT_FALSE(lim.allow(a, 1002));
  EXPECT_FALSE(lim.allow(b, 1003));
  EXPECT_EQ(2, lim.getCount());
}

TEST(AdvertLimiter, ThousandsOfOriginsAreAllHeldBackWithFewFalseHits) {
  AdvertLimiter lim;
  lim.setWindowHours(6);
  uint8_t key[ADVERT_KEY_LEN];
  const uint32_t window = 6 * HOUR_MS;
  const uint32_t origins = ADVERT_NOMINAL;

  // first adverts spread over the window, as nodes on their own schedules send them
  int first_dropped = 0;
  for (uint32_t n = 0; n < origins; n++) {
    origin(key, n);
    if (!lim.allow(key, 1000 + n * (window / origins))) first_dropped++;
  }
  EXPECT_LT(first_dropped, (int)origins * 3 / 100) << "false hits stay rare at nominal load";
  EXPECT_EQ((int)origins - first_dropped, lim.getCount());

  // a Bloom set never forgets: every repeat inside the window is held back
  int leaked = 0;
  for (uint32_t n = 0; n < origins; n++) {
    origin(key, n);
    if (lim.allow(key, 1000 + window - 1)) leaked++;   // still inside every origin's window
  }
  EXPECT_EQ(0, leaked);
}

TEST(AdvertLimiter, FarMoreOriginsThanNominalStillNeverLeakARepeat) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  const uint32_t origins = 3 * ADVERT_NOMINAL;
  for (uint32_t n = 0; n < origins; n++) {
    origin(key, n);
    lim.allow(key, 1000 + n);
  }
  for (uint32_t n = 0; n < origins; n++) {
    origin(key, n);
    ASSERT_FALSE(lim.allow(key, 2000 + origins + n)) << "origin " << n << " leaked inside its window";
  }
}

TEST(AdvertLimiter, ChangingTheWindowClearsHistory) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  lim.setWindowHours(2);

  EXPECT_EQ(0, lim.getCount());
  EXPECT_TRUE(lim.allow(key, 1001));
  lim.setWindowHours(2);   // same window: history kept
  EXPECT_FALSE(lim.allow(key, 1002));
}

TEST(AdvertLimiter, ASilentRingForgetsEverythingAtOnce) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  origin(key, 2);
  EXPECT_TRUE(lim.allow(key, 1000 + 3 * HOUR_MS));
  EXPECT_EQ(1, lim.getCount()) << "origin 1 aged out with its bucket";
  origin(key, 1);
  EXPECT_TRUE(lim.allow(key, 1000 + 3 * HOUR_MS + 1));
}

TEST(AdvertLimiter, TheSaltMovesTheProbesAndForgets) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  lim.setSalt(0xDEADBEEF);

  EXPECT_EQ(0, lim.getCount());
  EXPECT_TRUE(lim.allow(key, 1001));
  EXPECT_FALSE(lim.allow(key, 1002));
}

TEST(AdvertLimiter, SurvivesMillisWrapAround) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 7);
  ASSERT_TRUE(lim.allow(key, 0xFFFFFFFFu - 1000));

  EXPECT_FALSE(lim.allow(key, 500)) << "1500 ms later, across the wrap, is still inside the window";
  EXPECT_FALSE(lim.allow(key, HOUR_MS - 2000));
  EXPECT_TRUE(lim.allow(key, HOUR_MS + 2 * lim.getSpanMs()));
}

TEST(AdvertLimiter, ClearForgetsEveryOrigin) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  lim.clear();

  EXPECT_EQ(0, lim.getCount());
  EXPECT_TRUE(lim.allow(key, 1001));
}

TEST(AdvertLimiter, TurningTheWindowOffStopsDropping) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  lim.setWindowHours(0);

  EXPECT_TRUE(lim.allow(key, 1001));
}

// ---- PathBlock: parsing -------------------------------------------------------

TEST(PathBlockParse, AcceptsTwoToEightHexDigits) {
  PathPrefix p;

  ASSERT_TRUE(FilterPath::parse("A1", &p));
  EXPECT_EQ(1, p.len);
  EXPECT_EQ(0xA1, p.bytes[0]);

  ASSERT_TRUE(FilterPath::parse("a1b2c3d4", &p));
  EXPECT_EQ(4, p.len);
  EXPECT_EQ(0xA1, p.bytes[0]);
  EXPECT_EQ(0xB2, p.bytes[1]);
  EXPECT_EQ(0xC3, p.bytes[2]);
  EXPECT_EQ(0xD4, p.bytes[3]);
}

TEST(PathBlockParse, RejectsMalformedInput) {
  PathPrefix p;

  EXPECT_FALSE(FilterPath::parse("", &p));
  EXPECT_FALSE(FilterPath::parse("A", &p)) << "odd digit count";
  EXPECT_FALSE(FilterPath::parse("A1B", &p)) << "odd digit count";
  EXPECT_FALSE(FilterPath::parse("A1B2C3D4E5", &p)) << "more than 4 bytes";
  EXPECT_FALSE(FilterPath::parse("G1", &p)) << "not hex";
  EXPECT_FALSE(FilterPath::parse("0x", &p)) << "not hex";
  EXPECT_FALSE(FilterPath::parse(nullptr, &p));
}

TEST(PathBlockParse, FormatsBackToUppercaseHex) {
  PathPrefix p;
  ASSERT_TRUE(FilterPath::parse("a1b2", &p));

  char out[12];
  FilterPath::format(out, sizeof(out), p);

  EXPECT_STREQ("A1B2", out);
}

// ---- PathBlock: matching ------------------------------------------------------

static int slots(PathPrefix* list, int n, const char* const* hex) {
  for (int i = 0; i < n; i++) {
    if (hex[i] == nullptr) { list[i].len = 0; continue; }
    if (!FilterPath::parse(hex[i], &list[i])) return -1;
  }
  return n;
}

TEST(PathBlockMatch, FindsAOneBytePrefixAnywhereInTheFloodPath) {
  const uint8_t path[] = { 0x10, 0xA1, 0xB2 };
  PathPrefix list[2];
  const char* hex[] = { "C3", "A1" };
  ASSERT_EQ(2, slots(list, 2, hex));

  EXPECT_EQ(1, FilterPath::findMatch(path, 1, 3, list, 2));
}

TEST(PathBlockMatch, ReturnsMinusOneWhenNothingMatches) {
  const uint8_t path[] = { 0x10, 0xA1, 0xB2 };
  PathPrefix list[1];
  const char* hex[] = { "C3" };
  ASSERT_EQ(1, slots(list, 1, hex));

  EXPECT_EQ(-1, FilterPath::findMatch(path, 1, 3, list, 1));
  EXPECT_EQ(-1, FilterPath::findMatch(path, 1, 0, list, 1)) << "empty path";
}

TEST(PathBlockMatch, APrefixWiderThanThePathHashesMatchesOnTheBytesThePathCarries) {
  // A 2-byte path entry A1B2 is all the packet says about that repeater, and a
  // repeater whose ID starts A1B2C3 also starts A1B2. A strict width check made
  // every prefix longer than the sender's hash size dead.
  const uint8_t path[] = { 0x10, 0x20, 0xA1, 0xB2 };   // two 2-byte hashes: 1020, A1B2
  PathPrefix list[1];
  const char* hex[] = { "A1B2C3" };
  ASSERT_EQ(1, slots(list, 1, hex));

  EXPECT_EQ(0, FilterPath::findMatch(path, 2, 2, list, 1));
}

TEST(PathBlockMatch, AWiderPrefixIsNeverCutDownToOneByte) {
  // One byte is shared by 1 in 256 repeaters: a full ID cut down to A1 would
  // also drop whatever nearby repeater happens to start A1. On 1-byte traffic
  // only an explicit 2-digit prefix matches.
  const uint8_t path[] = { 0x10, 0xA1 };   // two 1-byte hashes: 10, A1
  PathPrefix list[2];
  const char* hex[] = { "A1B2", "A1" };
  ASSERT_EQ(2, slots(list, 2, hex));

  EXPECT_EQ(-1, FilterPath::findMatch(path, 1, 2, list, 1));
  EXPECT_EQ(1, FilterPath::findMatch(path, 1, 2, list, 2));
}

TEST(PathBlockMatch, AWiderPrefixStillComparesEveryByteThePathCarries) {
  const uint8_t path[] = { 0xA1, 0xFF, 0xC3, 0xD4 };   // two 2-byte hashes: A1FF, C3D4
  PathPrefix list[1];
  const char* hex[] = { "A1B2C3" };
  ASSERT_EQ(1, slots(list, 1, hex));

  EXPECT_EQ(-1, FilterPath::findMatch(path, 2, 2, list, 1))
      << "A1FF is a different repeater than A1B2...";
}

TEST(PathBlockMatch, AFourBytePrefixCanMatch) {
  // Path hashes are at most 3 bytes (size 4 is reserved and rejected on
  // receive), so an 8-digit prefix used to be accepted and never match.
  const uint8_t path3[] = { 0xA1, 0xB2, 0xC3 };
  const uint8_t path1[] = { 0xA1 };
  PathPrefix list[1];
  const char* hex[] = { "A1B2C3D4" };
  ASSERT_EQ(1, slots(list, 1, hex));

  const uint8_t path2[] = { 0xA1, 0xB2 };
  EXPECT_EQ(0, FilterPath::findMatch(path3, 3, 1, list, 1));
  EXPECT_EQ(0, FilterPath::findMatch(path2, 2, 1, list, 1));
  EXPECT_EQ(-1, FilterPath::findMatch(path1, 1, 1, list, 1));
}

TEST(PathBlockMatch, AWiderPrefixNeverSpansTwoPathEntries) {
  const uint8_t path[] = { 0x10, 0x20, 0xC3, 0xD4 };   // two 2-byte hashes: 1020, C3D4
  PathPrefix list[1];
  const char* hex[] = { "1020C3" };
  ASSERT_EQ(1, slots(list, 1, hex));

  EXPECT_EQ(0, FilterPath::findMatch(path, 2, 2, list, 1))
      << "matches entry 1020 on its own, not 1020 then C3 read as one ID";
  const uint8_t straddle[] = { 0xFF, 0x10, 0x20, 0xC3 };   // FF10, 20C3
  EXPECT_EQ(-1, FilterPath::findMatch(straddle, 2, 2, list, 1));
}

TEST(PathBlockMatch, ComparesAlignedToTheHashSize) {
  const uint8_t path[] = { 0xA1, 0xB2, 0xC3, 0xD4 };   // two 2-byte hashes: A1B2, C3D4
  PathPrefix list[3];
  const char* hex[] = { "B2C3", "C3", "A1B2" };
  ASSERT_EQ(3, slots(list, 3, hex));

  EXPECT_EQ(1, FilterPath::findMatch(path, 2, 2, list, 3))
      << "B2C3 straddles two IDs and must not match; C3 is the start of the second ID";
}

TEST(PathBlockMatch, SkipsEmptySlotsAndReportsTheFirstHit) {
  const uint8_t path[] = { 0xA1, 0xB2 };
  PathPrefix list[3];
  const char* hex[] = { nullptr, "B2", "A1" };
  ASSERT_EQ(3, slots(list, 3, hex));

  EXPECT_EQ(1, FilterPath::findMatch(path, 1, 2, list, 3));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

// ---- MessageAge ---------------------------------------------------------------

static const uint32_t CLOCK_NOW = 1790000000;   // Sep 2026: a set clock
static const uint32_t BOOT_CLOCK = 1715770351;  // 15 May 2024: what an unset clock boots at
static const uint32_t MIN_S = 60;

TEST(MessageAge, ClockSetOnlyFromTheCutoffOn) {
  EXPECT_FALSE(MessageAge::clockSet(BOOT_CLOCK));
  EXPECT_FALSE(MessageAge::clockSet(MessageAge::CLOCK_SET_AFTER - 1));
  EXPECT_TRUE(MessageAge::clockSet(MessageAge::CLOCK_SET_AFTER));
  EXPECT_TRUE(MessageAge::clockSet(CLOCK_NOW));
}

TEST(MessageAge, OffWhenMaxIsZero) {
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW - 30 * 24 * 3600, CLOCK_NOW, 0));
}

TEST(MessageAge, DropsOnlyWhatIsOlderThanTheLimit) {
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW, CLOCK_NOW, 30));
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW - 30 * MIN_S, CLOCK_NOW, 30));   // exactly at the limit
  EXPECT_TRUE(MessageAge::outsideLimit(CLOCK_NOW - 30 * MIN_S - 1, CLOCK_NOW, 30));
  EXPECT_TRUE(MessageAge::outsideLimit(CLOCK_NOW - 3 * 24 * 3600, CLOCK_NOW, 30));
}

TEST(MessageAge, DropsWhatIsStampedFurtherAheadThanTheLimit) {
  // a spoofed stamp days ahead (still inside the malformed scan's week) would
  // otherwise never age out within the limit
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW + 30 * MIN_S, CLOCK_NOW, 30));   // exactly at the limit
  EXPECT_TRUE(MessageAge::outsideLimit(CLOCK_NOW + 30 * MIN_S + 1, CLOCK_NOW, 30));
  EXPECT_TRUE(MessageAge::outsideLimit(CLOCK_NOW + 56 * 3600, CLOCK_NOW, 30));
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW + 10 * MIN_S, CLOCK_NOW, 60));
}

TEST(MessageAge, FutureStampIsNotJudgedWhileTheClockIsUnset) {
  EXPECT_FALSE(MessageAge::outsideLimit(BOOT_CLOCK + 3 * 24 * 3600, BOOT_CLOCK, 30));
}

TEST(MessageAge, ZeroStampIsOutsideTheLimit) {
  EXPECT_TRUE(MessageAge::outsideLimit(0, CLOCK_NOW, 60));
}

TEST(MessageAge, InactiveWhileTheClockIsUnset) {
  // an unset clock would make every current message look far in the future,
  // and a message stamped before boot look old: never judge age against it
  EXPECT_FALSE(MessageAge::outsideLimit(BOOT_CLOCK - 3 * 24 * 3600, BOOT_CLOCK, 30));
  EXPECT_FALSE(MessageAge::outsideLimit(0, BOOT_CLOCK, 30));
}

TEST(MessageAge, LimitIsCappedAtOneWeek) {
  EXPECT_EQ(7u * 24u * 60u, (unsigned)FILTER_AGE_MAX_MINS);
}

TEST(MessageAgeImplausible, ZeroStampIsAlwaysImplausible) {
  EXPECT_TRUE(MessageAge::implausible(0, CLOCK_NOW));
  EXPECT_TRUE(MessageAge::implausible(0, BOOT_CLOCK));
}

TEST(MessageAgeImplausible, OutsideOneWeekIsImplausibleWithASetClock) {
  const uint32_t week = 7 * 24 * 3600;
  EXPECT_FALSE(MessageAge::implausible(CLOCK_NOW - week, CLOCK_NOW));
  EXPECT_FALSE(MessageAge::implausible(CLOCK_NOW + week, CLOCK_NOW));
  EXPECT_TRUE(MessageAge::implausible(CLOCK_NOW - week - 1, CLOCK_NOW));
  EXPECT_TRUE(MessageAge::implausible(CLOCK_NOW + week + 1, CLOCK_NOW));
}

TEST(MessageAgeImplausible, WindowIsNotAppliedWhileTheClockIsUnset) {
  // before this guard, a repeater without a set clock dropped every current
  // Public message as "time" malformed once the malformed scan was on
  EXPECT_FALSE(MessageAge::implausible(CLOCK_NOW, BOOT_CLOCK));
}
