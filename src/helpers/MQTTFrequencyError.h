#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "MQTTPrefsStorage.h"

// DMC: how far the transmitter of a packet was beside our own frequency (set mqttN.freqerror).
//
// All brokers get the same packet message. The frequency error is only for the brokers in the slot mask, so it is
// added to the finished message after the other brokers had theirs.

static const int32_t MQTT_FREQ_ERROR_UNKNOWN = INT32_MIN;   // a sent packet, or a radio that does not measure it

// For auto. Not the brokers of mqttDefaultExtrasForPreset(): a custom broker has to ask for it.
static inline bool mqttFrequencyErrorForPreset(const char* preset_name) {
  return preset_name != nullptr &&
         (strncmp(preset_name, "dutchmeshcore", 13) == 0 || strcmp(preset_name, "meshcore-analyzer-eu") == 0);
}

// Bit i set = slot i gets it.
static inline uint8_t mqttFrequencyErrorSlots(const MQTTPrefs* prefs, int slot_count) {
  if (!prefs) return 0;
  uint8_t mask = 0;
  for (int i = 0; i < slot_count && i < MQTT_PREFS_SLOT_COUNT; i++) {
    const uint8_t mode = prefs->mqtt_slot_freq_error[i];
    if (mode == MQTT_FREQ_ERROR_ON ||
        (mode == MQTT_FREQ_ERROR_AUTO && mqttFrequencyErrorForPreset(prefs->mqtt_slot_preset[i]))) {
      mask |= (uint8_t)(1u << i);
    }
  }
  return mask;
}

// Adds "freq_error" in Hz at the end of a JSON object, as text like SNR and RSSI. Gives the new length. A message
// without room for it stays as it is.
static inline size_t mqttAddFrequencyError(char* json, size_t len, size_t size, int32_t hz) {
  if (hz == MQTT_FREQ_ERROR_UNKNOWN || len < 3 || json[len - 1] != '}') return len;
  char field[40];
  const int n = snprintf(field, sizeof(field), ",\"freq_error\":\"%ld\"}", (long)hz);
  if (len + n > size) return len;
  memcpy(&json[len - 1], field, n + 1);   // over the last }, and with the 0 at the end
  return len - 1 + n;
}
