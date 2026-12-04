#pragma once

#include <stdint.h>

// Receive duty cycle ("rx power save") timing for SX126x-class radios.
//
// In duty-cycle receive the radio repeats: listen for rx_us, sleep for
// sleep_us. A packet is only caught if the radio is awake long enough
// *inside the sender's preamble* to detect it. Two conditions keep that true:
//
//  1. Capture. The sender's preamble lasts P symbols. Worst case, it starts
//     just too late in a listen window to be detected there (less than m
//     symbols of that window left), so the next window must still fall in the
//     preamble with m symbols to spare:
//          P >= m + off + m      ->   off <= (P - 2m) symbols
//     where m is the number of symbols the radio needs to detect a preamble
//     and off is the whole time it does not listen per cycle, including the
//     wake-up/sleep transition.
//
//  2. Post-preamble timeout. When the radio detects a preamble it restarts its
//     cycle timer with 2*rx + sleep (sleep as programmed, without the
//     transition). If the header has not arrived by then it goes back to
//     sleep and the packet is lost. Worst case the preamble was detected after
//     only m symbols, so the rest of the preamble, the sync word + start frame
//     delimiter (4.25 symbols), the explicit header (8 symbols) and a 1 symbol
//     margin must fit:
//          2*rx + (off - transition) >= (P - m + 13.25) symbols
//
// The listen window is the larger of m symbols and what (2) requires.
// Levels trade margin for savings by choosing m:
//   level 1 (safe):     m = 12 symbols  (16 at SF5/6)
//   level 2 (balanced): m =  8 symbols  (12 at SF5/6) - the Semtech minimum preamble
//   level 3 (max):      m =  6 symbols  (10 at SF5/6) - the minimum the LoRaWAN stack listens for
//
// P is the preamble the *sender* uses. MeshCore sends 32 symbols at SF5-8 and
// 16 at SF9-12 (firmware v1.16 and later; older firmware sent 16 everywhere).

#define RXPS_LEVEL_OFF  0
#define RXPS_LEVEL_MAX  3

// sync word + SFD (4.25) + explicit header (8) + 1 symbol margin, in quarter symbols
#define RXPS_HEADER_QSYMS  53

struct RxDutyTiming {
  uint32_t symbol_us;      // one LoRa symbol
  uint32_t rx_us;          // listen window per cycle
  uint32_t sleep_us;       // not listening per cycle, including the transition
  uint32_t detect_syms;    // m
  uint16_t listen_permille;// rx / (rx + sleep), in 1/1000
};

enum RxDutyResult {
  RXPS_OK = 0,
  RXPS_ERR_PARAMS,        // level, SF or bandwidth out of range
  RXPS_ERR_NO_ROOM,       // preamble too short for any sleep at this level
};

// Minimum number of symbols the radio has to listen to detect a preamble at this level.
uint32_t rxDutyDetectSymbols(uint8_t sf, uint8_t level);

// Computes the listen/sleep timing. transition_us is the radio's sleep->listen
// overhead (wake-up + oscillator/TCXO start-up); sleep must exceed it by at
// least 1 ms or there is nothing to gain.
RxDutyResult calcRxDutyTiming(uint8_t sf, float bw_khz, uint16_t preamble_syms, uint8_t level,
                              uint32_t transition_us, RxDutyTiming* out);

// Parses "off", "0".."3". Returns false on anything else.
bool parseRxDutyLevel(const char* s, uint8_t* level);
