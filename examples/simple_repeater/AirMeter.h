#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Airtime per neighbour over the past hour. The last hop of a flood's path is
// the repeater we just heard it from, so each copy received, duplicates
// included, is credited to that hop. `filter air` lists the totals and
// `filter air gate` stops relaying for a neighbour that reached the limit.
//
// A neighbour is keyed on the first 2 bytes of its hash: the origin of a packet
// picks the hop width, so one repeater turns up as both 2- and 3-byte hops.
// 1-byte hops are shared by too many nodes and are not metered.
//
// The hour is a ring of 12 bins of 5 minutes. The current bin is only partly
// filled, so the window spans 55 to 60 minutes and never overstates an hour.
// Header-only and firmware-free so it runs on `native`; the caller passes `now`.

#define AIR_NEIGHBOURS   32
#define AIR_BINS         12
#define AIR_BIN_MS       300000UL
#define AIR_HOUR_MS      (AIR_BINS * AIR_BIN_MS)
#define AIR_UNIT_MS      5        // a full bin is 60000 units, so it fits 16 bits
#define AIR_LIMIT_AUTO   0        // the legal limit of the tuned frequency
#define AIR_LIMIT_MAX    100

// Stored raw in /filter_prefs.
struct AirPrefs {
  uint8_t gate = 0;                  // 1 = stop relaying for a neighbour over the limit
  uint8_t limit = AIR_LIMIT_AUTO;    // percent of an hour, or AIR_LIMIT_AUTO
};
static_assert(sizeof(AirPrefs) == 2, "AirPrefs is stored raw in /filter_prefs");

class AirMeter {
public:
  AirMeter() { clear(); }

  void clear() {
    memset(_slots, 0, sizeof(_slots));
    _cur = 0;
    _started = false;
    _bin_start = 0;
  }

  // The neighbour a flood was heard from; false when the path cannot tell.
  static bool lastHop(const uint8_t* path, uint8_t hash_size, uint8_t hash_count, uint16_t* id) {
    if (hash_count == 0 || hash_size < 2) return false;
    const uint8_t* hop = path + (size_t)(hash_count - 1) * hash_size;
    *id = (uint16_t)((hop[0] << 8) | hop[1]);
    return true;
  }

  void record(uint16_t id, uint32_t airtime_ms, uint32_t now) {
    uint32_t units = (airtime_ms + AIR_UNIT_MS / 2) / AIR_UNIT_MS;
    if (units == 0) return;
    advance(now);
    Slot* s = find(id);
    if (s == nullptr) {
      // a free slot, else the quietest neighbour's: made-up hops push each
      // other out, never a busy neighbour
      s = &_slots[0];
      for (Slot& c : _slots) {
        if (sum(c) < sum(*s)) s = &c;
      }
      memset(s, 0, sizeof(*s));
      s->id = id;
    }
    uint32_t v = s->bin[_cur] + units;
    s->bin[_cur] = v > 0xFFFF ? 0xFFFF : (uint16_t)v;
  }

  // Airtime of one neighbour in the past hour, in ms.
  uint32_t usedMs(uint16_t id, uint32_t now) {
    advance(now);
    const Slot* s = find(id);
    return s == nullptr ? 0 : sum(*s) * AIR_UNIT_MS;
  }

  // The rank-th busiest neighbour (0 = busiest); false past the last one.
  bool top(int rank, uint32_t now, uint16_t* id, uint32_t* used_ms) {
    advance(now);
    for (int i = 0; i < AIR_NEIGHBOURS; i++) {
      uint32_t mine = sum(_slots[i]);
      if (mine == 0) continue;
      int ahead = 0;
      for (int j = 0; j < AIR_NEIGHBOURS; j++) {
        uint32_t other = sum(_slots[j]);
        if (other > mine || (other == mine && j < i)) ahead++;
      }
      if (ahead != rank) continue;
      *id = _slots[i].id;
      *used_ms = mine * AIR_UNIT_MS;
      return true;
    }
    return false;
  }

private:
  struct Slot {
    uint16_t id;
    uint16_t bin[AIR_BINS];   // all zero = free
  };

  static uint32_t sum(const Slot& s) {
    uint32_t n = 0;
    for (uint16_t b : s.bin) n += b;
    return n;
  }

  Slot* find(uint16_t id) {
    for (Slot& s : _slots) {
      if (s.id == id && sum(s) > 0) return &s;
    }
    return nullptr;
  }

  // Unsigned subtraction, so it holds across the millis() wrap.
  void advance(uint32_t now) {
    if (!_started) {
      _started = true;
      _bin_start = now;
      return;
    }
    uint32_t steps = (now - _bin_start) / AIR_BIN_MS;
    if (steps == 0) return;
    _bin_start += steps * AIR_BIN_MS;
    if (steps > AIR_BINS) steps = AIR_BINS;
    while (steps-- > 0) {
      _cur = (uint8_t)((_cur + 1) % AIR_BINS);
      for (Slot& s : _slots) s.bin[_cur] = 0;
    }
  }

  Slot _slots[AIR_NEIGHBOURS];
  uint32_t _bin_start;
  uint8_t _cur;
  bool _started;
};
