#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "PathBlock.h"
#include "SenderRules.h"

// Made-up hops: a spam generator that puts hops from one fixed list in front of
// its path, so its floods look relayed. One listed hop says nothing (the hashes
// belong to real repeaters); a path whose first `run` hops are all on the list
// does. Entries are 2 or 3 bytes and only compared with hops of the same width:
// a 3-byte hop cut down to 2 bytes hits real repeaters. 1-byte hops never match.
// Header-only and firmware-free so it runs on `native`.

#define FILTER_FORGED_COUNT       128
#define FILTER_FORGED_MAX_LEN     3
#define FILTER_FORGED_RUN_DEFAULT 3
#define FILTER_FORGED_RUN_MIN     2
#define FILTER_FORGED_RUN_MAX     8

// Stored raw in /filter_prefs. hash[] holds count2 2-byte entries, then count3
// 3-byte ones.
struct ForgedPrefs {
  uint8_t run = FILTER_FORGED_RUN_DEFAULT;
  uint8_t count2 = 0;
  uint8_t count3 = 0;
  uint8_t hash[FILTER_FORGED_COUNT][FILTER_FORGED_MAX_LEN] = {};
};
static_assert(sizeof(ForgedPrefs) == 387, "ForgedPrefs is stored raw in /filter_prefs");

namespace FilterForged {

  inline int count(const ForgedPrefs& p) { return p.count2 + p.count3; }

  // In place: a temporary ForgedPrefs would sit on the nRF52's 4 KB stack.
  inline void clear(ForgedPrefs& p) {
    p.count2 = p.count3 = 0;
    memset(p.hash, 0, sizeof(p.hash));
  }
  inline void reset(ForgedPrefs& p) {
    clear(p);
    p.run = FILTER_FORGED_RUN_DEFAULT;
  }

  // Load-time repair of a damaged file.
  inline void sanitize(ForgedPrefs& p) {
    if (count(p) > FILTER_FORGED_COUNT) clear(p);
    if (p.run < FILTER_FORGED_RUN_MIN || p.run > FILTER_FORGED_RUN_MAX) p.run = FILTER_FORGED_RUN_DEFAULT;
  }

  // Slot of this hash among the entries of its own width, or -1.
  inline int find(const ForgedPrefs& p, const uint8_t* bytes, uint8_t size) {
    int from = size == 2 ? 0 : p.count2;
    int to = size == 2 ? p.count2 : size == 3 ? count(p) : 0;
    for (int i = from; i < to; i++) {
      if (memcmp(p.hash[i], bytes, size) == 0) return i;
    }
    return -1;
  }

  // True when the path starts with `run` hops that are all on the list.
  inline bool matches(const ForgedPrefs& p, const uint8_t* path, uint8_t hash_size, uint8_t hash_count) {
    if (path == nullptr || hash_count < p.run || (hash_size != 2 && hash_size != 3)) return false;
    for (uint8_t h = 0; h < p.run; h++) {
      if (find(p, path + (size_t)h * hash_size, hash_size) < 0) return false;
    }
    return true;
  }

  // Reads one hash of 4 or 6 hex digits at `s` and moves `s` past it and its
  // comma, or to nullptr at the end of the list. Returns its size, 0 when bad.
  inline uint8_t next(const char*& s, uint8_t* bytes) {
    size_t digits = strcspn(s, ",");
    if (digits != 4 && digits != 6) return 0;
    for (size_t i = 0; i < digits; i += 2) {
      int hi = FilterPath::hexVal(s[i]);
      int lo = FilterPath::hexVal(s[i + 1]);
      if (hi < 0 || lo < 0) return 0;
      bytes[i / 2] = (uint8_t)((hi << 4) | lo);
    }
    s = s[digits] == ',' ? s + digits + 1 : nullptr;
    return (uint8_t)(digits / 2);
  }

  inline bool valid(const char* list) {
    uint8_t bytes[FILTER_FORGED_MAX_LEN];
    while (list != nullptr) {
      if (next(list, bytes) == 0) return false;
    }
    return true;
  }

  // Adds every hash of a valid() list. Returns how many were new (`known`: how
  // many were listed already), or -1 with the list unchanged when they do not
  // all fit.
  inline int add(ForgedPrefs& p, const char* list, int* known) {
    const uint8_t old2 = p.count2, old3 = p.count3;
    uint8_t bytes[FILTER_FORGED_MAX_LEN];
    int added = 0;
    *known = 0;
    while (list != nullptr) {
      uint8_t size = next(list, bytes);
      if (find(p, bytes, size) >= 0) {
        (*known)++;
        continue;
      }
      if (count(p) >= FILTER_FORGED_COUNT) {
        // undo: new entries sit at the end of their own width's part
        memmove(p.hash[old2], p.hash[p.count2], (size_t)old3 * FILTER_FORGED_MAX_LEN);
        p.count2 = old2;
        p.count3 = old3;
        return -1;
      }
      int at = count(p);
      if (size == 2) {
        at = p.count2;
        memmove(p.hash[at + 1], p.hash[at], (size_t)p.count3 * FILTER_FORGED_MAX_LEN);
        p.hash[at][2] = 0;
        p.count2++;
      } else {
        p.count3++;
      }
      memcpy(p.hash[at], bytes, size);
      added++;
    }
    return added;
  }

  // Removes every hash of a valid() list. Returns how many were listed
  // (`missing`: how many were not).
  inline int remove(ForgedPrefs& p, const char* list, int* missing) {
    uint8_t bytes[FILTER_FORGED_MAX_LEN];
    int removed = 0;
    *missing = 0;
    while (list != nullptr) {
      uint8_t size = next(list, bytes);
      int at = find(p, bytes, size);
      if (at < 0) {
        (*missing)++;
        continue;
      }
      memmove(p.hash[at], p.hash[at + 1], (size_t)(count(p) - at - 1) * FILTER_FORGED_MAX_LEN);
      if (size == 2) p.count2--; else p.count3--;
      removed++;
    }
    return removed;
  }

  // The list from the `from`-th entry (1-based) on, as many as fit; ends with
  // ",more: <n>" when entry n and later did not.
  inline void formatList(char* out, size_t cap, const ForgedPrefs& p, long from) {
    const size_t MORE_ROOM = 11;   // ",more: 128" plus the terminator
    size_t len = 0;
    out[0] = '\0';
    for (int i = from < 1 ? 0 : from > count(p) ? count(p) : (int)from - 1; i < count(p); i++) {
      uint8_t size = i < p.count2 ? 2 : 3;
      if (len + 1 + 2 * size + MORE_ROOM > cap) {
        snprintf(out + len, cap - len, ",more: %d", i + 1);
        return;
      }
      if (len > 0) out[len++] = ',';
      for (uint8_t b = 0; b < size; b++) {
        snprintf(out + len, cap - len, "%02X", (unsigned)p.hash[i][b]);
        len += 2;
      }
    }
    if (len == 0) snprintf(out, cap, "None");
  }

  // ---- `filter forged`, the same on the repeater and the companion; the repeater
  // adds `filter forged dm` in Filter.cpp and passes its own help ----------------

  static const char HELP[] =
      "> filter forged [ list [from] | clear | add <hash,hash,...> | remove <hash,...> | run <2-8> ]";

  // `filter stats forged`
  inline void formatStats(char* out, size_t cap, const ForgedPrefs& p, uint32_t drops) {
    if (count(p) == 0) {
      snprintf(out, cap, "> Filter: forged list empty, inactive");
    } else {
      snprintf(out, cap, "> Forged: %d hashes, run %u, dropped %lu", count(p), (unsigned)p.run, (unsigned long)drops);
    }
  }

  // `filter forged <what> ...`, with <what> in parts[2]. Returns true when `p`
  // changed and must be saved.
  inline bool command(ForgedPrefs& p, const char* const* parts, int n, char* out, size_t cap,
                      const char* help = HELP) {
    const char* arg = parts[2];
    long num;

    if (strcmp(arg, "list") == 0) {
      formatList(out, cap, p, n >= 4 && FilterRules::parseLong(parts[3], &num) ? num : 1);
      return false;
    }
    if (strcmp(arg, "clear") == 0) {
      clear(p);
      snprintf(out, cap, "> Filter: forged list cleared");
      return true;
    }
    if (strcmp(arg, "run") == 0) {
      if (n >= 4) {
        if (!FilterRules::parseLong(parts[3], &num) || num < FILTER_FORGED_RUN_MIN || num > FILTER_FORGED_RUN_MAX) {
          snprintf(out, cap, "> Filter: error forged run is 2-8");
          return false;
        }
        p.run = (uint8_t)num;
      }
      snprintf(out, cap, "> Filter: forged run %u", (unsigned)p.run);
      return n >= 4;
    }
    bool is_add = strcmp(arg, "add") == 0;
    if ((!is_add && strcmp(arg, "remove") != 0) || n != 4) {   // n > 4: a list with spaces
      snprintf(out, cap, "%s", help);
      return false;
    }
    if (!valid(parts[3])) {
      snprintf(out, cap, "> Filter: error forged hash is 4 or 6 hex digits, comma separated");
      return false;
    }
    int other;
    int changed = is_add ? add(p, parts[3], &other) : remove(p, parts[3], &other);
    if (changed < 0) {
      snprintf(out, cap, "> Filter: error forged list is full (%d/%d), nothing added", count(p), FILTER_FORGED_COUNT);
      return false;
    }
    snprintf(out, cap, "> Filter: forged %s %d, %s listed %d, total %d/%d", is_add ? "added" : "removed",
             changed, is_add ? "already" : "not", other, count(p), FILTER_FORGED_COUNT);
    return changed > 0;
  }
}
