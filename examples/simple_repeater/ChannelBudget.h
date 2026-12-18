#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Daily budget for channels that are not on the whitelist (`filter whitelist
// limit`). Instead of dropping every group packet on an unlisted channel, each
// channel hash byte may send `limit` packets per period (a day). One over it
// and the byte is blocked until the daily check; at the check a byte that went
// over stays blocked for one more period, every other byte starts afresh. A
// byte that keeps going over while blocked therefore stays blocked.
//
// Channels are told apart by their hash byte only (the key of an unlisted
// channel is unknown), so channels sharing a byte share a budget. 256 counters
// of 2 bytes, a 32-byte block map and a few words: about 570 bytes of RAM, fixed.
//
// The check runs at a set UTC hour, judged by the clock, but every gap between
// two checks is measured on uptime, which the clock cannot move:
// * no two checks less than CHECK_MIN_GAP_MS apart, so a clock that jumps
//   ahead (or back and forth over the check hour) never releases a block early;
// * a check is forced once CHECK_MAX_GAP_MS have gone by, so a check hour the
//   clock skipped (a jump back, an hour lost) is caught up;
// * without a set clock the check simply runs every 24 hours of uptime.
// Before the first check nothing is blocked "one more period" yet, so that
// check is not held back by the minimum gap: it can only start penalties.
//
// The state lives in RAM only and starts empty at boot (see the docs for why).
// Header-only and clock-free (the caller passes millis() and the epoch time),
// so it runs on `native`.

#define BUDGET_LIMIT_MAX 9999   // `filter whitelist limit` range is 1..this

class ChannelBudget {
public:
  static const uint32_t HOUR_MS = 3600UL * 1000UL;
  static const uint32_t CHECK_MIN_GAP_MS = 20UL * HOUR_MS;
  static const uint32_t CHECK_MAX_GAP_MS = 26UL * HOUR_MS;
  static const uint32_t UPTIME_PERIOD_MS = 24UL * HOUR_MS;

  struct Stats {
    uint32_t passed = 0;    // unlisted-channel packets relayed within their budget
    uint32_t over = 0;      // unlisted-channel packets dropped as over budget or blocked
    uint32_t checks = 0;    // daily checks run since boot
  };

private:
  uint16_t _count[256];      // packets seen this period, per hash byte (saturating)
  uint8_t _held[32];         // bit set: over in the previous period, blocked this whole one
  uint32_t _last_ms;         // uptime of the last check (or of start())
  uint32_t _last_epoch;      // clock at the last check; 0 = no set clock seen since then
  bool _checked;             // a check has run since start()
  Stats _stats;

  bool held(uint8_t h) const { return (_held[h >> 3] >> (h & 7)) & 1; }
  void setHeld(uint8_t h, bool on) {
    if (on) _held[h >> 3] |= (uint8_t)(1u << (h & 7));
    else _held[h >> 3] &= (uint8_t)~(1u << (h & 7));
  }

public:
  // 1 Jan 2026 UTC, the same threshold as MessageAge::clockSet().
  static const uint32_t CLOCK_SET_AFTER = 1767225600;

  static bool clockSet(uint32_t epoch) { return epoch >= CLOCK_SET_AFTER; }

  // Days since the epoch, counted from `hour` UTC instead of midnight: it goes
  // up by one at each check hour.
  static uint32_t checkDay(uint32_t epoch, uint8_t hour) {
    uint32_t shift = (uint32_t)hour * 3600UL;
    return epoch >= shift ? (epoch - shift) / 86400UL : 0;
  }

  ChannelBudget() { start(0, 0); }

  // Forget every count and block and start a new period at `now_ms`.
  void start(uint32_t now_ms, uint32_t epoch) {
    memset(_count, 0, sizeof(_count));
    memset(_held, 0, sizeof(_held));
    _last_ms = now_ms;
    _last_epoch = clockSet(epoch) ? epoch : 0;
    _checked = false;
  }

  // `filter whitelist limit reset`: every byte gets a fresh budget; the
  // schedule is kept.
  void clearCounts() {
    memset(_count, 0, sizeof(_count));
    memset(_held, 0, sizeof(_held));
  }

  void resetStats() { _stats = Stats(); }
  const Stats& stats() const { return _stats; }

  // Whether the daily check is due. Pure: tick() acts on it.
  bool due(uint32_t now_ms, uint32_t epoch, uint8_t hour) const {
    uint32_t gap = now_ms - _last_ms;   // unsigned: right across a millis() wrap
    if (_checked && gap < CHECK_MIN_GAP_MS) return false;
    if (gap >= CHECK_MAX_GAP_MS) return true;
    if (!clockSet(epoch)) return gap >= UPTIME_PERIOD_MS;
    if (_last_epoch == 0) return false;   // clock just set: tick() records it first
    return checkDay(epoch, hour) > checkDay(_last_epoch, hour);
  }

  // Runs the daily check when it is due; true when it ran. Call it before
  // every allow() and before showing the state.
  bool tick(uint32_t now_ms, uint32_t epoch, uint8_t hour, uint16_t limit) {
    // The first set clock after an unset one only marks where the period is;
    // the jump itself never counts as passing a check hour.
    if (_last_epoch == 0 && clockSet(epoch) && !due(now_ms, epoch, hour)) {
      _last_epoch = epoch;
      return false;
    }
    if (!due(now_ms, epoch, hour)) return false;
    check(limit);
    _last_ms = now_ms;
    _last_epoch = clockSet(epoch) ? epoch : 0;
    _checked = true;
    if (_stats.checks < 0xFFFFFFFFu) _stats.checks++;
    return true;
  }

  // The check itself: a byte that went over stays blocked one more period.
  void check(uint16_t limit) {
    for (int h = 0; h < 256; h++) {
      setHeld((uint8_t)h, _count[h] > limit);
      _count[h] = 0;
    }
  }

  // One group packet on an unlisted channel with hash byte `h`: counts it and
  // says whether it may be relayed.
  bool allow(uint8_t h, uint16_t limit) {
    if (_count[h] < 0xFFFF) _count[h]++;
    bool ok = !held(h) && _count[h] <= limit;
    if (ok) {
      if (_stats.passed < 0xFFFFFFFFu) _stats.passed++;
    } else {
      if (_stats.over < 0xFFFFFFFFu) _stats.over++;
    }
    return ok;
  }

  uint16_t count(uint8_t h) const { return _count[h]; }
  bool isHeld(uint8_t h) const { return held(h); }
  bool blocked(uint8_t h, uint16_t limit) const { return held(h) || _count[h] > limit; }

  int blockedCount(uint16_t limit) const {
    int n = 0;
    for (int h = 0; h < 256; h++) {
      if (blocked((uint8_t)h, limit)) n++;
    }
    return n;
  }

  // About how many seconds until the next check, for display: the next check
  // hour, but no sooner than the minimum gap allows and no later than the
  // forced catch-up; 24 hours of uptime without a set clock.
  uint32_t secsToNextCheck(uint32_t now_ms, uint32_t epoch, uint8_t hour) const {
    uint32_t gap = now_ms - _last_ms;
    if (!clockSet(epoch)) return gap >= UPTIME_PERIOD_MS ? 0 : (UPTIME_PERIOD_MS - gap) / 1000UL;
    uint32_t held_back = (_checked && gap < CHECK_MIN_GAP_MS) ? (CHECK_MIN_GAP_MS - gap) / 1000UL : 0;
    uint32_t secs;
    if (_last_epoch != 0 && checkDay(epoch, hour) > checkDay(_last_epoch, hour)) {
      secs = held_back;   // the check hour has passed; only the minimum gap is left
    } else {
      secs = 86400UL - (epoch - (uint32_t)hour * 3600UL) % 86400UL;
      if (secs < held_back) secs = held_back;
    }
    uint32_t forced = gap >= CHECK_MAX_GAP_MS ? 0 : (CHECK_MAX_GAP_MS - gap) / 1000UL;
    return secs < forced ? secs : forced;
  }

  // `filter whitelist limit list`: every byte with a count or a block, blocked
  // ones first, each group by count, most first. "5A:312 over" went over this
  // period, "C3:4 held" went over the one before. Clipped entries end in "..".
  void formatList(char* out, size_t cap, uint16_t limit) const {
    if (out == nullptr || cap == 0) return;
    out[0] = '\0';
    size_t len = 0;
    bool clipped = false;
    int listed = 0;
    // Two passes, blocked then counting; within each, the largest count first.
    // 256 bytes x a handful of passes is cheap next to a radio packet.
    for (int pass = 0; pass < 2 && !clipped; pass++) {
      uint8_t done[32];
      memset(done, 0, sizeof(done));
      for (;;) {
        int best = -1;
        for (int h = 0; h < 256; h++) {
          if ((done[h >> 3] >> (h & 7)) & 1) continue;
          bool is_blocked = blocked((uint8_t)h, limit);
          if ((pass == 0) != is_blocked) continue;
          if (!is_blocked && _count[h] == 0) continue;
          if (best < 0 || _count[h] > _count[best]) best = h;
        }
        if (best < 0) break;
        done[best >> 3] |= (uint8_t)(1u << (best & 7));
        char item[24];
        const char* tag = "";
        if (pass == 0) tag = held((uint8_t)best) ? " held" : " over";
        int n = snprintf(item, sizeof(item), "%s%02X:%u%s", listed > 0 ? ", " : "", (unsigned)best,
                         (unsigned)_count[best], tag);
        if (n < 0 || len + (size_t)n + 3 > cap) {   // keep room for ".."
          clipped = true;
          break;
        }
        memcpy(out + len, item, (size_t)n + 1);
        len += (size_t)n;
        listed++;
      }
    }
    if (listed == 0) {
      snprintf(out, cap, "None");
    } else if (clipped) {
      memcpy(out + len, "..", 3);
    }
  }
};
