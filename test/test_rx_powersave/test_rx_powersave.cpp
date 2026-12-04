#include <gtest/gtest.h>
#include "helpers/radiolib/RxDutyCycle.h"
#include "helpers/CpuFreq.h"

namespace {

uint16_t meshPreamble(uint8_t sf) { return sf <= 8 ? 32 : 16; }   // what MeshCore sends

// Brute-force check of one timing: for every phase at which a sender's
// preamble can start relative to our listen/sleep cycle, the radio must
// (a) be awake for detect_syms symbols in a row inside the preamble, and
// (b) still be listening when the header ends, given the 2*rx + sleep timer
//     the radio arms on preamble detection.
// Returns the number of phases that would lose the packet.
int lostPhases(const RxDutyTiming& t, uint16_t preamble_syms, uint32_t transition_us, uint32_t step_us) {
  const uint64_t cycle = (uint64_t)t.rx_us + t.sleep_us;
  const uint64_t pre_us = (uint64_t)preamble_syms * t.symbol_us;
  const uint64_t need = (uint64_t)t.detect_syms * t.symbol_us;
  const uint64_t hdr_end_rel = pre_us + (uint64_t)t.symbol_us * 49 / 4;   // + sync/SFD 4.25 + header 8
  int lost = 0;
  for (uint64_t t0 = 0; t0 < cycle; t0 += step_us) {
    const uint64_t pre_end = t0 + pre_us;
    bool detected = false;
    uint64_t det_at = 0;
    for (uint64_t k = 0; k * cycle < pre_end + cycle; k++) {
      uint64_t ws = k * cycle, we = ws + t.rx_us;
      uint64_t s = ws > t0 ? ws : t0;
      uint64_t e = we < pre_end ? we : pre_end;
      if (e > s && e - s >= need) { detected = true; det_at = s + need; break; }
    }
    if (!detected) { lost++; continue; }
    uint64_t timer_end = det_at + 2ULL * t.rx_us + (t.sleep_us - transition_us);
    if (timer_end < t0 + hdr_end_rel) lost++;
  }
  return lost;
}

}  // namespace

TEST(RxDutyCycle, RejectsBadParams) {
  RxDutyTiming t;
  EXPECT_EQ(RXPS_ERR_PARAMS, calcRxDutyTiming(4, 125.0f, 32, 1, 0, &t));
  EXPECT_EQ(RXPS_ERR_PARAMS, calcRxDutyTiming(13, 125.0f, 32, 1, 0, &t));
  EXPECT_EQ(RXPS_ERR_PARAMS, calcRxDutyTiming(8, 0.0f, 32, 1, 0, &t));
  EXPECT_EQ(RXPS_ERR_PARAMS, calcRxDutyTiming(8, 62.5f, 32, 0, 0, &t));
  EXPECT_EQ(RXPS_ERR_PARAMS, calcRxDutyTiming(8, 62.5f, 32, 4, 0, &t));
  EXPECT_EQ(RXPS_ERR_PARAMS, calcRxDutyTiming(8, 62.5f, 32, 1, 0, nullptr));
}

TEST(RxDutyCycle, SymbolTime) {
  RxDutyTiming t;
  ASSERT_EQ(RXPS_OK, calcRxDutyTiming(8, 62.5f, 32, 2, 0, &t));
  EXPECT_EQ(4096u, t.symbol_us);                 // 256 / 62.5 kHz
  ASSERT_EQ(RXPS_OK, calcRxDutyTiming(7, 125.0f, 32, 2, 0, &t));
  EXPECT_EQ(1024u, t.symbol_us);
  ASSERT_EQ(RXPS_OK, calcRxDutyTiming(7, 41.7f, 32, 3, 0, &t));
  EXPECT_EQ(3070u, t.symbol_us);                 // 128 / 41.7 rounded up
}

// The DMC default: 869.618 MHz, BW 62.5, SF8, 32-symbol preamble, TCXO 5 ms.
TEST(RxDutyCycle, DmcDefaultNumbers) {
  RxDutyTiming t;
  ASSERT_EQ(RXPS_OK, calcRxDutyTiming(8, 62.5f, 32, 2, 6000, &t));
  EXPECT_EQ(8u, t.detect_syms);
  EXPECT_EQ(16u * 4096, t.sleep_us);             // P - 2m = 16 symbols
  // 2*rx + (65536 - 6000) >= (24 + 13.25) * 4096 = 152576  ->  rx >= 46520
  EXPECT_EQ(46520u, t.rx_us);
  EXPECT_EQ(415, t.listen_permille);
}

TEST(RxDutyCycle, HigherLevelListensLess) {
  RxDutyTiming l1, l2, l3;
  ASSERT_EQ(RXPS_OK, calcRxDutyTiming(8, 62.5f, 32, 1, 6000, &l1));
  ASSERT_EQ(RXPS_OK, calcRxDutyTiming(8, 62.5f, 32, 2, 6000, &l2));
  ASSERT_EQ(RXPS_OK, calcRxDutyTiming(8, 62.5f, 32, 3, 6000, &l3));
  EXPECT_GT(l1.listen_permille, l2.listen_permille);
  EXPECT_GT(l2.listen_permille, l3.listen_permille);
}

TEST(RxDutyCycle, NoRoomWithShortPreamble) {
  RxDutyTiming t;
  // SF9+ uses 16 symbols: 2m = 16 at level 2, 24 at level 1
  EXPECT_EQ(RXPS_ERR_NO_ROOM, calcRxDutyTiming(10, 62.5f, 16, 1, 6000, &t));
  EXPECT_EQ(RXPS_ERR_NO_ROOM, calcRxDutyTiming(10, 62.5f, 16, 2, 6000, &t));
  // level 3 leaves 4 symbols = 65 ms at SF10/62.5: allowed
  EXPECT_EQ(RXPS_OK, calcRxDutyTiming(10, 62.5f, 16, 3, 6000, &t));
  // sleep must beat transition + 1 ms: 4 symbols at SF7/500 kHz is 1.024 ms
  EXPECT_EQ(RXPS_OK, calcRxDutyTiming(7, 500.0f, 16, 3, 0, &t));       // 1024 us > 0 + 1 ms
  EXPECT_EQ(RXPS_ERR_NO_ROOM, calcRxDutyTiming(7, 500.0f, 16, 3, 100, &t));  // 1024 us <= 100 us + 1 ms
}

TEST(RxDutyCycle, Sf5And6NeedMoreSymbols) {
  EXPECT_EQ(16u, rxDutyDetectSymbols(5, 1));
  EXPECT_EQ(12u, rxDutyDetectSymbols(6, 2));
  EXPECT_EQ(10u, rxDutyDetectSymbols(6, 3));
  EXPECT_EQ(6u, rxDutyDetectSymbols(7, 3));
  EXPECT_EQ(0u, rxDutyDetectSymbols(7, 0));
}

// Every combination the CLI can reach must catch a preamble at every phase.
TEST(RxDutyCycle, NeverLosesAPreambleAtAnyPhase) {
  const float bws[] = { 7.8f, 31.25f, 41.7f, 62.5f, 125.0f, 250.0f, 500.0f };
  const uint32_t transitions[] = { 1000, 6000 };
  int checked = 0;
  for (uint8_t sf = 5; sf <= 12; sf++) {
    for (float bw : bws) {
      for (uint8_t level = 1; level <= RXPS_LEVEL_MAX; level++) {
        for (uint32_t tr : transitions) {
          RxDutyTiming t;
          uint16_t p = meshPreamble(sf);
          if (calcRxDutyTiming(sf, bw, p, level, tr, &t) != RXPS_OK) continue;
          EXPECT_GE(t.rx_us, t.detect_syms * t.symbol_us);
          EXPECT_LE(t.sleep_us + 2 * t.detect_syms * t.symbol_us, (uint32_t)p * t.symbol_us);
          uint32_t step = t.symbol_us / 8 ? t.symbol_us / 8 : 1;
          EXPECT_EQ(0, lostPhases(t, p, tr, step))
              << "sf=" << (int)sf << " bw=" << bw << " level=" << (int)level << " tr=" << tr;
          checked++;
        }
      }
    }
  }
  EXPECT_GT(checked, 50);
}

// A sender with a shorter preamble than we planned for (pre-v1.16 firmware at
// SF7/8 sends 16 symbols) can be missed: the simulation must notice that.
TEST(RxDutyCycle, SimulationDetectsShortSenderPreamble) {
  RxDutyTiming t;
  ASSERT_EQ(RXPS_OK, calcRxDutyTiming(8, 62.5f, 32, 2, 6000, &t));
  EXPECT_GT(lostPhases(t, 16, 6000, 512), 0);
}

TEST(RxDutyCycle, ParseLevel) {
  uint8_t l = 99;
  EXPECT_TRUE(parseRxDutyLevel("off", &l)); EXPECT_EQ(0, l);
  EXPECT_TRUE(parseRxDutyLevel("0", &l));   EXPECT_EQ(0, l);
  EXPECT_TRUE(parseRxDutyLevel("3", &l));   EXPECT_EQ(3, l);
  EXPECT_FALSE(parseRxDutyLevel("4", &l));
  EXPECT_FALSE(parseRxDutyLevel("on", &l));
  EXPECT_FALSE(parseRxDutyLevel("12", &l));
  EXPECT_FALSE(parseRxDutyLevel("", &l));
}

TEST(CpuFreq, Validation) {
  EXPECT_TRUE(isValidCpuFreqMHz(80, 240));
  EXPECT_TRUE(isValidCpuFreqMHz(160, 240));
  EXPECT_TRUE(isValidCpuFreqMHz(240, 240));
  EXPECT_FALSE(isValidCpuFreqMHz(240, 160));     // C3/C6
  EXPECT_TRUE(isValidCpuFreqMHz(160, 160));
  EXPECT_FALSE(isValidCpuFreqMHz(40, 240));      // would drop APB below 80 MHz
  EXPECT_FALSE(isValidCpuFreqMHz(120, 240));
  EXPECT_FALSE(isValidCpuFreqMHz(0, 240));
  EXPECT_FALSE(isValidCpuFreqMHz(80, 0));        // no runtime clock on this platform
  EXPECT_EQ(0, cpuFreqMaxMHz());                 // native build
  EXPECT_FALSE(isValidCpuFreqMHz(80, 240, 160));  // observer floor: WiFi + TLS need 160 MHz
  EXPECT_TRUE(isValidCpuFreqMHz(160, 240, 160));
  EXPECT_TRUE(isValidCpuFreqMHz(240, 240, 160));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
