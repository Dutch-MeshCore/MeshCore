#pragma once

// Hold one while making login secrets from the ESP hardware RNG. Used by the settings page and the `start ota` page.

#include <WiFi.h>

#ifndef CONFIG_IDF_TARGET_ESP32P4
// The ESP hardware RNG has a continuous entropy source only while an RF block
// is running. Ethernet LAN mode deliberately keeps Wi-Fi and Bluetooth down,
// so briefly start an unassociated station while creating login secrets. The
// bootloader RNG helper is intentionally not used here: ESP-IDF limits it to
// early boot, before normal RF/ADC/I2S operation begins.
class EntropyGuard {
  wifi_mode_t _previous_mode;
  bool _started_wifi;
  bool _ready;

 public:
  EntropyGuard()
      : _previous_mode(WiFi.getMode()), _started_wifi(false), _ready(true) {
    if (_previous_mode == WIFI_MODE_NULL) {
      _ready = WiFi.mode(WIFI_MODE_STA);
      _started_wifi = _ready;
    }
  }

  ~EntropyGuard() {
    if (_started_wifi) WiFi.mode(_previous_mode);
  }

  bool ready() const { return _ready; }
};
#else
// P4 keeps its SAR ADC entropy source enabled at application startup.
class EntropyGuard {
 public:
  bool ready() const { return true; }
};
#endif
