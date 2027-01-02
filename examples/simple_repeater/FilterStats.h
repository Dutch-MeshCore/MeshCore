#pragma once

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <type_traits>

// Only Packet.h is pulled in, for the PAYLOAD_TYPE_* constants. It depends on
// nothing beyond MeshCore.h, so this header stays compilable on the `native`
// env and the counting and formatting logic can be unit-tested off-device.
#include <Packet.h>

#include "PathBlock.h"
#include "ChannelKey.h"
#include "SenderRules.h"

#define FILTER_CHANNEL_COUNT 16

// Widest path hash the wire format can encode: (path_len >> 6) + 1.
#define FILTER_HASH_SIZE_COUNT 4

// A node identity only ever appears in a payload as a 1-byte prefix of its
// public key, so one bucket per possible value covers every source.
#define FILTER_SRC_COUNT 256

// How many offenders `filter stats top` reports.
#define FILTER_TOP_COUNT 8

static const uint8_t PAYLOAD_TYPE_COUNT = 0x0C;

// Why validMessageContent() rejected a public-channel text.
enum MalformedReason {
  MALFORMED_SHORT = 0,      // payload too short to hold timestamp + type
  MALFORMED_TIMESTAMP = 1,  // zero, or outside the accepted window
  MALFORMED_EMPTY = 2,      // plain text message with no text
  MALFORMED_UTF8 = 3,       // text is not valid UTF-8
  MALFORMED_REASON_COUNT = 4
};

struct PayloadPrefs {
  uint8_t hops_max;
  uint16_t rate_limit;
  uint32_t rate_secs;
};

struct Counters {
  uint32_t hops[PAYLOAD_TYPE_COUNT] = {};
  uint32_t rate[PAYLOAD_TYPE_COUNT] = {};
  uint32_t channel = 0;
  uint32_t hash = 0;
  uint32_t malformed = 0;

  // breakdowns
  uint32_t hash_size[FILTER_HASH_SIZE_COUNT] = {};       // path hash size of hash-blocked packets
  uint32_t hash_type[PAYLOAD_TYPE_COUNT] = {};           // payload type of hash-blocked packets
  uint32_t channel_slot[FILTER_CHANNEL_COUNT] = {};      // drops per blocked channel
  uint32_t malformed_reason[MALFORMED_REASON_COUNT] = {};
  uint16_t src[FILTER_SRC_COUNT] = {};                   // drops per source hash byte

  uint32_t advert = 0;                                   // adverts dropped by the per-origin window
  uint32_t path = 0;                                     // drops by the path-prefix block list
  uint32_t path_slot[FILTER_PATH_SLOTS] = {};            // drops per blocked prefix
  uint32_t air_ms = 0;                                   // estimated TX airtime not spent relaying drops

  uint32_t sender = 0;                                   // drops by sender rules
  uint32_t text = 0;                                     // drops by text rules
  uint32_t sender_slot[FILTER_SENDER_RULES] = {};          // drops per sender rule
  uint32_t text_slot[FILTER_TEXT_RULES] = {};            // drops per text rule
  uint32_t sender_pass[FILTER_SENDER_RULES] = {};          // within-budget throttle passes per sender rule
  uint32_t text_pass[FILTER_TEXT_RULES] = {};            // within-budget throttle passes per text rule

  uint32_t age = 0;                                      // group texts dropped by `filter age`

  uint32_t snr = 0;                                      // flood packets heard below `filter snr`
  uint32_t allow = 0;                                    // group texts an allow exception kept from the rules
  uint32_t allow_slot[FILTER_ALLOW_COUNT] = {};          // per allow exception

  uint32_t loop = 0;                                     // floods dropped by `filter loop`
  uint32_t loop_type[PAYLOAD_TYPE_COUNT] = {};           // payload type of looped floods
  uint32_t whitelist = 0;                                // group texts on a channel not on the whitelist
  uint32_t path_later = 0;                               // relayed by `filter path first`: a blocked prefix only further on
  uint32_t forged = 0;                                   // channel floods that start with listed made-up hops
  uint32_t echo = 0;                                     // group texts hidden by `filter echo`, companion only

#ifndef DMC_NO_FILTER_BIG_RULES
  uint32_t rules_cut = 0;                                // messages on which a pattern ran out of steps
#endif

  // In place: a temporary is over 2 KB, on an nRF52 stack of 4 KB.
  void reset() {
    static_assert(std::is_trivially_copyable<Counters>::value, "reset() clears the bytes");
    memset((void*)this, 0, sizeof(*this));
  }
};

namespace FilterStat {

  // Counters saturate rather than wrap: a repeater under attack is exactly when
  // the numbers matter, and a wrapped total reads as "barely anything happened".
  inline void bump(uint32_t& counter) {
    if (counter < 0xFFFFFFFFu) counter++;
  }

  inline void bump(uint16_t& counter) {
    if (counter < 0xFFFFu) counter++;
  }

  // Every record*() adds to its total unconditionally and to the breakdown only
  // when the bucket is in range, so an unexpected value can never lose a drop.

  inline void recordHops(Counters& c, uint8_t type) {
    if (type < PAYLOAD_TYPE_COUNT) bump(c.hops[type]);
  }

  inline void recordRate(Counters& c, uint8_t type) {
    if (type < PAYLOAD_TYPE_COUNT) bump(c.rate[type]);
  }

  inline void recordHash(Counters& c, uint8_t hash_size, uint8_t type) {
    bump(c.hash);
    if (hash_size >= 1 && hash_size <= FILTER_HASH_SIZE_COUNT) bump(c.hash_size[hash_size - 1]);
    if (type < PAYLOAD_TYPE_COUNT) bump(c.hash_type[type]);
  }

  inline void recordChannel(Counters& c, int slot) {
    bump(c.channel);
    if (slot >= 0 && slot < FILTER_CHANNEL_COUNT) bump(c.channel_slot[slot]);
  }

  inline void recordMalformed(Counters& c, uint8_t reason) {
    bump(c.malformed);
    if (reason < MALFORMED_REASON_COUNT) bump(c.malformed_reason[reason]);
  }

  inline void recordSrc(Counters& c, uint8_t src_hash) {
    bump(c.src[src_hash]);
  }

  inline void recordAdvert(Counters& c) {
    bump(c.advert);
  }

  inline void recordPath(Counters& c, int slot) {
    bump(c.path);
    if (slot >= 0 && slot < FILTER_PATH_SLOTS) bump(c.path_slot[slot]);
  }

  inline void recordSender(Counters& c, int slot) {
    bump(c.sender);
    if (slot >= 0 && slot < FILTER_SENDER_RULES) bump(c.sender_slot[slot]);
  }

  inline void recordText(Counters& c, int slot) {
    bump(c.text);
    if (slot >= 0 && slot < FILTER_TEXT_RULES) bump(c.text_slot[slot]);
  }

  inline void recordAge(Counters& c) {
    bump(c.age);
  }

  inline void recordSnr(Counters& c) {
    bump(c.snr);
  }

  inline void recordLoop(Counters& c, uint8_t type) {
    bump(c.loop);
    if (type < PAYLOAD_TYPE_COUNT) bump(c.loop_type[type]);
  }

  inline void recordAllow(Counters& c, int slot) {
    bump(c.allow);
    if (slot >= 0 && slot < FILTER_ALLOW_COUNT) bump(c.allow_slot[slot]);
  }

  inline void recordWhitelist(Counters& c) {
    bump(c.whitelist);
  }

  inline void recordAir(Counters& c, uint32_t est_ms) {
    c.air_ms = (c.air_ms > 0xFFFFFFFFu - est_ms) ? 0xFFFFFFFFu : c.air_ms + est_ms;
  }

  // Per-slot counters belong to whatever sits in the slot. After a remove, the
  // counters of every empty slot are zeroed so the next entry added there does
  // not show the drops of the one it replaced. Totals are kept.
  inline void forgetEmptyPaths(Counters& c, const PathPrefix* list, int count = FILTER_PATH_COUNT) {
    for (int i = 0; i < count && i < FILTER_PATH_SLOTS; i++) {
      if (list[i].len == 0) c.path_slot[i] = 0;
    }
  }

  template <typename Rule>
  inline void forgetEmptyRules(const Rule* rules, int count, uint32_t* drops, uint32_t* passes) {
    for (int i = 0; i < count; i++) {
      if (FilterRules::patternOf(rules[i])[0] != '\0') continue;
      drops[i] = 0;
      passes[i] = 0;
    }
  }

  // True when a raw prefs read of `got` bytes covered the whole field at
  // `offset`; fields appended after the file was written keep their defaults.
  inline bool fieldLoaded(size_t got, size_t offset, size_t size) {
    return got >= offset + size;
  }

  // Bounded, always-NUL-terminated text appender.
  class Buf {
    char* _buf;
    size_t _cap;
    size_t _len;
    bool _truncated;

  public:
    Buf(char* buf, size_t cap) : _buf(buf), _cap(cap), _len(0), _truncated(false) {
      if (_cap > 0) _buf[0] = '\0';
    }

    // Appends a formatted fragment. An append that does not fit is rejected in
    // full rather than clipped, so a partial number can never be read as a whole
    // one. Once rejected the buffer is sealed: later, shorter appends would
    // otherwise reorder the output.
    bool add(const char* fmt, ...) {
      if (_truncated || _cap == 0) {
        _truncated = true;
        return false;
      }

      size_t room = _cap - _len;   // includes space for the terminator

      va_list args;
      va_start(args, fmt);
      int n = vsnprintf(_buf + _len, room, fmt, args);
      va_end(args);

      if (n < 0 || (size_t)n >= room) {
        _buf[_len] = '\0';
        _truncated = true;
        return false;
      }

      _len += (size_t)n;
      return true;
    }

    // Forces `marker` onto the end when output was clipped, trimming the tail if
    // that is what it takes. Without it a clipped list reads as a complete one.
    void markTruncated(const char* marker) {
      if (!_truncated || _cap == 0) return;

      size_t m = strlen(marker);
      if (m + 1 > _cap) return;

      size_t at = (_len + m + 1 <= _cap) ? _len : _cap - m - 1;
      memcpy(_buf + at, marker, m);
      _buf[at + m] = '\0';
      _len = at + m;
    }

    size_t len() const { return _len; }
    bool truncated() const { return _truncated; }
  };

  // Picks the highest-valued entries of `values`, ordered by value descending
  // and index ascending so repeated calls agree. Zero entries are never picked.
  template <typename T>
  inline int topIndices(const T* values, int count, int max, uint8_t* idx_out, T* val_out) {
    if (values == nullptr || idx_out == nullptr || max <= 0) return 0;

    int n = 0;
    uint32_t prev_val = 0xFFFFFFFFu;
    int prev_idx = -1;

    while (n < max) {
      int best = -1;
      for (int i = 0; i < count; i++) {
        uint32_t v = (uint32_t)values[i];
        if (v == 0) continue;
        // must fall after the previous pick in the (value, index) ordering
        if (v > prev_val) continue;
        if (v == prev_val && i <= prev_idx) continue;
        if (best < 0 || v > (uint32_t)values[best]) best = i;
      }
      if (best < 0) break;

      idx_out[n] = (uint8_t)best;
      if (val_out != nullptr) val_out[n] = values[best];
      prev_val = (uint32_t)values[best];
      prev_idx = best;
      n++;
    }
    return n;
  }

  struct TopEntry {
    uint8_t hash;
    uint16_t count;
  };

  inline int topSrc(const Counters& c, TopEntry* out, int max) {
    if (out == nullptr || max <= 0) return 0;
    if (max > FILTER_TOP_COUNT) max = FILTER_TOP_COUNT;

    uint8_t idx[FILTER_TOP_COUNT];
    uint16_t val[FILTER_TOP_COUNT];
    int n = topIndices(c.src, FILTER_SRC_COUNT, max, idx, val);

    for (int i = 0; i < n; i++) {
      out[i].hash = idx[i];
      out[i].count = val[i];
    }
    return n;
  }

  inline uint32_t addSat(uint32_t a, uint32_t b) {
    return (a > 0xFFFFFFFFu - b) ? 0xFFFFFFFFu : a + b;
  }

  // ---- `filter` and `filter count`: bounded -----------------------------------
  //
  // Statistics replies separate entries with ", " so they read easily. The setting
  // views (`filter rate`, `filter ... list`) keep a bare ",": clients parse those
  // back, and the reply size caps how many entries they can show.

  inline void formatSummary(char* out, size_t cap, const Counters& c, bool enabled, bool dryrun = false) {
    uint32_t hops_total = 0;
    uint32_t rate_total = 0;
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      hops_total = addSat(hops_total, c.hops[i]);
      rate_total = addSat(rate_total, c.rate[i]);
    }

    Buf b(out, cap);
    b.add("> Filter %s: Blocked [ Hops: %lu | Rate: %lu | Channel: %lu | Hash: %lu | Malformed: %lu ]",
          enabled ? "on" : "off",
          (unsigned long)hops_total, (unsigned long)rate_total,
          (unsigned long)c.channel, (unsigned long)c.hash, (unsigned long)c.malformed);
    // Appended after the bracket so existing parsers of the bracket keep working.
    if (dryrun) b.add(" (dry-run)");
    b.markTruncated("..");
  }

  inline void formatCount(char* out, size_t cap, const Counters& c) {
    Buf b(out, cap);

    b.add("[TYPE: HOPS, RATE]");
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      b.add("\n%02u: %lu, %lu", (unsigned)i, (unsigned long)c.hops[i], (unsigned long)c.rate[i]);
    }
    b.markTruncated("..");
  }

  // ---- `filter stats <topic>`: one topic per reply, each with a full buffer --

  inline void formatStatsHops(char* out, size_t cap, const Counters& c, const PayloadPrefs* prefs) {
    Buf b(out, cap);

    bool any = false;
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      if (c.hops[i] > 0) { any = true; break; }
    }
    if (!any) {
      b.add("> Filter: no hop drops recorded");
      return;
    }

    // Only the types that dropped something, so the limit that caused each drop
    // fits on the same line as the count.
    b.add("[TYPE: DROPS(MAX)]");
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      if (c.hops[i] == 0) continue;
      b.add("\n%02u: %lu(%u)", (unsigned)i, (unsigned long)c.hops[i], (unsigned)prefs[i].hops_max);
    }
    b.markTruncated("..");
  }

  inline void formatStatsRate(char* out, size_t cap, const Counters& c, const PayloadPrefs* prefs) {
    Buf b(out, cap);

    bool any = false;
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      if (c.rate[i] > 0) { any = true; break; }
    }
    if (!any) {
      b.add("> Filter: no rate drops recorded");
      return;
    }

    b.add("[TYPE: DROPS(LIMIT/SECS)]");
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      if (c.rate[i] == 0) continue;
      b.add("\n%02u: %lu(%u/%lu)", (unsigned)i, (unsigned long)c.rate[i],
            (unsigned)prefs[i].rate_limit, (unsigned long)prefs[i].rate_secs);
    }
    b.markTruncated("..");
  }

  inline void formatStatsHash(char* out, size_t cap, const Counters& c) {
    Buf b(out, cap);

    if (c.hash == 0) {
      b.add("> Filter: no path hash drops recorded");
      return;
    }

    b.add("> Blocked %lu [1B:%lu 2B:%lu 3B:%lu", (unsigned long)c.hash,
          (unsigned long)c.hash_size[0], (unsigned long)c.hash_size[1], (unsigned long)c.hash_size[2]);
    if (c.hash_size[3] > 0) b.add(" 4B:%lu", (unsigned long)c.hash_size[3]);
    b.add("]");

    uint8_t idx[3];
    uint32_t val[3];
    int n = topIndices(c.hash_type, PAYLOAD_TYPE_COUNT, 3, idx, val);
    if (n > 0) {
      b.add("\n  Top types: ");
      for (int i = 0; i < n; i++) {
        b.add(i == 0 ? "%02u:%lu" : " %02u:%lu", (unsigned)idx[i], (unsigned long)val[i]);
      }
    }
    b.markTruncated("..");
  }

  inline void formatStatsMalformed(char* out, size_t cap, const Counters& c) {
    Buf b(out, cap);

    if (c.malformed == 0) {
      b.add("> Filter: no malformed drops recorded");
      return;
    }

    b.add("> Blocked %lu [ short:%lu time:%lu empty:%lu utf8:%lu ]",
          (unsigned long)c.malformed,
          (unsigned long)c.malformed_reason[MALFORMED_SHORT],
          (unsigned long)c.malformed_reason[MALFORMED_TIMESTAMP],
          (unsigned long)c.malformed_reason[MALFORMED_EMPTY],
          (unsigned long)c.malformed_reason[MALFORMED_UTF8]);
    b.markTruncated("..");
  }

  inline void formatStatsTop(char* out, size_t cap, const Counters& c) {
    TopEntry top[FILTER_TOP_COUNT];
    int n = topSrc(c, top, FILTER_TOP_COUNT);

    Buf b(out, cap);
    if (n == 0) {
      b.add("> Filter: no source drops recorded");
      return;
    }

    b.add("> Top drops:");
    for (int i = 0; i < n; i++) {
      b.add(" %02x:%u", (unsigned)top[i].hash, (unsigned)top[i].count);
    }
    b.markTruncated("..");
  }

  // ---- fork-derived topics: advert origins, path block, saved airtime -------

  inline void formatStatsAdvert(char* out, size_t cap, const Counters& c,
                                uint16_t window_hours, int cache_count, int cache_size) {
    Buf b(out, cap);

    if (window_hours == 0) {
      b.add("> Filter: advert origin limit off");
      return;
    }

    b.add("> Advert origins: window %uh, dropped %lu, cache %d/%d",
          (unsigned)window_hours, (unsigned long)c.advert, cache_count, cache_size);
    b.markTruncated("..");
  }

  inline void formatStatsAge(char* out, size_t cap, const Counters& c, uint16_t max_mins, bool clock_set) {
    Buf b(out, cap);

    if (max_mins == 0) {
      b.add("> Filter: message age limit off");
      return;
    }

    b.add("> Message age: max %um, dropped %lu", (unsigned)max_mins, (unsigned long)c.age);
    if (!clock_set) b.add(" (clock not set, inactive)");
    b.markTruncated("..");
  }

  inline void formatStatsSnr(char* out, size_t cap, const Counters& c, int8_t min_q) {
    Buf b(out, cap);

    if (min_q == FILTER_SNR_OFF) {
      b.add("> Filter: min SNR off");
      return;
    }

    char db[12];
    SnrGate::format(db, sizeof(db), min_q);
    b.add("> Min SNR: %sdB, dropped %lu", db, (unsigned long)c.snr);
    b.markTruncated("..");
  }

  // `filter stats loop`: the total, then every payload type that looped, most first.
  inline void formatStatsLoop(char* out, size_t cap, const Counters& c, bool enabled) {
    Buf b(out, cap);

    if (c.loop == 0) {
      b.add(enabled ? "> Filter: loop check on, no loops dropped" : "> Filter: loop check off");
      return;
    }

    b.add("> Loop check %s: dropped %lu", enabled ? "on" : "off", (unsigned long)c.loop);
    uint8_t idx[PAYLOAD_TYPE_COUNT];
    uint32_t val[PAYLOAD_TYPE_COUNT];
    int n = topIndices(c.loop_type, PAYLOAD_TYPE_COUNT, PAYLOAD_TYPE_COUNT, idx, val);
    if (n > 0) {
      b.add("\n  Types: ");
      for (int i = 0; i < n; i++) {
        b.add(i == 0 ? "%02u:%lu" : ", %02u:%lu", (unsigned)idx[i], (unsigned long)val[i]);
      }
    }
    b.markTruncated("..");
  }

  // `filter stats whitelist`. An empty list is inactive even when switched on.
  inline void formatStatsWhitelist(char* out, size_t cap, const Counters& c, bool enabled, int channels) {
    Buf b(out, cap);

    if (!enabled) {
      b.add("> Filter: whitelist off");
      return;
    }

    b.add("> Whitelist: on, %d channel%s%s, dropped %lu", channels, channels == 1 ? "" : "s",
          channels == 0 ? " (empty, inactive)" : "", (unsigned long)c.whitelist);
    b.markTruncated("..");
  }

  // `filter path list` (counts == nullptr) and `filter stats path` (with drops).
  inline void formatPathList(char* out, size_t cap, const PathPrefix* list, const Counters* counts,
                             int count = FILTER_PATH_COUNT) {
    Buf b(out, cap);
    char hex[2 * FILTER_PATH_MAX_LEN + 1];
    int listed = 0;

    for (int i = 0; i < count && i < FILTER_PATH_SLOTS; i++) {
      if (list[i].len == 0) continue;
      FilterPath::format(hex, sizeof(hex), list[i]);
      if (counts != nullptr) {
        b.add(listed > 0 ? ", %s: %lu" : "%s: %lu", hex, (unsigned long)counts->path_slot[i]);
      } else {
        b.add(listed > 0 ? ",%s" : "%s", hex);
      }
      listed++;
    }

    if (listed == 0) {
      b.add("None");
      return;
    }
    b.markTruncated("..");
  }

  inline void formatStatsAir(char* out, size_t cap, const Counters& c) {
    Buf b(out, cap);

    if (c.air_ms == 0) {
      b.add("> Filter: no airtime saved yet");
      return;
    }

    unsigned long secs = c.air_ms / 1000UL;
    unsigned long h = secs / 3600UL;
    unsigned long m = (secs / 60UL) % 60UL;
    unsigned long sec = secs % 60UL;

    b.add("> Filter: saved airtime %lu ms (", (unsigned long)c.air_ms);
    if (h > 0) {
      b.add("%luh %lum)", h, m);
    } else if (m > 0) {
      b.add("%lum %lus)", m, sec);
    } else {
      b.add("%lus)", sec);
    }
    b.markTruncated("..");
  }

  // One rule as the two lists below show it.
  template <typename Rule>
  inline void addRuleEntry(Buf& b, const Rule* rules, int i, const uint32_t* drops, const uint32_t* passes) {
    const char* pat = FilterRules::patternOf(rules[i]);
    if (drops != nullptr) {
      b.add("%s: %lu", pat, (unsigned long)drops[i]);
      if (passes != nullptr && passes[i] > 0) b.add(" (pass %lu)", (unsigned long)passes[i]);
      return;
    }
    if (rules[i].secs > 0) {
      b.add("%s throttle %us", pat, (unsigned)rules[i].secs);
    } else {
      b.add("%s block", pat);
    }
    if (rules[i].prob < 100) b.add(" %u%%", (unsigned)rules[i].prob);
  }

#ifndef DMC_NO_FILTER_BIG_RULES
  // The same lists in pages (`filter sender|text list <from>`, `filter stats
  // sender|text <from>`): from the `from`-th rule on, as many as fit whole. When
  // that is not all, the reply ends in "more: <n>" and the same command goes on
  // from there, as with `filter key` and `filter forged`.
  template <typename Rule>
  inline void formatRulePage(char* out, size_t cap, const Rule* rules, int count,
                             const uint32_t* drops, const uint32_t* passes, long from) {
    const char* sep = drops != nullptr ? ", " : ",";
    const size_t MORE_ROOM = 12;   // ", more: 64" plus the terminator
    char item[FILTER_TEXT_LEN + 32];
    size_t len = 0;
    int rank = 0;
    out[0] = '\0';
    for (int i = 0; i < count; i++) {
      if (FilterRules::patternOf(rules[i])[0] == '\0' || ++rank < from) continue;
      Buf b(item, sizeof(item));
      addRuleEntry(b, rules, i, drops, passes);
      const char* before = len > 0 ? sep : "";
      if (len + strlen(before) + b.len() + MORE_ROOM > cap) {
        snprintf(out + len, cap - len, "%smore: %d", before, rank);
        return;
      }
      len += snprintf(out + len, cap - len, "%s%s", before, item);
    }
    if (len == 0) snprintf(out, cap, "None");
  }

  // `filter rules`: what is in use, and what this board can hold.
  inline void formatRules(char* out, size_t cap, const SenderRule* senders, const TextRule* texts, const Counters& c) {
    snprintf(out, cap, "> Rules: sender %d/%d max %d, text %d/%d max %d, cut short %lu",
             FilterRules::countRules(senders, FILTER_SENDER_RULES), FILTER_SENDER_RULES, FILTER_SENDER_LEN - 1,
             FilterRules::countRules(texts, FILTER_TEXT_RULES), FILTER_TEXT_RULES, FILTER_TEXT_LEN - 1,
             (unsigned long)c.rules_cut);
  }
#endif

  // `filter sender|text list` (drops == nullptr: pattern + mode) and
  // `filter stats sender|text` (drops per rule, with throttle passes when any).
  template <typename Rule>
  inline void formatRuleList(char* out, size_t cap, const Rule* rules, int count,
                             const uint32_t* drops, const uint32_t* passes) {
    Buf b(out, cap);
    int listed = 0;

    for (int i = 0; i < count; i++) {
      if (FilterRules::patternOf(rules[i])[0] == '\0') continue;
      if (listed > 0) b.add(drops != nullptr ? ", " : ",");
      addRuleEntry(b, rules, i, drops, passes);
      listed++;
    }

    if (listed == 0) {
      b.add("None");
      return;
    }
    b.markTruncated("..");
  }
}
