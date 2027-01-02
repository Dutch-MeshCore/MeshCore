#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../simple_repeater/SenderRules.h"

// Remembers the channel messages shown last, so a message with the same channel,
// sender and text can be recognised when it comes in again as a new packet: the
// mesh's own duplicate check only knows copies of the same packet. Spaces at the
// ends of the sender and the text do not count, a replay often differs in those.
// Header-only and free of clock and radio, so it runs on `native`.

// Upper bound of `filter echo`, in minutes: one day.
#define FILTER_ECHO_MAX_MINS 1440

#ifdef DMC_NO_FILTER_BIG_RULES
  #define FILTER_ECHO_COUNT 32
#else
  #define FILTER_ECHO_COUNT 128   // 1 KB
#endif

class EchoMemory {
  struct Shown {
    uint32_t key;     // 0 = empty
    uint32_t at_ms;
  };
  Shown _shown[FILTER_ECHO_COUNT];
  uint8_t _next = 0;   // the oldest one

  // FNV-1a over the length and the bytes between the outer spaces.
  static uint32_t add(uint32_t hash, const char* s, size_t len) {
    while (len > 0 && FilterRules::isSpace((uint8_t)s[len - 1])) len--;
    while (len > 0 && FilterRules::isSpace((uint8_t)s[0])) { s++; len--; }
    hash = (hash ^ (uint8_t)len) * 16777619UL;
    for (size_t i = 0; i < len; i++) hash = (hash ^ (uint8_t)s[i]) * 16777619UL;
    return hash;
  }

public:
  EchoMemory() { clear(); }

  void clear() {
    memset(_shown, 0, sizeof(_shown));
    _next = 0;
  }

  static uint32_t keyOf(uint32_t channel, const FilterRules::GroupText& gt) {
    uint32_t key = add(add(2166136261UL ^ channel, gt.sender, gt.sender_len), gt.text, gt.text_len);
    return key != 0 ? key : 1;
  }

  // Was it shown less than `mins` minutes ago? Forgets what is older, so no entry
  // is still there when millis() wraps.
  bool wasShown(uint32_t key, uint32_t now_ms, uint16_t mins) {
    bool found = false;
    for (Shown& s : _shown) {
      if (s.key == 0) continue;
      if (now_ms - s.at_ms >= (uint32_t)mins * 60000UL) s.key = 0;
      else if (s.key == key) found = true;
    }
    return found;
  }

  void remember(uint32_t key, uint32_t now_ms) {
    _shown[_next].key = key;
    _shown[_next].at_ms = now_ms;
    _next = (uint8_t)((_next + 1) % FILTER_ECHO_COUNT);
  }
};
