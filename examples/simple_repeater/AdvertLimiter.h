#pragma once

#include <stdint.h>
#include <string.h>

// Per-origin advert rate limiter: each node's flood advert is forwarded at
// most once per window, so a node that re-advertises every few minutes stops
// being re-flooded by this repeater while it still stays reachable through it
// once per window. Complements the per-type rate limiter, which caps the total
// advert budget and would otherwise drop legitimate nodes together with the
// chatty one.
//
// Memory is fixed no matter how many nodes advertise: the window is cut into a
// ring of ADVERT_BUCKETS time buckets, each a Bloom-style bitset. An origin
// that passes is recorded in the current bucket only; it is held back while
// any live bucket holds it. A bucket is wiped when the ring comes round to it
// again, so a recorded origin is held back for at least the window and at most
// one bucket span longer. Origins are keyed on the full 32-byte public key,
// hashed with a per-boot salt into ADVERT_PROBES independent bit positions.
//
// A Bloom set never forgets an origin it holds, so a repeat inside the window
// is always caught. It can wrongly report an origin it never saw (all its bits
// set by others); such a node is merely held back until the buckets that
// produced the false hit age out. With ADVERT_NOMINAL origins per window,
// spread over time, that happens to about 2 adverts in 100.
//
// Time is millis-based and only ever compared by unsigned subtraction, so the
// 49-day wrap is harmless. Header-only and dependency-free so it runs on the
// `native` env.

#define ADVERT_KEY_LEN      32     // full public key
#define ADVERT_MAX_HOURS    720    // 30 days; keeps hours*3600*1000 inside uint32
#define ADVERT_BUCKETS      8      // time buckets in the ring
#define ADVERT_BUCKET_BITS  4096   // bits per bucket (512 bytes)
#define ADVERT_PROBES       4      // bit positions per origin
// Origins per window the structure is sized for (false hits stay around 2%).
// More still works, with a steadily rising share of delayed newcomers.
#define ADVERT_NOMINAL      (ADVERT_BUCKETS * 256)

class AdvertLimiter {
  uint8_t _bits[ADVERT_BUCKETS][ADVERT_BUCKET_BITS / 8];
  uint16_t _count[ADVERT_BUCKETS];   // origins recorded per bucket
  uint32_t _span_ms;                 // time covered by one bucket
  uint32_t _cur_start;               // millis at which the current bucket began
  uint32_t _salt;
  uint8_t _cur;                      // bucket new origins are recorded in
  bool _started;                     // _cur_start is valid
  uint16_t _hours;                   // 0 = off

  // FNV-1a over the key, folded with the salt, then a murmur-style finaliser.
  static uint32_t mix(uint32_t h) {
    h ^= h >> 16;
    h *= 0x85EBCA6BUL;
    h ^= h >> 13;
    h *= 0xC2B2AE35UL;
    h ^= h >> 16;
    return h;
  }

  void positions(const uint8_t* key, uint16_t* pos) const {
    uint32_t h = 2166136261UL ^ _salt;
    for (int i = 0; i < ADVERT_KEY_LEN; i++) {
      h ^= key[i];
      h *= 16777619UL;
    }
    uint32_t h1 = mix(h);
    uint32_t h2 = mix(h ^ 0x9E3779B9UL ^ (_salt << 1)) | 1u;   // odd step: probes never repeat a cycle early
    for (int i = 0; i < ADVERT_PROBES; i++) {
      pos[i] = (uint16_t)((h1 + (uint32_t)i * h2) % ADVERT_BUCKET_BITS);
    }
  }

  bool holds(int b, const uint16_t* pos) const {
    for (int i = 0; i < ADVERT_PROBES; i++) {
      if ((_bits[b][pos[i] >> 3] & (1u << (pos[i] & 7))) == 0) return false;
    }
    return true;
  }

  void wipe(int b) {
    memset(_bits[b], 0, sizeof(_bits[b]));
    _count[b] = 0;
  }

  // Moves the ring forward to `now`, wiping every bucket that falls out.
  void advance(uint32_t now_ms) {
    if (!_started) {
      _started = true;
      _cur_start = now_ms;
      return;
    }
    uint32_t elapsed = now_ms - _cur_start;   // unsigned: wrap-safe
    if ((uint64_t)elapsed >= (uint64_t)_span_ms * ADVERT_BUCKETS) {
      clear();   // silent for a whole ring: nothing recorded is still live
      _started = true;
      _cur_start = now_ms;
      return;
    }
    while (elapsed >= _span_ms) {
      _cur = (uint8_t)((_cur + 1) % ADVERT_BUCKETS);
      wipe(_cur);   // the oldest bucket becomes the new current one
      _cur_start += _span_ms;
      elapsed -= _span_ms;
    }
  }

public:
  AdvertLimiter() : _span_ms(0), _cur_start(0), _salt(0x5EED1234UL), _cur(0), _started(false), _hours(0) {
    clear();
  }

  // Changing the window clears every origin: the bucket span depends on it.
  void setWindowHours(uint16_t hours) {
    if (hours > ADVERT_MAX_HOURS) hours = ADVERT_MAX_HOURS;
    if (hours == _hours) return;
    _hours = hours;
    uint32_t window_ms = (uint32_t)hours * 3600UL * 1000UL;
    // ring of N buckets, N-1 of them full spans behind the current one: an
    // origin is held back for at least the whole window
    _span_ms = hours == 0 ? 0 : (window_ms + (ADVERT_BUCKETS - 2)) / (ADVERT_BUCKETS - 1);
    clear();
  }
  uint16_t getWindowHours() const { return _hours; }
  uint32_t getSpanMs() const { return _span_ms; }

  // Origins currently remembered (each one recorded once per window).
  int getCount() const {
    int n = 0;
    for (int b = 0; b < ADVERT_BUCKETS; b++) n += _count[b];
    return n;
  }
  int getCapacity() const { return ADVERT_NOMINAL; }

  // Reseeds the probe positions (and forgets every origin, whose bits no
  // longer line up). A per-boot salt keeps anyone from grinding keys that
  // shadow a given node on every repeater alike.
  void setSalt(uint32_t salt) {
    _salt = salt;
    clear();
  }

  void clear() {
    memset(_bits, 0, sizeof(_bits));
    memset(_count, 0, sizeof(_count));
    _cur = 0;
    _started = false;
  }

  // True when the advert from `key` (ADVERT_KEY_LEN bytes) may be forwarded
  // now, without recording it: false when the same origin already passed
  // inside the current window (or, rarely, a false hit stands in for it).
  // A caller with later checks of its own records the origin with record()
  // only once the advert is really relayed, so an advert some later check
  // drops is not held back for the whole window as well.
  bool check(const uint8_t* key, uint32_t now_ms) {
    if (_hours == 0 || key == nullptr) return true;

    advance(now_ms);

    uint16_t pos[ADVERT_PROBES];
    positions(key, pos);
    for (int b = 0; b < ADVERT_BUCKETS; b++) {
      if (_count[b] > 0 && holds(b, pos)) return false;
    }
    return true;
  }

  // Records an origin as relayed in the current bucket. Call right after a
  // check() that returned true.
  void record(const uint8_t* key) {
    if (_hours == 0 || key == nullptr || !_started) return;
    uint16_t pos[ADVERT_PROBES];
    positions(key, pos);
    for (int i = 0; i < ADVERT_PROBES; i++) _bits[_cur][pos[i] >> 3] |= (uint8_t)(1u << (pos[i] & 7));
    if (_count[_cur] < 0xFFFF) _count[_cur]++;
  }

  // check() and record() in one: true when the advert may be forwarded now,
  // and then it is recorded.
  bool allow(const uint8_t* key, uint32_t now_ms) {
    if (!check(key, now_ms)) return false;
    record(key);
    return true;
  }
};
