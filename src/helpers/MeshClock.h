#pragma once

#include <stdint.h>
#include <string.h>
#include <stdio.h>

// Mesh clock sync: a node with no GPS, NTP or battery-backed RTC estimates UTC
// from the timestamps in the signed adverts it hears.
//
// Every verified advert gives one sample: the origin's advert timestamp, kept as
// an offset against our own uptime ("UTC at our boot" according to that origin),
// so a sample keeps its meaning however long it waits in the batch. Samples are
// deduplicated per origin, and expire after the batch timeout. When at least
// `quorum` origins agree within `window` seconds of the batch median, and they
// are a majority of the batch, the clock is set to their median.
//
// Ownership rules:
//  - the first sync only happens while the clock is still unset (before the
//    firmware build time);
//  - a clock that was already set at boot, set by an admin, or set by GPS is
//    never touched (state STANDBY);
//  - once we did set it, a re-sync is tried every RESYNC_INTERVAL_SECS to
//    correct drift, stepping at most RESYNC_MAX_STEP_SECS either way;
//  - if the clock moves away from where our own sync put it, someone else set
//    it, and we stand down.
//
// Header-only and clock-free (the caller passes RTC time and uptime) so it
// runs on `native`. Advert timestamps are not a root of trust: identities cost
// nothing to make, so this gives a plausible time, not an authoritative one.

#ifndef MESH_CLOCK_MAX_SOURCES
  #define MESH_CLOCK_MAX_SOURCES  16
#endif

#define MESH_CLOCK_KEY_LEN  8   // pubkey prefix used to tell origins apart

class MeshClock {
public:
  // Quorum: distinct origins that must agree. Large quorums (30+) are never
  // reached on real meshes, because most adverts a repeater hears in a few
  // hours come from the same handful of neighbours. 5 is reachable within an
  // hour or two on a typical mesh, and with the majority rule a forged time
  // needs at least 5 colluding identities that also outnumber honest ones.
  static constexpr uint8_t  QUORUM_DEFAULT = 5;
  static constexpr uint8_t  QUORUM_MIN = 3;    // below 3 a single liar can win a tie
  static constexpr uint8_t  QUORUM_MAX = MESH_CLOCK_MAX_SOURCES;

  // Agreement window around the median, seconds. Flood adverts arrive seconds
  // to a minute after they were stamped and many clocks are a minute or two
  // off; the protections this feeds (`filter age`, the week-wide malformed
  // check) work in minutes, so 5 minutes is accurate enough and still agrees.
  static constexpr uint16_t WINDOW_DEFAULT = 300;
  static constexpr uint16_t WINDOW_MIN = 10;
  static constexpr uint16_t WINDOW_MAX = 3600;

  // Batch timeout, minutes: a sample older than this drops out of the batch.
  static constexpr uint16_t TIMEOUT_DEFAULT = 360;
  static constexpr uint16_t TIMEOUT_MIN = 10;
  static constexpr uint16_t TIMEOUT_MAX = 1440;

  // Samples stamped more than this after the firmware build time are rejected.
  static constexpr uint32_t FUTURE_SPAN_SECS = 5UL * 365UL * 86400UL;

  static constexpr uint32_t RESYNC_INTERVAL_SECS = 6UL * 3600UL;  // drift check after our own sync
  static constexpr uint32_t RESYNC_MIN_STEP_SECS = 30;     // smaller corrections are left alone
  static constexpr uint32_t RESYNC_MAX_STEP_SECS = 600;    // larger ones are refused as suspect
  static constexpr uint32_t TAMPER_TOLERANCE_SECS = 60;    // clock moved by someone else

  enum State : uint8_t {
    OFF,      // feature disabled
    WAITING,  // clock unset, collecting samples for the first sync
    SYNCED,   // we set the clock, re-syncing for drift
    STANDBY   // the clock belongs to someone else: hands off
  };

  enum Source : uint8_t {
    SRC_NONE,
    SRC_PRESET,  // the clock was already set when the feature looked at it
    SRC_ADMIN,   // `time` / `clock sync`
    SRC_GPS,
    SRC_OTHER,   // clock moved away from our own sync
    SRC_NTP      // companions, see CompanionClock.h
  };

  explicit MeshClock(uint32_t min_epoch) : _min_epoch(min_epoch) {
    _quorum = QUORUM_DEFAULT;
    _window = WINDOW_DEFAULT;
    _timeout_mins = TIMEOUT_DEFAULT;
    _state = OFF;
    _source = SRC_NONE;
    _count = 0;
    _sync_time = _sync_uptime = 0;
    _last_step = 0;
    _syncs = 0;
    _refused = 0;
    _rejected = 0;
  }

  // ---- configuration --------------------------------------------------------

  void setEnabled(bool on) {
    if (on) {
      if (_state == OFF) {   // from off: start over, ownership is decided again
        _state = WAITING;
        _source = SRC_NONE;
        _count = 0;
      }
    } else {
      _state = OFF;
      _count = 0;
    }
  }
  bool isEnabled() const { return _state != OFF; }

  bool setQuorum(uint32_t q) {
    if (q < QUORUM_MIN || q > QUORUM_MAX) return false;
    _quorum = (uint8_t)q;
    return true;
  }
  bool setWindow(uint32_t secs) {
    if (secs < WINDOW_MIN || secs > WINDOW_MAX) return false;
    _window = (uint16_t)secs;
    return true;
  }
  bool setTimeout(uint32_t mins) {
    if (mins < TIMEOUT_MIN || mins > TIMEOUT_MAX) return false;
    _timeout_mins = (uint16_t)mins;
    return true;
  }
  uint8_t getQuorum() const { return _quorum; }
  uint16_t getWindow() const { return _window; }
  uint16_t getTimeout() const { return _timeout_mins; }

  // ---- inputs ---------------------------------------------------------------

  bool plausible(uint32_t ts) const {
    return ts >= _min_epoch && ts - _min_epoch <= FUTURE_SPAN_SECS;
  }

  // A verified advert from `pub_key` stamped `ts`, heard at `uptime` seconds.
  // Returns true if it is in the batch (new origin or newer stamp of a known one).
  bool addSample(const uint8_t* pub_key, uint32_t ts, uint32_t uptime) {
    if (_state != WAITING && _state != SYNCED) return false;
    if (!plausible(ts) || ts < uptime) {
      _rejected++;
      return false;
    }
    expire(uptime);
    uint32_t offset = ts - uptime;
    int slot = -1;
    for (int i = 0; i < _count; i++) {
      if (memcmp(_samples[i].key, pub_key, MESH_CLOCK_KEY_LEN) == 0) { slot = i; break; }
    }
    if (slot < 0) {
      if (_count < MESH_CLOCK_MAX_SOURCES) {
        slot = _count++;
      } else {   // full: the oldest sample makes room
        slot = 0;
        for (int i = 1; i < _count; i++) {
          if ((int32_t)(_samples[i].heard - _samples[slot].heard) < 0) slot = i;
        }
      }
      memcpy(_samples[slot].key, pub_key, MESH_CLOCK_KEY_LEN);
    }
    _samples[slot].offset = offset;
    _samples[slot].heard = uptime;
    return true;
  }

  // The clock was set by someone else (admin command, GPS): never touch it again
  // until the feature is turned off and on.
  void markExternal(Source src) {
    if (_state == OFF || _state == STANDBY) return;
    _state = STANDBY;
    _source = src;
    _count = 0;
  }

  // Called regularly with the current RTC time and uptime. Returns true when the
  // clock should be set to *new_time now; the sync is recorded on that basis.
  // guessed: the caller knows that this time is only a guess, however late it is.
  bool poll(uint32_t rtc_now, uint32_t uptime, uint32_t* new_time, bool guessed = false) {
    if (_state != WAITING && _state != SYNCED) return false;
    expire(uptime);

    if (_state == WAITING) {
      if (rtc_now >= _min_epoch && !guessed) {   // already set by something we do not know
        markExternal(SRC_PRESET);
        return false;
      }
    } else {
      uint32_t expected = _sync_time + (uptime - _sync_uptime);
      if (absDiff(rtc_now, expected) > TAMPER_TOLERANCE_SECS) {
        markExternal(SRC_OTHER);
        return false;
      }
      if (uptime - _sync_uptime < RESYNC_INTERVAL_SECS) return false;
    }

    uint32_t est;
    if (!agreed(uptime, &est)) return false;

    if (_state == SYNCED) {
      uint32_t step = absDiff(est, rtc_now);
      if (step > RESYNC_MAX_STEP_SECS) {   // too far for drift: refuse, try again later
        _refused++;
        _count = 0;
        _sync_time = rtc_now;
        _sync_uptime = uptime;
        return false;
      }
      if (step < RESYNC_MIN_STEP_SECS) {   // still in step: confirmed, nothing to do
        _count = 0;
        _sync_time = rtc_now;
        _sync_uptime = uptime;
        return false;
      }
    }

    _last_step = (int64_t)est - (int64_t)rtc_now;
    _sync_time = est;
    _sync_uptime = uptime;
    _syncs++;
    _state = SYNCED;
    _count = 0;
    *new_time = est;
    return true;
  }

  // ---- status ---------------------------------------------------------------

  State getState() const { return _state; }
  Source getSource() const { return _source; }
  int getSourceCount() const { return _count; }
  uint32_t getSyncCount() const { return _syncs; }
  uint32_t getRefusedCount() const { return _refused; }
  uint32_t getRejectedCount() const { return _rejected; }
  int64_t getLastStep() const { return _last_step; }
  // RTC time right after the last sync (0 = never synced)
  uint32_t getLastSyncTime() const { return _syncs ? _sync_time : 0; }

  static const char* stateName(State s) {
    switch (s) {
      case WAITING: return "waiting";
      case SYNCED:  return "synced";
      case STANDBY: return "standby";
      default:      return "off";
    }
  }
  static const char* sourceName(Source s) {
    switch (s) {
      case SRC_PRESET: return "clock already set";
      case SRC_ADMIN:  return "set by admin";
      case SRC_GPS:    return "GPS";
      case SRC_OTHER:  return "set elsewhere";
      case SRC_NTP:    return "NTP";
      default:         return "-";
    }
  }

  // "+2y14d", "-3m", "+45s": a step in the largest whole units that fit,
  // without 64-bit printf (not available on every target).
  static void formatStep(int64_t step, char* out, size_t out_size) {
    char sign = step < 0 ? '-' : '+';
    uint64_t mag = step < 0 ? (uint64_t)(-step) : (uint64_t)step;
    uint32_t years = (uint32_t)(mag / (365ULL * 86400ULL));
    uint32_t days = (uint32_t)((mag / 86400ULL) % 365ULL);
    if (years > 0) {
      snprintf(out, out_size, "%c%luy%lud", sign, (unsigned long)years, (unsigned long)days);
    } else if (days > 0) {
      snprintf(out, out_size, "%c%lud%luh", sign, (unsigned long)days, (unsigned long)((mag / 3600ULL) % 24ULL));
    } else if (mag >= 3600) {
      snprintf(out, out_size, "%c%luh%lum", sign, (unsigned long)(mag / 3600ULL), (unsigned long)((mag / 60ULL) % 60ULL));
    } else if (mag >= 60) {
      snprintf(out, out_size, "%c%lum%lus", sign, (unsigned long)(mag / 60ULL), (unsigned long)(mag % 60ULL));
    } else {
      snprintf(out, out_size, "%c%lus", sign, (unsigned long)mag);
    }
  }

private:
  struct Sample {
    uint8_t key[MESH_CLOCK_KEY_LEN];
    uint32_t offset;   // advert timestamp minus our uptime when heard
    uint32_t heard;    // our uptime (secs) when heard
  };

  uint32_t _min_epoch;
  uint8_t _quorum;
  uint16_t _window;
  uint16_t _timeout_mins;
  State _state;
  Source _source;
  Sample _samples[MESH_CLOCK_MAX_SOURCES];
  int _count;
  uint32_t _sync_time, _sync_uptime;   // RTC time and uptime at our last sync / check
  int64_t _last_step;
  uint32_t _syncs, _refused, _rejected;

  static uint32_t absDiff(uint32_t a, uint32_t b) { return a > b ? a - b : b - a; }

  void expire(uint32_t uptime) {
    uint32_t max_age = (uint32_t)_timeout_mins * 60UL;
    int j = 0;
    for (int i = 0; i < _count; i++) {
      if (uptime - _samples[i].heard <= max_age) {
        if (j != i) _samples[j] = _samples[i];
        j++;
      }
    }
    _count = j;
  }

  // Median of the agreeing majority, as current UTC: true when at least
  // `quorum` origins lie within `window` of the batch median and they are more
  // than half of the batch.
  bool agreed(uint32_t uptime, uint32_t* est) const {
    if (_count < _quorum) return false;
    uint32_t sorted[MESH_CLOCK_MAX_SOURCES];
    int n = _count;
    for (int i = 0; i < n; i++) {
      uint32_t v = _samples[i].offset;
      int j = i;
      while (j > 0 && sorted[j - 1] > v) { sorted[j] = sorted[j - 1]; j--; }
      sorted[j] = v;
    }
    uint32_t median = sorted[(n - 1) / 2];
    int lo = -1, hi = -1;
    for (int i = 0; i < n; i++) {
      if (absDiff(sorted[i], median) <= _window) {
        if (lo < 0) lo = i;
        hi = i;
      }
    }
    int agree = hi - lo + 1;   // sorted, so the agreeing samples are contiguous
    if (agree < _quorum || agree * 2 <= n) return false;
    *est = sorted[(lo + hi) / 2] + uptime;
    return true;
  }
};
