#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Path-prefix block list: drop flood packets whose recorded path contains a
// repeater ID starting with one of the configured prefixes. Lets an operator
// isolate one upstream repeater that keeps injecting junk without needing the
// key to any channel. Header-only and dependency-free so it runs on `native`.

#define FILTER_PATH_COUNT   8   // configurable prefixes (the companion's list, and the first part of the repeater's)
#define FILTER_PATH_SLOTS   16  // the longest list: the repeater's; per-slot stats are sized for it
#define FILTER_PATH_MAX_LEN 4   // bytes per prefix (2-8 hex digits)
#define FILTER_PATH_FIRST_MAX 3 // `filter path first <n>`: at most this many hops

struct PathPrefix {
  uint8_t len;                        // 0 = empty slot
  uint8_t bytes[FILTER_PATH_MAX_LEN];
};

namespace FilterPath {

  inline int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }

  // Parses 2-8 hex digits (1-4 bytes). Rejects anything else and leaves `out`
  // untouched on failure.
  inline bool parse(const char* hex, PathPrefix* out) {
    if (hex == nullptr || out == nullptr) return false;

    size_t n = strlen(hex);
    if (n < 2 || n > 2 * FILTER_PATH_MAX_LEN || (n & 1)) return false;

    PathPrefix p;
    memset(&p, 0, sizeof(p));
    p.len = (uint8_t)(n / 2);
    for (uint8_t i = 0; i < p.len; i++) {
      int hi = hexVal(hex[2 * i]);
      int lo = hexVal(hex[2 * i + 1]);
      if (hi < 0 || lo < 0) return false;
      p.bytes[i] = (uint8_t)((hi << 4) | lo);
    }
    *out = p;
    return true;
  }

  inline void format(char* out, size_t cap, const PathPrefix& p) {
    if (out == nullptr || cap == 0) return;
    out[0] = '\0';
    size_t len = 0;
    for (uint8_t i = 0; i < p.len && i < FILTER_PATH_MAX_LEN; i++) {
      if (len + 3 > cap) break;
      snprintf(out + len, cap - len, "%02X", (unsigned)p.bytes[i]);
      len += 2;
    }
  }

  // CLI add / remove. `formatted` (2 * FILTER_PATH_MAX_LEN + 1 bytes) receives
  // the canonical upper-case prefix, or "" when `hex` did not parse, so the
  // caller can tell a bad prefix from a duplicate, a full list or a missing one.
  inline bool add(PathPrefix* list, int count, const char* hex, char* formatted) {
    formatted[0] = '\0';
    PathPrefix p;
    if (!parse(hex, &p)) return false;
    format(formatted, 2 * FILTER_PATH_MAX_LEN + 1, p);

    int free_slot = -1;
    for (int i = 0; i < count; i++) {
      PathPrefix& cur = list[i];
      if (cur.len == 0) {
        if (free_slot < 0) free_slot = i;
      } else if (cur.len == p.len && memcmp(cur.bytes, p.bytes, p.len) == 0) {
        return false;   // already blocked
      }
    }
    if (free_slot < 0) return false;
    list[free_slot] = p;
    return true;
  }

  inline bool remove(PathPrefix* list, int count, const char* hex, char* formatted) {
    formatted[0] = '\0';
    PathPrefix p;
    if (!parse(hex, &p)) return false;
    format(formatted, 2 * FILTER_PATH_MAX_LEN + 1, p);

    for (int i = 0; i < count; i++) {
      PathPrefix& cur = list[i];
      if (cur.len == p.len && memcmp(cur.bytes, p.bytes, p.len) == 0) {
        memset(&cur, 0, sizeof(cur));
        return true;
      }
    }
    return false;
  }

  // Index of the first prefix that matches any path entry, or -1. Entries are
  // compared one at a time, aligned to the packet's hash size. A prefix no
  // longer than the hash matches the start of an entry. A longer one (a full
  // repeater ID) matches a 2- or 3-byte entry equal to its first bytes, since
  // that is all the packet says about the repeater, but is never cut down to a
  // 1-byte entry: one byte is shared by 1 in 256 repeaters, and blocking those
  // takes an explicit 2-digit prefix. A1B2C3 never matches the 2-byte entries
  // A1B2 then C3xx as one ID.
  inline int findMatch(const uint8_t* path, uint8_t hash_size, uint8_t hash_count,
                       const PathPrefix* list, int count) {
    if (path == nullptr || list == nullptr || hash_size == 0) return -1;

    for (int s = 0; s < count; s++) {
      const PathPrefix& p = list[s];
      if (p.len == 0 || (p.len > hash_size && hash_size < 2)) continue;
      uint8_t n = p.len < hash_size ? p.len : hash_size;
      for (uint8_t h = 0; h < hash_count; h++) {
        if (memcmp(path + (size_t)h * hash_size, p.bytes, n) == 0) return s;
      }
    }
    return -1;
  }

  // How many path entries `filter path first <first>` looks at: the first
  // `first` hops (the repeaters where the packet entered the mesh), or all of
  // them with first == 0. Entry 0 is the first repeater that relayed it.
  inline uint8_t entriesChecked(uint8_t hash_count, uint8_t first) {
    return (first == 0 || first > hash_count) ? hash_count : first;
  }

  // findMatch() over the first `first` entries only (all with first == 0). The
  // matching itself is unchanged, the 1-byte rule included.
  inline int findMatchFirst(const uint8_t* path, uint8_t hash_size, uint8_t hash_count, uint8_t first,
                            const PathPrefix* list, int count) {
    return findMatch(path, hash_size, entriesChecked(hash_count, first), list, count);
  }

  // True when a prefix matches only beyond the first `first` entries: a packet
  // `filter path first` relays that the whole-path rule would have dropped.
  inline bool matchesLater(const uint8_t* path, uint8_t hash_size, uint8_t hash_count, uint8_t first,
                           const PathPrefix* list, int count) {
    if (path == nullptr) return false;
    uint8_t checked = entriesChecked(hash_count, first);
    if (checked >= hash_count) return false;
    return findMatch(path + (size_t)checked * hash_size, hash_size, hash_count - checked, list, count) >= 0;
  }
}
