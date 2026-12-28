#pragma once

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// DMC: other radio settings for a while, with the `tempradio` command of a repeater. They are only in RAM:
// the saved settings never change, so a restart always gives the normal ones.
//
// This header holds no radio and no clock, so it runs on `native`. MyMesh calls step() in every loop and does
// what that says (CompanionTempRadioHook.cpp).

struct RadioSettings {
  float freq, bw;   // MHz, kHz
  uint8_t sf, cr;
};

class CompanionTempRadio {
public:
  static const uint32_t APPLY_DELAY = 2000;   // so that the reply gets out first
  static const long MAX_MINUTES = 10080;      // a week

  enum class Step : uint8_t {
    None,
    Apply,     // put inUse() on the radio
    Restore,   // put the saved settings on the radio
  };

  // `tempradio ...` and `get tempradio`. False: another command.
  bool handleCommand(const char* command, uint32_t now, char* reply) {
    if (strcmp(command, "get tempradio") == 0) {
      describe(now, reply);
      return true;
    }
    if (strncmp(command, "tempradio ", 10) != 0) return false;

    if (strcmp(&command[10], "off") == 0) {
      stop();
      strcpy(reply, "OK");
      return true;
    }
    RadioSettings settings;
    long minutes;
    if (!parse(&command[10], settings, minutes)) {
      strcpy(reply, "Error, invalid params");
      return true;
    }
    _next = settings;
    _minutes = (uint16_t)minutes;
    _since = now;
    _waiting = true;
    sprintf(reply, "OK - temp params for %d mins", (int)minutes);   // as CommonCLI
    return true;
  }

  // What has to happen now. While the radio sends it is left alone.
  Step step(uint32_t now, bool sending) {
    if (sending) return Step::None;
    if (_waiting) {
      if (now - _since < APPLY_DELAY) return Step::None;
      _used = _next;
      _since = now;
      _waiting = false;
      _on = true;
      return Step::Apply;
    }
    if (!_on || (!_stop && now - _since < length())) return Step::None;
    _on = _stop = false;
    return Step::Restore;
  }

  // Back to the saved settings at the next step(). Also for when new settings were saved.
  void stop() {
    _waiting = false;
    _stop = _on;
  }

  // The temporary settings that are on the radio, NULL = the saved ones are.
  const RadioSettings* inUse() const { return _on ? &_used : NULL; }

  // True for a `set radio ...` command that was accepted.
  static bool savesRadio(const char* command, const char* reply) {
    return strncmp(command, "set radio ", 10) == 0 && strncmp(reply, "OK", 2) == 0;
  }

private:
  RadioSettings _used = {}, _next = {};
  uint32_t _since = 0;      // of the command while _waiting, otherwise of the start
  uint16_t _minutes = 0;
  bool _on = false;         // _used is on the radio
  bool _waiting = false;    // _next follows
  bool _stop = false;

  uint32_t length() const { return _minutes * 60000UL; }

  void describe(uint32_t now, char* reply) const {
    if (!_waiting && (!_on || _stop)) {
      strcpy(reply, "> off");
      return;
    }
    uint32_t minutes = _minutes;
    if (!_waiting) {
      uint32_t gone = now - _since;
      minutes = gone < length() ? (length() - gone + 59999) / 60000 : 1;   // 1: it ends after this transmission
    }
    const RadioSettings& s = _waiting ? _next : _used;
    char freq[16], bw[16];
    sprintf(reply, "> %s,%s,%u,%u %u", number(freq, s.freq), number(bw, s.bw),
            (unsigned)s.sf, (unsigned)s.cr, (unsigned)minutes);
  }

  // At most three decimals, and no zeros at the end.
  static const char* number(char* out, float value) {
    unsigned long v = (unsigned long)(value * 1000.0f + 0.5f);
    int n = sprintf(out, "%lu.%03lu", v / 1000, v % 1000);
    while (out[n - 1] == '0') out[--n] = 0;
    if (out[n - 1] == '.') out[n - 1] = 0;
    return out;
  }

  // <freq>,<bw>,<sf>,<cr>,<minutes>, with the limits of CommonCLI.
  static bool parse(const char* text, RadioSettings& s, long& minutes) {
    float f[2];
    long n[3];
    for (int i = 0; i < 5; i++) {
      while (*text == ' ') text++;
      // Also stops "nan" and "inf": with -Ofast (nRF52) a range check does not.
      if (!isdigit((unsigned char)*text)) return false;
      char* end;
      if (i < 2) f[i] = strtof(text, &end);
      else n[i - 2] = strtol(text, &end, 10);
      while (*end == ' ') end++;
      if (*end != (i < 4 ? ',' : 0)) return false;
      text = end + 1;
    }
    if (!(f[0] >= 150.0f && f[0] <= 2500.0f && f[1] >= 7.0f && f[1] <= 500.0f)) return false;
    if (n[0] < 5 || n[0] > 12 || n[1] < 5 || n[1] > 8 || n[2] < 1 || n[2] > MAX_MINUTES) return false;
    s.freq = f[0];
    s.bw = f[1];
    s.sf = (uint8_t)n[0];
    s.cr = (uint8_t)n[1];
    minutes = n[2];
    return true;
  }
};
