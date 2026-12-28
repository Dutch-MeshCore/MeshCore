#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <helpers/MeshClock.h>

// DMC: the clock of a companion without an app beside it: NTP over Wi-Fi and the time of the mesh. Both are off until
// somebody turns them on.
//
// At a start a companion puts its clock at its newest contact, so that it does not go back. That time is only a
// guess: until something moves the clock away from it, MeshClock may set it although it looks like a real one.
//
// NTP knows the time best. While it answers, the mesh leaves the clock alone and so does an app, whose phone can be
// minutes off.
//
// This header holds no network and no clock, so it runs on `native`. The rest is in CompanionClockHook.cpp.

#define CCLOCK_SERVER_MAX  64            // incl. the terminator
#define CCLOCK_SERVER      "pool.ntp.org"

enum class ClockCommand : uint8_t { None, NtpGet, NtpSet, NtpStatus, ServerGet, ServerSet, Mesh, Invalid };

struct ClockCommandParsed {
  ClockCommand cmd;
  const char* arg;   // ServerSet: the name, empty for the default. Mesh: what follows. Invalid: the reply.
  bool on;           // NtpSet
};

class CompanionClock {
public:
  static constexpr uint32_t GUESS_TOLERANCE = 60;          // a clock that is further from the guess was set
  static constexpr uint32_t NTP_KEEPS = 7UL * 3600UL;      // it asks every 3 hours, so 2 answers can get lost
  static constexpr uint32_t NTP_MIN_STEP = 2;              // smaller differences are left alone

  MeshClock mesh;

  explicit CompanionClock(uint32_t min_epoch) : mesh(min_epoch) { }

  // Once, before anything else can set the clock.
  void begin(uint32_t now, uint32_t uptime) {
    _guess = now - uptime;
    _known = false;
  }
  bool known() const { return _known; }

  // Called regularly. True: set the clock to *new_time.
  bool poll(uint32_t now, uint32_t uptime, uint32_t* new_time) {
    if (!_known && absDiff(now, _guess + uptime) > GUESS_TOLERANCE) _known = true;
    if (!mesh.poll(now, uptime, new_time, !_known)) return false;
    _known = true;
    return true;
  }

  // An NTP server says that it is `time`. True: set the clock to that.
  bool ntpAnswer(uint32_t time, uint32_t now, uint32_t uptime) {
    _ntp_wrong = !mesh.plausible(time);
    if (_ntp_wrong) return false;
    _ntp_step = (int64_t)time - (int64_t)now;
    _ntp_at = uptime;
    _ntp_answered = true;
    _known = true;
    mesh.markExternal(MeshClock::SRC_NTP);
    return absDiff(time, now) >= NTP_MIN_STEP;
  }
  // Another server, or NTP was turned off or on.
  void ntpRestart() { _ntp_answered = _ntp_wrong = false; }
  bool ntpKeeps(uint32_t uptime) const { return _ntp_answered && uptime - _ntp_at <= NTP_KEEPS; }

  // The reply to `get ntp.status`, in words that the page knows too.
  void ntpStatus(bool on, bool wifi, uint32_t uptime, char* reply, size_t size) const {
    if (!on) snprintf(reply, size, "> off");
    else if (_ntp_answered) {
      char step[16];
      MeshClock::formatStep(_ntp_step, step, sizeof(step));
      snprintf(reply, size, "> synced %lus ago, step %s", (unsigned long)(uptime - _ntp_at), step);
    }
    else if (!wifi) snprintf(reply, size, "> no Wi-Fi");
    else if (_ntp_wrong) snprintf(reply, size, "> wrong time from the server");
    else snprintf(reply, size, "> waiting for an answer");
  }

  // A host name or an IPv4 address.
  static bool serverValid(const char* name) {
    const size_t len = strlen(name);
    if (len == 0 || len >= CCLOCK_SERVER_MAX) return false;
    for (size_t i = 0; i < len; i++) {
      const char c = name[i], before = i ? name[i - 1] : '.';
      const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
      if (!plain && c != '.' && c != '-') return false;
      if ((c == '.' || c == '-') && (before == '.' || i + 1 == len)) return false;
      if (c == '.' && before == '-') return false;
    }
    return true;
  }

  static ClockCommandParsed parse(const char* text) {
    const char* rest;
    if ((rest = after(text, "clock mesh")) != nullptr) return { ClockCommand::Mesh, rest, false };
    if (strcmp(text, "get ntp") == 0) return { ClockCommand::NtpGet, nullptr, false };
    if (strcmp(text, "get ntp.status") == 0) return { ClockCommand::NtpStatus, nullptr, false };
    if (strcmp(text, "get ntp.server") == 0) return { ClockCommand::ServerGet, nullptr, false };
    if ((rest = after(text, "set ntp.server")) != nullptr) {
      if (strcmp(rest, "none") == 0) return { ClockCommand::ServerSet, "", false };
      if (serverValid(rest)) return { ClockCommand::ServerSet, rest, false };
      return { ClockCommand::Invalid, "Error: use set ntp.server <name or IPv4 address>|none", false };
    }
    if ((rest = after(text, "set ntp")) != nullptr) {
      const bool on = strcmp(rest, "on") == 0;
      if (on || strcmp(rest, "off") == 0) return { ClockCommand::NtpSet, nullptr, on };
      return { ClockCommand::Invalid, "Error: use set ntp on|off", false };
    }
    return { ClockCommand::None, nullptr, false };
  }

private:
  uint32_t _guess = 0;          // what the clock said at the start of the radio
  bool _known = false;          // did anything set the clock since then?
  bool _ntp_answered = false, _ntp_wrong = false;
  uint32_t _ntp_at = 0;         // uptime of the last answer
  int64_t _ntp_step = 0;

  static uint32_t absDiff(uint32_t a, uint32_t b) { return a > b ? a - b : b - a; }

  // What follows `word`, null when the text does not start with it as a whole word.
  static const char* after(const char* text, const char* word) {
    const size_t n = strlen(word);
    if (strncmp(text, word, n) != 0 || (text[n] != 0 && text[n] != ' ')) return nullptr;
    text += n;
    while (*text == ' ') text++;
    return text;
  }
};

// A day before this firmware was built: the earliest time that can be true. In CompanionClockHook.cpp.
uint32_t companionClockMinEpoch();
