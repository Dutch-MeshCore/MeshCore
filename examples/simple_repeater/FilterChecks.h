#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <Packet.h>
#include <helpers/RoutingPolicy.h>

#include "FilterStats.h"

// Hop checks that sit next to the per-type `filter hops` limit:
//
//  - `filter hops unscoped <type> <max|off>`: a second, usually lower, hop limit
//    for un-scoped floods of a type (a plain FLOOD, or a TRANSPORT_FLOOD with
//    transport code 0; see mesh::isUnscopedFlood()). Scoped floods only see the
//    normal limit.
//  - `filter multipart on|off`: a MULTIPART packet also has to pass the hop
//    limits of the payload type it carries (low nibble of payload[0]), so a
//    type cannot be sent further than its own limit by wrapping it. The
//    current Mesh routing code relays no MULTIPART floods at all, so this only
//    matters if that changes.
//
// Header-only and firmware-free so it runs on the `native` env.

// `filter hops unscoped` value for "no extra limit".
#define FILTER_HOPS_OFF 0xFF
#define FILTER_HOPS_MAX 64

namespace FilterChecks {

  // Payload type a MULTIPART packet carries, or -1 when the packet is no
  // MULTIPART, is empty, or names a type the filter has no limits for (an
  // unknown type, or MULTIPART inside MULTIPART).
  inline int multipartInner(const mesh::Packet* p) {
    if (p == nullptr || p->getPayloadType() != PAYLOAD_TYPE_MULTIPART || p->payload_len < 1) return -1;
    uint8_t inner = p->payload[0] & 0x0F;
    if (inner >= PAYLOAD_TYPE_COUNT || inner == PAYLOAD_TYPE_MULTIPART) return -1;
    return inner;
  }

  // True when an un-scoped flood has reached `max` hops. Off at FILTER_HOPS_OFF.
  inline bool overUnscopedHops(const mesh::Packet* p, uint8_t max) {
    if (max == FILTER_HOPS_OFF) return false;
    return mesh::isUnscopedFlood(p) && p->getPathHashCount() >= max;
  }

  enum HopVerdict : uint8_t {
    HOP_OK = 0,
    HOP_TYPE,       // the type's `filter hops` limit
    HOP_UNSCOPED,   // the type's `filter hops unscoped` limit
  };

  // Both hop limits of `type`, applied to `p` (whatever its own type is).
  inline HopVerdict hopCheck(const mesh::Packet* p, uint8_t type, const PayloadPrefs* prefs,
                             const uint8_t* unscoped) {
    if (type >= PAYLOAD_TYPE_COUNT) return HOP_OK;
    if (p->getPathHashCount() >= prefs[type].hops_max) return HOP_TYPE;
    if (overUnscopedHops(p, unscoped[type])) return HOP_UNSCOPED;
    return HOP_OK;
  }

  // CLI value of `filter hops unscoped <type> <max|off>`: 0-64 or "off".
  inline bool parseUnscopedMax(const char* v, uint8_t* out) {
    if (v == nullptr || out == nullptr) return false;
    if (strcmp(v, "off") == 0) {
      *out = FILTER_HOPS_OFF;
      return true;
    }
    if (v[0] == '\0' || strlen(v) > 3) return false;
    for (const char* c = v; *c; c++) {
      if (*c < '0' || *c > '9') return false;
    }
    long n = atol(v);
    if (n > FILTER_HOPS_MAX) return false;
    *out = (uint8_t)n;
    return true;
  }

  // Drop counters of these checks and of `filter advert time`. Kept apart from
  // Counters; `filter stats reset` clears both.
  struct CheckCounters {
    uint32_t unscoped[PAYLOAD_TYPE_COUNT] = {};    // per type, by `filter hops unscoped`
    uint32_t multipart[PAYLOAD_TYPE_COUNT] = {};   // per carried type, by `filter multipart`
    uint32_t adv_replay = 0;                       // adverts not newer than the origin's last
    uint32_t adv_future = 0;                       // adverts too far ahead of our clock

    void reset() { *this = CheckCounters(); }
  };

  inline void recordUnscoped(CheckCounters& c, uint8_t type) {
    if (type < PAYLOAD_TYPE_COUNT) FilterStat::bump(c.unscoped[type]);
  }

  inline void recordMultipart(CheckCounters& c, uint8_t inner) {
    if (inner < PAYLOAD_TYPE_COUNT) FilterStat::bump(c.multipart[inner]);
  }

  // `filter hops unscoped`: the types that have a limit. Setting view: bare ",".
  inline void formatUnscopedList(char* out, size_t cap, const uint8_t* unscoped) {
    FilterStat::Buf b(out, cap);
    int listed = 0;
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      if (unscoped[i] == FILTER_HOPS_OFF) continue;
      b.add(listed > 0 ? ",%02u:%u" : "> Unscoped max hops: %02u:%u", (unsigned)i, (unsigned)unscoped[i]);
      listed++;
    }
    if (listed == 0) b.add("> Filter: no unscoped hop limits");
    b.markTruncated("..");
  }

  // `filter stats unscoped`: drops per type, with the limit now set.
  inline void formatStatsUnscoped(char* out, size_t cap, const CheckCounters& c, const uint8_t* unscoped) {
    FilterStat::Buf b(out, cap);
    bool any = false;
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      if (c.unscoped[i] > 0 || unscoped[i] != FILTER_HOPS_OFF) { any = true; break; }
    }
    if (!any) {
      b.add("> Filter: no unscoped hop limits");
      return;
    }
    b.add("[TYPE: DROPS(MAX)]");
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      if (c.unscoped[i] == 0 && unscoped[i] == FILTER_HOPS_OFF) continue;
      if (unscoped[i] == FILTER_HOPS_OFF) {
        b.add("\n%02u: %lu(off)", (unsigned)i, (unsigned long)c.unscoped[i]);
      } else {
        b.add("\n%02u: %lu(%u)", (unsigned)i, (unsigned long)c.unscoped[i], (unsigned)unscoped[i]);
      }
    }
    b.markTruncated("..");
  }

  // `filter stats multipart`: drops per carried type.
  inline void formatStatsMultipart(char* out, size_t cap, const CheckCounters& c, bool enabled) {
    FilterStat::Buf b(out, cap);
    uint32_t total = 0;
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) total = FilterStat::addSat(total, c.multipart[i]);
    if (!enabled && total == 0) {
      b.add("> Filter: multipart check off");
      return;
    }
    b.add("> Multipart %s, dropped %lu", enabled ? "on" : "off", (unsigned long)total);
    int listed = 0;
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; i++) {
      if (c.multipart[i] == 0) continue;
      b.add(listed > 0 ? ", %02u: %lu" : " [ %02u: %lu", (unsigned)i, (unsigned long)c.multipart[i]);
      listed++;
    }
    if (listed > 0) b.add(" ]");
    b.markTruncated("..");
  }
}
