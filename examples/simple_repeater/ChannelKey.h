#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// CLI helpers for the private-channel watch list and the minimum SNR gate.
// Header-only and dependency-free so they run on the `native` env.

namespace ChannelKey {

  inline int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }

  // A hashtag channel name as the apps use it: '#' plus at least one byte. The
  // key is derived from the whole name including the '#', so "bots" would
  // derive a key no app uses and never match anything.
  inline bool isHashtagName(const char* name) {
    return name != nullptr && name[0] == '#' && name[1] != '\0';
  }

  // A channel PSK as 32 or 64 hex digits (a 128- or 256-bit key). Fills the
  // 32-byte `out`, zero-padded, and returns the key length in bytes; 0 when
  // the text is not a key (nothing is written then).
  inline int parseHex(const char* s, uint8_t* out) {
    if (s == nullptr || out == nullptr) return 0;
    size_t n = strlen(s);
    if (n != 32 && n != 64) return 0;
    for (size_t i = 0; i < n; i++) {
      if (hexNibble(s[i]) < 0) return 0;
    }
    memset(out, 0, 32);
    for (size_t i = 0; i < n / 2; i++) {
      out[i] = (uint8_t)((hexNibble(s[2 * i]) << 4) | hexNibble(s[2 * i + 1]));
    }
    return (int)(n / 2);
  }
}

// Minimum SNR gate, in quarter dB like the radio reports it (Packet::_snr).
#define FILTER_SNR_OFF  (-128)   // sentinel: gate off
#define FILTER_SNR_MIN  (-120)   // -30 dB
#define FILTER_SNR_MAX  80       // +20 dB

namespace SnrGate {

  // True when a packet heard at `snr_q` (quarter dB) is too weak to relay.
  inline bool tooWeak(int8_t snr_q, int8_t min_q) {
    return min_q != FILTER_SNR_OFF && snr_q < min_q;
  }

  // "off", or dB with up to two decimals ("-7", "-7.5", "4.25") inside
  // -30..+20, rounded down to the radio's quarter-dB steps.
  inline bool parse(const char* s, int8_t* out) {
    if (s == nullptr || out == nullptr || s[0] == '\0') return false;
    if (strcmp(s, "off") == 0) {
      *out = FILTER_SNR_OFF;
      return true;
    }
    const char* p = s;
    bool neg = false;
    if (*p == '-' || *p == '+') neg = *p++ == '-';
    int whole = 0, digits = 0;
    while (*p >= '0' && *p <= '9') {
      whole = whole * 10 + (*p++ - '0');
      if (++digits > 2) return false;
    }
    if (digits == 0) return false;
    int hundredths = 0;
    if (*p == '.') {
      p++;
      int fd = 0;
      while (*p >= '0' && *p <= '9') {
        if (++fd > 2) return false;
        hundredths = hundredths * 10 + (*p++ - '0');
      }
      if (fd == 0) return false;
      if (fd == 1) hundredths *= 10;
    }
    if (*p != '\0') return false;
    int h = whole * 100 + hundredths;            // hundredths of a dB
    int q = neg ? -((h + 24) / 25) : h / 25;     // quarter steps, toward -inf
    if (q < FILTER_SNR_MIN || q > FILTER_SNR_MAX) return false;
    *out = (int8_t)q;
    return true;
  }

  // Quarter dB as text: "-7.5", "4", "-0.25".
  inline void format(char* out, size_t cap, int8_t q) {
    int v = q < 0 ? -q : q;
    int frac = (v % 4) * 25;
    const char* sign = q < 0 ? "-" : "";
    if (frac == 0) snprintf(out, cap, "%s%d", sign, v / 4);
    else if (frac == 50) snprintf(out, cap, "%s%d.5", sign, v / 4);
    else snprintf(out, cap, "%s%d.%02d", sign, v / 4, frac);
  }
}
