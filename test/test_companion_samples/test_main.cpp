#include <gtest/gtest.h>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>
#include "../../examples/companion_radio/CompanionSamples.h"

typedef std::vector<uint8_t> Bytes;
static const uint32_t STEP = 300000;   // 5 minutes
static const size_t ONE = 30;          // a sample in an answer

static uint16_t u16(const Bytes& b, size_t at) { return b[at] | b[at + 1] << 8; }
static uint32_t u32(const Bytes& b, size_t at) { return u16(b, at) | (uint32_t)u16(b, at + 2) << 16; }

class SamplesTest : public ::testing::Test {
protected:
  CompanionSamples samples;
  CompanionReading r = {};   // the counters go on, as in the radio
  uint32_t now = 0;

  // One round of the main loop, `ms` later.
  bool loop(uint32_t ms) {
    now += ms;
    if (!samples.due(now)) return false;
    samples.add(now, r);
    return true;
  }
  // Samples that can be told apart: the battery voltage is the number plus 1.
  void fill(int n) {
    while (n--) {
      r.battery_mv++;
      ASSERT_TRUE(loop(STEP));
    }
  }
  Bytes askWith(const Bytes& question, size_t room = 176) {
    Bytes out(room + 8, 0xEE);
    size_t len = samples.answer(question.data(), question.size(), now, out.data(), room);
    EXPECT_LE(len, room);
    for (size_t i = room; i < out.size(); i++) EXPECT_EQ(0xEE, out[i]);
    out.resize(len);
    return out;
  }
  Bytes ask(uint32_t first, size_t room = 176) {
    return askWith({ 56, 208, (uint8_t)first, (uint8_t)(first >> 8), (uint8_t)(first >> 16), (uint8_t)(first >> 24) }, room);
  }
  // Field `at` of the newest sample.
  uint16_t newest(size_t at) {
    Bytes a = ask(u32(ask(0), 5) - 1);
    EXPECT_EQ(18u + ONE, a.size());
    return a.size() == 18 + ONE ? u16(a, 18 + at) : 0;
  }
};

// ---- the answer --------------------------------------------------------------

TEST_F(SamplesTest, AnswerIsExact) {
  r = { 4012, -117.0f, -93.0f, -7.25f, 12399, 45600, 300, 7, 2, 153 * 1024 + 1000 };
  EXPECT_TRUE(loop(STEP));
  for (uint8_t type : { 5, 5, 6, 2, 4, 3, 8, 0, 1, 7, 9, 15 }) samples.heard(type << 2 | 1);
  r = { 3998, -118.0f, -60.0f, 11.5f, 12400, 145600, 1000, 8, 2, 150 * 1024 };
  EXPECT_TRUE(loop(STEP));
  now += 12999;
  const Bytes expected = {
    24, 208, 1, 0x2C, 0x01, 2, 0, 0, 0, 12, 0, 0, 0, 0, 0, 0, 0, 2,
    0xAC, 0x0F, 0x8B, 0xA3, 0xE3, 0, 123, 0, 0xC8, 0x01, 0x2C, 0x01, 7, 0, 2, 0, 153, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0x9E, 0x0F, 0x8A, 0xC4, 46, 0, 1, 0, 0xE8, 0x03, 0xBC, 0x02, 1, 0, 0, 0, 150, 0, 3, 0, 1, 0, 1, 0, 2, 0, 3, 0, 2, 0,
  };
  EXPECT_EQ(expected, ask(0));
}

TEST_F(SamplesTest, EmptyInTheFirstFiveMinutes) {
  EXPECT_FALSE(loop(STEP - 1));
  const Bytes a = ask(0);
  ASSERT_EQ(18u, a.size());
  EXPECT_EQ(0u, u32(a, 5));
  EXPECT_EQ(0u, a[17]);
  EXPECT_TRUE(loop(1));
  EXPECT_FALSE(loop(0));
  EXPECT_EQ(1u, u32(ask(0), 5));
}

TEST_F(SamplesTest, AtMostFiveThatFitInAFrame) {
  fill(20);
  EXPECT_EQ(18u + 5 * ONE, ask(0).size());
  EXPECT_EQ(5, ask(0)[17]);
  EXPECT_EQ(3, ask(17)[17]);
  EXPECT_EQ(18u + 3 * ONE, ask(17).size());
}

TEST_F(SamplesTest, StaysInsideASmallBuffer) {
  fill(20);
  EXPECT_EQ(18u + 2 * ONE, ask(0, 18 + 3 * ONE - 1).size());
  EXPECT_EQ(2, ask(0, 18 + 3 * ONE - 1)[17]);
  EXPECT_EQ(18u, ask(0, 18).size());
  EXPECT_EQ(0u, ask(0, 17).size());
}

TEST_F(SamplesTest, PagesThroughAFullRing) {
  fill(1000);
  uint32_t next = 0;
  int count = 0;
  for (int round = 0; round < 58; round++) {
    const Bytes a = ask(next);
    EXPECT_EQ(1000u, u32(a, 5));
    if (round == 0) next = 1000 - 288;
    EXPECT_EQ(next, u32(a, 13));
    ASSERT_EQ(round < 57 ? 5 : 3, a[17]);
    for (int i = 0; i < a[17]; i++) EXPECT_EQ(next + i + 1, u16(a, 18 + i * ONE));
    next += a[17];
    count += a[17];
  }
  EXPECT_EQ(288, count);
  EXPECT_EQ(0, ask(next)[17]);
}

TEST_F(SamplesTest, RingGoesRound) {
  fill(288);
  EXPECT_EQ(0u, u32(ask(0), 13));
  EXPECT_EQ(1u, u16(ask(0), 18));
  fill(1);
  EXPECT_EQ(1u, u32(ask(0), 13));
  EXPECT_EQ(2u, u16(ask(0), 18));
  const Bytes a = ask(285);   // over the end of the memory
  ASSERT_EQ(4, a[17]);
  for (int i = 0; i < 4; i++) EXPECT_EQ(286u + i, u16(a, 18 + i * ONE));
}

TEST_F(SamplesTest, FirstPastTheNewest) {
  fill(3);
  for (uint32_t first : { 3u, 4u, 300u, 0xFFFFFFFFu }) {
    const Bytes a = ask(first);
    ASSERT_EQ(18u, a.size());
    EXPECT_EQ(3u, u32(a, 5));
    EXPECT_EQ(first, u32(a, 13));
    EXPECT_EQ(0, a[17]);
  }
}

TEST_F(SamplesTest, ShortOrOtherQuestionHasNoAnswer) {
  fill(3);
  const Bytes question = { 56, 208, 0, 0, 0, 0 };
  for (size_t len = 0; len < 6; len++) {
    // Memory of exactly this size, so that a checker of memory sees a byte too many.
    EXPECT_EQ(0u, askWith(Bytes(question.begin(), question.begin() + len)).size()) << len;
  }
  EXPECT_EQ(0u, askWith({ 56, 0, 0, 0, 0, 0 }).size());
  EXPECT_EQ(0u, askWith({ 55, 208, 0, 0, 0, 0 }).size());
  EXPECT_EQ(18u + 3 * ONE, askWith({ 56, 208, 0, 0, 0, 0, 9 }).size());
}

// ---- counters ------------------------------------------------------------------

TEST_F(SamplesTest, CounterThatGoesBackCountsFromZero) {
  r.received = 5000; r.sent = 70; r.errors = 9; r.sending_ms = 900000; r.receiving_ms = 800000;
  loop(STEP);
  r.received = 12; r.sent = 0; r.errors = 3; r.sending_ms = 2500; r.receiving_ms = 99;
  loop(STEP);
  EXPECT_EQ(25, newest(6));
  EXPECT_EQ(0, newest(8));
  EXPECT_EQ(12, newest(10));
  EXPECT_EQ(0, newest(12));
  EXPECT_EQ(3, newest(14));
  r.received = 20;
  loop(STEP);
  EXPECT_EQ(8, newest(10));
}

TEST_F(SamplesTest, StopsAtTheHighestValue) {
  r.received = r.sent = r.errors = 65535; r.sending_ms = r.receiving_ms = 6553599; r.free_bytes = 65535u * 1024;
  loop(STEP);
  for (size_t at : { 6, 8, 10, 12, 14, 16 }) EXPECT_EQ(65535, newest(at)) << at;
  r.received += 65536; r.sent += 1000000; r.errors += 65535; r.sending_ms += 6553700; r.receiving_ms = 0xFFFFFFFFu;
  r.free_bytes = 0xFFFFFFFFu;
  loop(STEP);
  for (size_t at : { 6, 8, 10, 12, 14, 16 }) EXPECT_EQ(65535, newest(at)) << at;
}

// What was heard belongs to the sample after it, and to only one.
TEST_F(SamplesTest, KindsStartAgainAfterEachSample) {
  samples.heard(0x15);
  fill(1);
  EXPECT_EQ(1u, newest(18));
  fill(1);
  EXPECT_EQ(0u, newest(18));
  for (int i = 0; i < 70000; i++) samples.heard(0x11);
  fill(1);
  EXPECT_EQ(65535u, newest(22));
}

TEST_F(SamplesTest, NoTimeOnAirIsLostInRounding) {
  int sum = 0;
  for (int i = 0; i < 10; i++) {
    r.sending_ms += 1050;
    loop(STEP);
    sum += newest(6);
  }
  EXPECT_EQ(105, sum);
}

TEST_F(SamplesTest, SignalsStayInOneByte) {
  const struct { float dbm, snr; int8_t dbm8, snr8; } cases[] = {
    { -128, -32, -128, -128 }, { -129, -32.25f, -128, -128 }, { -1000, -1000, -128, -128 },
    { 127, 31.75f, 127, 127 }, { 128, 32, 127, 127 }, { 0, -0.25f, 0, -1 },
  };
  for (auto& c : cases) {
    r.noise_floor = r.last_rssi = c.dbm;
    r.last_snr = c.snr;
    loop(STEP);
    EXPECT_EQ(c.dbm8, (int8_t)newest(2)) << c.dbm;
    EXPECT_EQ(c.dbm8, (int8_t)(newest(2) >> 8)) << c.dbm;
    EXPECT_EQ(c.snr8, (int8_t)newest(4)) << c.snr;
    EXPECT_EQ(0, newest(4) >> 8);
  }
}

// ---- time ------------------------------------------------------------------------

// A round of the loop that is some seconds late does not move the times of the samples.
TEST_F(SamplesTest, SmallDelaysDoNotAddUp) {
  for (int i = 1; i <= 100; i++) {
    now = i * STEP - 1;
    EXPECT_FALSE(loop(0));
    EXPECT_TRUE(loop(7001));
  }
  EXPECT_EQ(100u, u32(ask(0), 5));
  EXPECT_EQ(7u, u32(ask(0), 9));
}

TEST_F(SamplesTest, LateSampleKeepsItsPlace) {
  fill(1);
  EXPECT_TRUE(loop(STEP + 200000));
  EXPECT_EQ(2u, u32(ask(0), 5));
  EXPECT_EQ(200u, u32(ask(0), 9));
  EXPECT_FALSE(loop(99999));
  EXPECT_TRUE(loop(1));
  EXPECT_EQ(3u, u32(ask(0), 5));
  EXPECT_EQ(3, ask(0)[17]);
}

// Number 2 and 3 were never measured: they stay out, and the others keep their number and so their time.
TEST_F(SamplesTest, MissedStepsLeaveAGap) {
  fill(2);
  r.battery_mv = 500;
  r.received = 40;
  EXPECT_TRUE(loop(3 * STEP + 60000));
  r.battery_mv = 600;
  EXPECT_FALSE(loop(STEP - 60001));
  EXPECT_TRUE(loop(1));

  Bytes a = ask(0);
  EXPECT_EQ(6u, u32(a, 5));
  EXPECT_EQ(0u, u32(a, 9));
  EXPECT_EQ(0u, u32(a, 13));
  ASSERT_EQ(2, a[17]);          // stops at the gap
  EXPECT_EQ(2u, u16(a, 18 + ONE));

  for (uint32_t first : { 2, 3, 4 }) {
    a = ask(first);             // goes on after it
    EXPECT_EQ(4u, u32(a, 13));
    ASSERT_EQ(2, a[17]);
    EXPECT_EQ(500u, u16(a, 18));
    EXPECT_EQ(40u, u16(a, 18 + 10));   // what was counted since the last sample
    EXPECT_EQ(600u, u16(a, 18 + ONE));
  }
}

TEST_F(SamplesTest, GapInAFullRingHidesTheOldSamples) {
  fill(400);
  loop(11 * STEP);
  std::vector<uint32_t> numbers;
  for (uint32_t next = 0;;) {
    const Bytes a = ask(next);
    if (a[17] == 0) break;
    for (int i = 0; i < a[17]; i++) numbers.push_back(u32(a, 13) + i);
    next = u32(a, 13) + a[17];
  }
  ASSERT_EQ(278u, numbers.size());
  EXPECT_EQ(411u - 288, numbers.front());
  EXPECT_EQ(399u, numbers[276]);
  EXPECT_EQ(410u, numbers.back());
}

TEST_F(SamplesTest, GapLongerThanTheRing) {
  fill(300);
  loop(5000 * STEP);
  const Bytes a = ask(0);
  EXPECT_EQ(5300u, u32(a, 5));
  EXPECT_EQ(5299u, u32(a, 13));
  EXPECT_EQ(1, a[17]);
  EXPECT_EQ(18u + ONE, a.size());
}

TEST_F(SamplesTest, MillisGoRound) {
  const uint32_t steps = 0xFFFFFFFFu / STEP;   // 49 days
  fill(steps);
  EXPECT_FALSE(loop(STEP - 1));
  EXPECT_LT(now, STEP);                        // it went round
  EXPECT_EQ(299u, u32(ask(0), 9));
  r.battery_mv++;
  EXPECT_TRUE(loop(1));
  fill(3);
  const Bytes a = ask(steps - 1);
  EXPECT_EQ(steps + 4, u32(a, 5));
  ASSERT_EQ(5, a[17]);
  for (int i = 0; i < 5; i++) EXPECT_EQ((uint16_t)(steps + i), u16(a, 18 + i * ONE));
}

// ---- the hooks in the companion --------------------------------------------------

static std::string readSource(const char* path) {
  std::ifstream file(path);
  EXPECT_TRUE(file.is_open()) << "cannot read " << path;
  std::stringstream s;
  s << file.rdbuf();
  std::string text = std::regex_replace(s.str(), std::regex("//[^\n]*"), "");
  return std::regex_replace(text, std::regex("\\s+"), " ");
}

TEST(SamplesHook, HooksAreInTheirPlaces) {
  const std::string mesh = readSource("examples/companion_radio/MyMesh.cpp");
  EXPECT_NE(std::string::npos, mesh.find("BaseChatMesh::loop(); dmcTempRadioLoop(); dmcSampleLoop();"));
  // Before the question whether an app listens.
  EXPECT_NE(std::string::npos, mesh.find("const uint8_t raw[], int len) { dmcHeard(raw, len); if (_serial->isConnected()"));
  EXPECT_NE(std::string::npos, mesh.find("} else if (dmcSendSamples(len) || dmcRxLogCommand(len)) { } else { writeErrFrame(ERR_CODE_ILLEGAL_ARG);"));
}

// Reading the battery can be slow and switches a pin on some boards.
TEST(SamplesHook, MeasuresOnlyWhenASampleIsDue) {
  const std::string hook = readSource("examples/companion_radio/CompanionSamplesHook.cpp");
  const size_t due = hook.find("if (!_samples.due(now)) return;"), battery = hook.find("getBattMilliVolts");
  ASSERT_NE(std::string::npos, due);
  ASSERT_NE(std::string::npos, battery);
  EXPECT_LT(due, battery);
  EXPECT_EQ(std::string::npos, hook.find("getBattMilliVolts", battery + 1));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
