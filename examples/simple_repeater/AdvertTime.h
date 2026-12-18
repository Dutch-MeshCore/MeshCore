#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "MessageAge.h"

// `filter advert time`: the timestamp check on relayed adverts.
//
//  - Replay: an advert whose timestamp is not newer than the last one relayed
//    from the same origin. A node stamps every advert it sends with its own
//    clock, so an older (or equal) stamp is a recording played back. Origins
//    whose clock looks unset (stamp before MessageAge::CLOCK_SET_AFTER) are never
//    judged: such a node restarts from the same boot date after every reboot.
//  - Future: an advert stamped more than `skew` minutes ahead of this
//    repeater's clock, only while that clock is set.
//
// The per-origin advert window (AdvertLimiter) keeps a Bloom set, which can say
// "seen" but cannot hold a value per origin, so the last timestamps live in a
// table of their own: ADVTIME_SETS x ADVTIME_WAYS slots of 8 bytes (2 KB),
// keyed on a salted hash of the full public key. A full set gives up the slot
// with the oldest timestamp, so the origins heard least recently are the ones
// forgotten; a forgotten origin is simply not checked for replays until it is
// relayed again. RAM stays fixed however many nodes advertise.
//
// Header-only and clock-free (the caller passes both times) so it runs on the
// `native` env.

#define ADVTIME_KEY_LEN       32     // full public key
#define ADVTIME_SETS          64
#define ADVTIME_WAYS          4
#define ADVTIME_SKEW_DEFAULT  60     // minutes
#define ADVTIME_SKEW_MAX      10080  // one week, like `filter age`

enum AdvertTimeVerdict : uint8_t {
  ADVTIME_PASS = 0,
  ADVTIME_REPLAY,
  ADVTIME_FUTURE,
};

class AdvertTime {
  struct Slot {
    uint32_t tag;   // 0 = empty
    uint32_t ts;    // last relayed advert timestamp
  };
  Slot _slots[ADVTIME_SETS][ADVTIME_WAYS];
  uint32_t _salt;

  static uint32_t mix(uint32_t h) {
    h ^= h >> 16;
    h *= 0x85EBCA6BUL;
    h ^= h >> 13;
    h *= 0xC2B2AE35UL;
    h ^= h >> 16;
    return h;
  }

  uint32_t hash(const uint8_t* key) const {
    uint32_t h = 2166136261UL ^ _salt;
    for (int i = 0; i < ADVTIME_KEY_LEN; i++) {
      h ^= key[i];
      h *= 16777619UL;
    }
    h = mix(h);
    return h ? h : 1;   // 0 marks an empty slot
  }

  static uint32_t limitAhead(uint32_t now, uint16_t skew_mins) {
    return now + (uint32_t)skew_mins * 60UL;
  }

  // A slot recorded while our clock was unset can hold a stamp far ahead of the
  // real time; once the clock is set such a slot is ignored, or the origin
  // would read as replaying until real time catches up.
  static bool stale(const Slot& s, uint32_t now, uint16_t skew_mins) {
    return MessageAge::clockSet(now) && s.ts > limitAhead(now, skew_mins);
  }

  Slot* find(uint32_t tag) {
    Slot* set = _slots[tag % ADVTIME_SETS];
    for (int w = 0; w < ADVTIME_WAYS; w++) {
      if (set[w].tag == tag) return &set[w];
    }
    return nullptr;
  }

  const Slot* find(uint32_t tag) const {
    return const_cast<AdvertTime*>(this)->find(tag);
  }

public:
  AdvertTime() : _salt(0x7A11C0DEUL) { clear(); }

  void clear() { memset(_slots, 0, sizeof(_slots)); }

  // Per-boot salt, so nobody can grind keys that share a slot tag with a given
  // node on every repeater. Forgets every origin.
  void setSalt(uint32_t salt) {
    _salt = salt;
    clear();
  }

  int getCount() const {
    int n = 0;
    for (int s = 0; s < ADVTIME_SETS; s++) {
      for (int w = 0; w < ADVTIME_WAYS; w++) {
        if (_slots[s][w].tag != 0) n++;
      }
    }
    return n;
  }
  int getCapacity() const { return ADVTIME_SETS * ADVTIME_WAYS; }

  // Judges the advert of `key` stamped `ts`, against our clock `now`. Records
  // nothing: call record() once the advert is really relayed.
  AdvertTimeVerdict check(const uint8_t* key, uint32_t ts, uint32_t now, uint16_t skew_mins) const {
    if (key == nullptr) return ADVTIME_PASS;
    if (MessageAge::clockSet(now) && ts > limitAhead(now, skew_mins)) return ADVTIME_FUTURE;
    if (!MessageAge::clockSet(ts)) return ADVTIME_PASS;   // origin's clock unset: never a replay

    const Slot* s = find(hash(key));
    if (s != nullptr && !stale(*s, now, skew_mins) && ts <= s->ts) return ADVTIME_REPLAY;
    return ADVTIME_PASS;
  }

  // Remembers `ts` as the latest relayed stamp of `key`.
  void record(const uint8_t* key, uint32_t ts, uint32_t now, uint16_t skew_mins) {
    if (key == nullptr || !MessageAge::clockSet(ts)) return;
    uint32_t tag = hash(key);
    Slot* s = find(tag);
    if (s != nullptr) {
      if (ts > s->ts || stale(*s, now, skew_mins)) s->ts = ts;
      return;
    }
    // new origin: an empty slot, else a stale one, else the oldest stamp
    Slot* set = _slots[tag % ADVTIME_SETS];
    Slot* victim = nullptr;
    for (int w = 0; w < ADVTIME_WAYS && victim == nullptr; w++) {
      if (set[w].tag == 0) victim = &set[w];
    }
    for (int w = 0; w < ADVTIME_WAYS && victim == nullptr; w++) {
      if (stale(set[w], now, skew_mins)) victim = &set[w];
    }
    if (victim == nullptr) {
      victim = &set[0];
      for (int w = 1; w < ADVTIME_WAYS; w++) {
        if (set[w].ts < victim->ts) victim = &set[w];
      }
    }
    victim->tag = tag;
    victim->ts = ts;
  }

  // CLI value of `filter advert time <skew minutes>`: 1 to ADVTIME_SKEW_MAX.
  static bool parseSkew(const char* v, uint16_t* out) {
    if (v == nullptr || out == nullptr || v[0] == '\0' || strlen(v) > 5) return false;
    for (const char* c = v; *c; c++) {
      if (*c < '0' || *c > '9') return false;
    }
    long n = atol(v);
    if (n < 1 || n > ADVTIME_SKEW_MAX) return false;
    *out = (uint16_t)n;
    return true;
  }
};
