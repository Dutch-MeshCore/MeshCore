#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "SenderRules.h"

// Full-key rules for the repeater packet filter: block or throttle one node by
// its public key, not by the 1-byte hash every other rule has to work with.
//
// Two payload types carry their origin's full public key in the clear:
//   ADVERT    the advertising node's key, at the start of the payload
//   ANON_REQ  the sender's key (a login), right after the 1-byte destination
// A rule holds a 4-8 byte key prefix and either blocks every matching packet
// (secs 0) or lets one through per `secs` seconds. When several rules match, the
// longest prefix wins, so a broad block can carry a narrower exception.
//
// The throttle is per rule, not per key: a 4-byte prefix normally belongs to
// one node. Time is millis-based and compared by unsigned subtraction, so the
// 49-day wrap is harmless. Header-only and firmware-free so it runs on `native`.

#define FILTER_KEY_COUNT     16   // rules
#define FILTER_KEY_MIN_LEN   4    // bytes (8 hex digits)
#define FILTER_KEY_MAX_LEN   8    // bytes (16 hex digits)
#define FILTER_KEY_PUB_LEN   32   // a MeshCore public key

struct KeyRule {
  uint8_t prefix[FILTER_KEY_MAX_LEN];
  uint8_t len;        // 0 = empty slot, else FILTER_KEY_MIN_LEN..FILTER_KEY_MAX_LEN
  uint8_t reserved;
  uint16_t secs;      // 0 = block, else one packet per `secs` seconds
};

static_assert(FILTER_KEY_COUNT <= 16, "KeyRuleState keeps one bit per slot in a uint16_t");
static_assert(sizeof(KeyRule) == 12, "KeyRule is stored raw in /filter_prefs");

namespace FilterKeys {

  // Payload type numbers, mirrored from Packet.h so this header stays
  // firmware-free (Filter.cpp checks they still match).
  enum : uint8_t {
    TYPE_ADVERT = 0x04,
    TYPE_ANON_REQ = 0x07,
  };

  inline int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }

  // 8-16 hex digits, an even count. Leaves `out` untouched on failure.
  inline bool parse(const char* hex, KeyRule* out) {
    if (hex == nullptr || out == nullptr) return false;
    size_t n = strlen(hex);
    if (n < 2 * FILTER_KEY_MIN_LEN || n > 2 * FILTER_KEY_MAX_LEN || (n & 1)) return false;
    KeyRule r;
    memset(&r, 0, sizeof(r));
    r.len = (uint8_t)(n / 2);
    for (uint8_t i = 0; i < r.len; i++) {
      int hi = hexVal(hex[2 * i]);
      int lo = hexVal(hex[2 * i + 1]);
      if (hi < 0 || lo < 0) return false;
      r.prefix[i] = (uint8_t)((hi << 4) | lo);
    }
    *out = r;
    return true;
  }

  // Upper-case hex of the prefix; `out` needs 2 * FILTER_KEY_MAX_LEN + 1 bytes.
  inline void format(char* out, size_t cap, const KeyRule& r) {
    if (out == nullptr || cap == 0) return;
    out[0] = '\0';
    size_t len = 0;
    for (uint8_t i = 0; i < r.len && i < FILTER_KEY_MAX_LEN; i++) {
      if (len + 3 > cap) break;
      snprintf(out + len, cap - len, "%02X", (unsigned)r.prefix[i]);
      len += 2;
    }
  }

  // The public key a packet carries in the clear, or nullptr.
  inline const uint8_t* packetKey(uint8_t type, const uint8_t* payload, uint8_t payload_len) {
    if (payload == nullptr) return nullptr;
    if (type == TYPE_ADVERT && payload_len >= FILTER_KEY_PUB_LEN) return payload;
    if (type == TYPE_ANON_REQ && payload_len >= 1 + FILTER_KEY_PUB_LEN) return payload + 1;
    return nullptr;
  }

  // Slot of the longest prefix matching `key` (FILTER_KEY_PUB_LEN bytes), or -1.
  inline int findMatch(const KeyRule* list, int count, const uint8_t* key) {
    if (list == nullptr || key == nullptr) return -1;
    int best = -1;
    for (int i = 0; i < count; i++) {
      const KeyRule& r = list[i];
      if (r.len < FILTER_KEY_MIN_LEN || r.len > FILTER_KEY_MAX_LEN) continue;
      if (memcmp(r.prefix, key, r.len) != 0) continue;
      if (best < 0 || r.len > list[best].len) best = i;
    }
    return best;
  }

  // Adds a rule, or changes the `secs` of the same prefix already listed.
  // Returns the slot, or -1 when the list is full.
  inline int add(KeyRule* list, int count, const KeyRule& rule) {
    int free_slot = -1;
    for (int i = 0; i < count; i++) {
      KeyRule& cur = list[i];
      if (cur.len == 0) {
        if (free_slot < 0) free_slot = i;
      } else if (cur.len == rule.len && memcmp(cur.prefix, rule.prefix, rule.len) == 0) {
        cur.secs = rule.secs;
        return i;
      }
    }
    if (free_slot < 0) return -1;
    list[free_slot] = rule;
    return free_slot;
  }

  // Removes the rule with exactly this prefix; returns its slot, or -1.
  inline int remove(KeyRule* list, int count, const KeyRule& rule) {
    for (int i = 0; i < count; i++) {
      KeyRule& cur = list[i];
      if (cur.len != 0 && cur.len == rule.len && memcmp(cur.prefix, rule.prefix, rule.len) == 0) {
        memset(&cur, 0, sizeof(cur));
        return i;
      }
    }
    return -1;
  }

  // Load-time repair: an entry with an impossible length is emptied.
  inline void sanitize(KeyRule* list, int count) {
    for (int i = 0; i < count; i++) {
      if (list[i].len != 0 && (list[i].len < FILTER_KEY_MIN_LEN || list[i].len > FILTER_KEY_MAX_LEN)) {
        memset(&list[i], 0, sizeof(list[i]));
      }
    }
  }

}  // namespace FilterKeys

// Runtime state for the rules: throttle time and drops per slot. Kept out of
// the prefs so the file holds settings only.
class KeyRuleState {
  uint32_t _last_ms[FILTER_KEY_COUNT];   // last packet let through by a throttle rule
  uint16_t _seen;                        // bit per slot: _last_ms holds a time
  uint32_t _drops[FILTER_KEY_COUNT];
  int8_t _undo_slot;        // throttle slot the current packet used, -1 = none
  uint16_t _undo_seen;
  uint32_t _undo_last;

  static void bump(uint32_t& c) {
    if (c < 0xFFFFFFFFUL) c++;
  }

public:
  KeyRuleState() { clear(); resetStats(); }

  void clear() {
    memset(_last_ms, 0, sizeof(_last_ms));
    _seen = 0;
    _undo_slot = -1;
  }

  // The filter drops a packet a throttle rule let through after all: give the
  // rule its period back, so only relayed packets use it up.
  void forgetUndo() { _undo_slot = -1; }
  void undo() {
    if (_undo_slot >= 0) {
      _last_ms[_undo_slot] = _undo_last;
      _seen = _undo_seen;
    }
    _undo_slot = -1;
  }
  void resetStats() { memset(_drops, 0, sizeof(_drops)); }

  // A slot whose rule changed or went away starts fresh.
  void forget(int slot) {
    if (slot < 0 || slot >= FILTER_KEY_COUNT) return;
    _last_ms[slot] = 0;
    _seen &= (uint16_t)~(1u << slot);
    _drops[slot] = 0;
    _undo_slot = -1;
  }

  // The verdict for a packet that matched `slot`: false = drop (and counted).
  bool allow(const KeyRule* list, int slot, uint32_t now_ms) {
    if (list == nullptr || slot < 0 || slot >= FILTER_KEY_COUNT) return true;
    uint16_t secs = list[slot].secs;
    uint16_t bit = (uint16_t)(1u << slot);
    if (secs != 0 && (!(_seen & bit) || now_ms - _last_ms[slot] >= (uint32_t)secs * 1000UL)) {
      _undo_slot = (int8_t)slot;
      _undo_seen = _seen;
      _undo_last = _last_ms[slot];
      _seen |= bit;
      _last_ms[slot] = now_ms;
      return true;
    }
    bump(_drops[slot]);
    return false;
  }

  uint32_t drops(int slot) const { return slot >= 0 && slot < FILTER_KEY_COUNT ? _drops[slot] : 0; }

  uint32_t total() const {
    uint32_t t = 0;
    for (int i = 0; i < FILTER_KEY_COUNT; i++) t = t + _drops[i] < t ? 0xFFFFFFFFUL : t + _drops[i];
    return t;
  }
};

// ---- `filter key`, the same on the repeater and the companion --------------------

namespace FilterKeys {

  static const char HELP[] =
      "> filter key [ list [from] | clear | add <hex 8-16 digits> [secs] | remove <hex> ]";

  // `filter key list [from]`, and `filter stats key [from]` with `drops`. The
  // rules do not all fit one reply, so the list is read in pages: whatever does
  // not fit is announced as "more: <n>", and the same command goes on from there.
  inline void formatList(char* out, size_t cap, const KeyRule* list, int count, const KeyRuleState* drops, long from) {
    const size_t MORE_ROOM = 12;   // ", more: 16" plus the terminator
    char item[2 * FILTER_KEY_MAX_LEN + 32];
    char hex[2 * FILTER_KEY_MAX_LEN + 1];
    size_t len = 0;
    int rank = 0, listed = 0;
    out[0] = '\0';
    for (int i = 0; i < count; i++) {
      const KeyRule& r = list[i];
      if (r.len == 0) continue;
      if (++rank < from) continue;
      format(hex, sizeof(hex), r);
      int n = snprintf(item, sizeof(item), "%s%s ", listed > 0 ? ", " : "", hex);
      n += r.secs == 0 ? snprintf(item + n, sizeof(item) - n, "block")
                       : snprintf(item + n, sizeof(item) - n, "%us", (unsigned)r.secs);
      if (drops != nullptr) snprintf(item + n, sizeof(item) - n, ": %lu", (unsigned long)drops->drops(i));
      size_t item_len = strlen(item);
      if (len + item_len + MORE_ROOM > cap) {
        snprintf(out + len, cap - len, "%smore: %d", listed > 0 ? ", " : "", rank);
        return;
      }
      memcpy(out + len, item, item_len + 1);
      len += item_len;
      listed++;
    }
    if (listed == 0) snprintf(out, cap, "None");
  }

  // `filter key <what> ...`, with <what> in parts[2]. Returns true when `list`
  // changed and must be saved.
  inline bool command(KeyRule* list, int count, KeyRuleState& state, const char* const* parts, int n, char* out, size_t cap) {
    const char* arg = parts[2];
    long num = 0;

    if (strcmp(arg, "list") == 0) {
      formatList(out, cap, list, count, nullptr, n >= 4 && FilterRules::parseLong(parts[3], &num) ? num : 1);
      return false;
    }
    if (strcmp(arg, "clear") == 0) {
      memset(list, 0, (size_t)count * sizeof(KeyRule));
      state.clear();
      state.resetStats();
      snprintf(out, cap, "> Filter: key rules cleared");
      return true;
    }
    bool is_add = strcmp(arg, "add") == 0;
    if ((!is_add && strcmp(arg, "remove") != 0) || n < 4) {
      snprintf(out, cap, "%s", HELP);
      return false;
    }
    KeyRule rule;
    if (!parse(parts[3], &rule)) {
      snprintf(out, cap, "> Filter: error key prefix is 8-16 hex digits");
      return false;
    }
    if (is_add && n >= 5 && (!FilterRules::parseLong(parts[4], &num) || num < 0 || num > 65535)) {
      snprintf(out, cap, "> Filter: error <secs> range is 0-65535 (0 = block)");
      return false;
    }
    rule.secs = (uint16_t)num;
    int slot = is_add ? add(list, count, rule) : remove(list, count, rule);
    if (slot < 0) {
      snprintf(out, cap, is_add ? "> Filter: error key list is full" : "Failed");
      return false;
    }
    state.forget(slot);   // a changed or removed rule starts with a clean slate
    char hex[2 * FILTER_KEY_MAX_LEN + 1];
    format(hex, sizeof(hex), rule);
    snprintf(out, cap, "> Filter: key %s %s", hex, is_add ? "added" : "removed");
    return true;
  }

}  // namespace FilterKeys
