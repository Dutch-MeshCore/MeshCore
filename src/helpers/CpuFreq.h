#pragma once

#include <stdint.h>

// CPU clock choices for the `cpu.freq` setting. Only clocks that keep the
// APB bus at 80 MHz are offered, so UART, SPI, WiFi and BLE keep working.
// 0 means "the board's build default" (no change at boot).

#define CPU_FREQ_DEFAULT 0

// Highest clock the chip runs at: 240 MHz on ESP32/S2/S3, 160 MHz on the
// RISC-V parts (C3, C6, H2). 0 = platform without a runtime clock setting.
static inline uint16_t cpuFreqMaxMHz() {
#if defined(ESP32)
  #if defined(CONFIG_IDF_TARGET_ESP32C3) || defined(CONFIG_IDF_TARGET_ESP32C6) || defined(CONFIG_IDF_TARGET_ESP32H2)
  return 160;
  #else
  return 240;
  #endif
#else
  return 0;
#endif
}

// Lowest clock offered. Observer builds keep WiFi, TLS (MQTT broker sessions,
// JWT signing) and the web config server running next to the radio; at 80 MHz
// a TLS handshake takes several seconds and broker connects time out, so they
// refuse 80 MHz. A stored 80 from another build is then ignored at boot
// (ESP32Board::setCpuFreqMHz rejects it and the build default stays).
#ifndef CPU_FREQ_MIN_MHZ
  #if defined(WITH_MQTT_BRIDGE) || defined(WITH_WEBCONFIG)
    #define CPU_FREQ_MIN_MHZ 160
  #else
    #define CPU_FREQ_MIN_MHZ 80
  #endif
#endif

static inline bool isValidCpuFreqMHz(uint16_t mhz, uint16_t max_mhz, uint16_t min_mhz = CPU_FREQ_MIN_MHZ) {
  if (max_mhz == 0) return false;
  if (mhz != 80 && mhz != 160 && mhz != 240) return false;
  return mhz >= min_mhz && mhz <= max_mhz;
}
