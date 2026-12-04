#include "RxDutyCycle.h"
#include <string.h>

uint32_t rxDutyDetectSymbols(uint8_t sf, uint8_t level) {
  static const uint8_t base[RXPS_LEVEL_MAX] = { 12, 8, 6 };
  if (level < 1 || level > RXPS_LEVEL_MAX) return 0;
  uint32_t m = base[level - 1];
  if (sf <= 6) m += 4;   // SF5/6 need a longer preamble to lock
  return m;
}

RxDutyResult calcRxDutyTiming(uint8_t sf, float bw_khz, uint16_t preamble_syms, uint8_t level,
                              uint32_t transition_us, RxDutyTiming* out) {
  if (out == nullptr || sf < 5 || sf > 12 || !(bw_khz >= 7.0f && bw_khz <= 1700.0f)
      || level < 1 || level > RXPS_LEVEL_MAX) {
    return RXPS_ERR_PARAMS;
  }

  // symbol time in us = 2^SF / BW(kHz) * 1000; rounded up so every guard errs long
  uint32_t bw_hz = (uint32_t)(bw_khz * 1000.0f + 0.5f);
  uint64_t num = (uint64_t)1000000ULL << sf;
  uint32_t symbol_us = (uint32_t)((num + bw_hz - 1) / bw_hz);

  uint32_t m = rxDutyDetectSymbols(sf, level);
  if (preamble_syms <= 2 * m) return RXPS_ERR_NO_ROOM;

  // (1) capture: everything not spent listening fits in P - 2m symbols.
  //     Rounded down, so the radio never sleeps longer than allowed.
  uint32_t sleep_us = (preamble_syms - 2 * m) * symbol_us;
  if (sleep_us <= transition_us + 1000) return RXPS_ERR_NO_ROOM;
  uint32_t prog_sleep_us = sleep_us - transition_us;   // what the radio is told to sleep

  // (2) post-preamble timeout: 2*rx + prog_sleep must cover the rest of the
  //     preamble plus sync word and header. Rounded up.
  uint64_t need_us = ((uint64_t)((preamble_syms - m) * 4 + RXPS_HEADER_QSYMS) * symbol_us + 3) / 4;
  uint32_t rx_us = m * symbol_us;
  if (need_us > prog_sleep_us) {
    uint32_t half = (uint32_t)((need_us - prog_sleep_us + 1) / 2);
    if (half > rx_us) rx_us = half;
  }

  out->symbol_us = symbol_us;
  out->rx_us = rx_us;
  out->sleep_us = sleep_us;
  out->detect_syms = m;
  out->listen_permille = (uint16_t)(((uint64_t)rx_us * 1000 + (rx_us + sleep_us) / 2) / (rx_us + sleep_us));
  return RXPS_OK;
}

bool parseRxDutyLevel(const char* s, uint8_t* level) {
  if (s == nullptr || level == nullptr) return false;
  if (strcmp(s, "off") == 0) { *level = RXPS_LEVEL_OFF; return true; }
  if (s[0] >= '0' && s[0] <= '0' + RXPS_LEVEL_MAX && s[1] == 0) {
    *level = (uint8_t)(s[0] - '0');
    return true;
  }
  return false;
}
