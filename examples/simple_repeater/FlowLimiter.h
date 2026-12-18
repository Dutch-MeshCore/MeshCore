#pragma once

#include <stdint.h>
#include <string.h>

// Per-flow rate limiter for the repeater packet filter.
//
// The per-type rate limits are shared by everyone: one noisy pair of nodes
// polling each other eats the whole REQ budget, and every other node's
// requests are dropped with theirs. This limiter gives each flow its own token
// bucket, checked ahead of the shared per-type limit, so the noisy flow runs
// dry while the rest of the mesh keeps its share.
//
// A flow is one of four classes, each keyed on what identifies a conversation
// in the clear part of the payload:
//   req    REQ / RESPONSE   destination hash + source hash
//   conv   TXT_MSG / PATH   destination hash + source hash
//   group  GRP_TXT          channel hash + first relay hop (the origin is
//                           encrypted, so the hop it entered the mesh by
//                           stands in for it)
//   anon   ANON_REQ         destination hash + sender public key prefix
//
// Each class has a burst (bucket size) and a period: a full bucket refills in
// `secs` seconds. Tokens are kept in micro-tokens (FLOW_UNIT per token) so a
// slow refill never rounds down to nothing between close packets.
//
// Overflow: the largest bucket is FLOW_BURST_MAX * FLOW_ACL_MAX * FLOW_UNIT =
// 4 080 000 000, inside uint32. The refill product is formed in 64 bits and
// clamped to the bucket before it is stored, and a gap longer than the full
// refill time short-cuts to a full bucket, so no stored value can wrap.
//
// Machine-made timing: a flow whose packets keep arriving at a steady cadence
// (FLOW_MACHINE_COUNT intervals in a row of at least FLOW_MACHINE_MIN_MS,
// each within max(FLOW_JITTER_MIN_MS, interval/16) of the one before) is
// marked machine-made and refills at half the rate. One irregular interval
// takes two steps off the count, so a poller that misses a beat stays marked
// while a person who briefly typed at an even pace drops out again.
//
// The table is fixed at FLOW_SLOTS entries of 16 bytes (512 bytes). A new flow
// takes an empty slot, else one whose bucket has refilled completely (holding
// it carries no information any more), else the least recently seen one.
//
// Time is millis-based and only compared by unsigned subtraction, so the
// 49-day wrap is harmless. Header-only and firmware-free so it runs on the
// `native` env.

#define FLOW_SLOTS           32
#define FLOW_CLASS_COUNT     4
#define FLOW_UNIT            1000000UL   // micro-tokens per token
#define FLOW_BURST_MAX       255
#define FLOW_SECS_MAX        3600
#define FLOW_ACL_MAX         16
#define FLOW_ACL_DEFAULT     4
#define FLOW_MACHINE_MIN_MS  5000        // shorter gaps neither prove nor break a cadence
#define FLOW_JITTER_MIN_MS   500
#define FLOW_MACHINE_COUNT   4           // regular intervals in a row before a flow is machine-made
#define FLOW_REGULAR_CAP     8
#define FLOW_ANON_KEY_PREFIX 8           // sender public key bytes a login flow is keyed on

enum FlowClass : uint8_t {
  FLOW_REQ = 0,
  FLOW_CONV = 1,
  FLOW_GROUP = 2,
  FLOW_ANON = 3,
  FLOW_NONE = 0xFF,
};

static_assert((uint64_t)FLOW_BURST_MAX * FLOW_ACL_MAX * FLOW_UNIT <= 0xFFFFFFFFULL,
              "largest flow bucket must fit in 32 bits");

struct FlowRule {
  uint8_t burst;    // packets a flow may send back to back; 0 = this class is not limited
  uint8_t reserved;
  uint16_t secs;    // seconds for an empty bucket to refill completely
};

struct FlowPrefs {
  uint8_t enabled = false;
  uint8_t direct = false;               // also limit direct-routed packets
  uint8_t acl_mult = FLOW_ACL_DEFAULT;  // bucket and refill multiplier for ACL flows
  uint8_t reserved = 0;
  FlowRule rules[FLOW_CLASS_COUNT] = {
    [FLOW_REQ] = { 3, 0, 60 },
    [FLOW_CONV] = { 6, 0, 20 },
    [FLOW_GROUP] = { 10, 0, 12 },
    [FLOW_ANON] = { 4, 0, 150 },
  };
};

struct FlowEntry {
  uint32_t key;
  uint32_t last_ms;     // last packet of this flow (also the refill reference)
  uint32_t tokens;      // micro-tokens
  uint16_t ivl_ds;      // previous inter-arrival gap, deciseconds (0 = none yet)
  uint8_t cls;          // FLOW_NONE = empty slot
  uint8_t regular;      // low-jitter intervals in a row (saturating)
};

static_assert(sizeof(FlowEntry) == 16, "flow table entry should stay 16 bytes");

class FlowLimiter {
  FlowEntry _e[FLOW_SLOTS];
  FlowRule _rules[FLOW_CLASS_COUNT];
  uint32_t _salt;
  uint32_t _drops[FLOW_CLASS_COUNT];
  uint32_t _direct_drops;
  uint32_t _evicted;    // live flows pushed out by a full table

  static uint32_t mix(uint32_t h) {
    h ^= h >> 16;
    h *= 0x85EBCA6BUL;
    h ^= h >> 13;
    h *= 0xC2B2AE35UL;
    h ^= h >> 16;
    return h;
  }

  static void bump(uint32_t& c) {
    if (c < 0xFFFFFFFFUL) c++;
  }

  // ms for an empty bucket to fill again; machine-made flows take twice as long
  uint32_t fullMs(uint8_t cls, bool machine) const {
    uint32_t ms = (uint32_t)_rules[cls].secs * 1000UL;
    return machine ? ms * 2 : ms;
  }

  bool idle(const FlowEntry& e, uint32_t now_ms) const {
    if (e.cls >= FLOW_CLASS_COUNT) return true;
    return now_ms - e.last_ms >= fullMs(e.cls, isMachine(e));
  }

  int slotFor(uint32_t now_ms, bool* busy_evict) {
    *busy_evict = false;
    int oldest = 0;
    uint32_t oldest_age = 0;
    for (int i = 0; i < FLOW_SLOTS; i++) {
      if (_e[i].cls >= FLOW_CLASS_COUNT) return i;
    }
    for (int i = 0; i < FLOW_SLOTS; i++) {
      if (idle(_e[i], now_ms)) return i;
      uint32_t age = now_ms - _e[i].last_ms;
      if (age >= oldest_age) {
        oldest_age = age;
        oldest = i;
      }
    }
    *busy_evict = true;
    return oldest;
  }

public:
  FlowLimiter() : _salt(0x6A09E667UL) {
    FlowPrefs defaults;
    configure(defaults.rules);
    clear();
    resetStats();
  }

  // ---- pure helpers (tested directly) --------------------------------------

  static uint32_t capacity(uint8_t burst, uint8_t mult) {
    if (burst > FLOW_BURST_MAX) burst = FLOW_BURST_MAX;
    if (mult < 1) mult = 1;
    if (mult > FLOW_ACL_MAX) mult = FLOW_ACL_MAX;
    return (uint32_t)burst * mult * FLOW_UNIT;
  }

  // Micro-tokens a flow earns over `elapsed_ms`, never more than the bucket.
  static uint32_t refill(uint32_t elapsed_ms, uint8_t burst, uint16_t secs, uint8_t mult, bool machine) {
    uint32_t cap = capacity(burst, mult);
    if (secs == 0) return cap;   // no period: always full
    if (secs > FLOW_SECS_MAX) secs = FLOW_SECS_MAX;
    uint64_t full_ms = (uint64_t)secs * 1000ULL * (machine ? 2 : 1);
    if (elapsed_ms >= full_ms) return cap;
    // elapsed < 7.2e6 ms, cap <= 4.08e9: the product stays below 3e16
    uint64_t add = (uint64_t)elapsed_ms * cap / full_ms;
    return add > cap ? cap : (uint32_t)add;
  }

  // True when the gap `cur_ds` repeats `prev_ds` closely enough to look scheduled.
  static bool regularInterval(uint16_t prev_ds, uint16_t cur_ds) {
    const uint16_t min_ds = FLOW_MACHINE_MIN_MS / 100;
    if (prev_ds < min_ds || cur_ds < min_ds) return false;
    uint16_t diff = prev_ds > cur_ds ? prev_ds - cur_ds : cur_ds - prev_ds;
    uint16_t tol = prev_ds / 16;
    if (tol < FLOW_JITTER_MIN_MS / 100) tol = FLOW_JITTER_MIN_MS / 100;
    return diff <= tol;
  }

  static bool isMachine(const FlowEntry& e) { return e.regular >= FLOW_MACHINE_COUNT; }

  // Only a saved access-list entry with a role above guest widens a flow:
  // permissions 0 is a deleted slot, and a shared (guest / read-only password)
  // login is transient and never saved.
  static bool aclCounts(uint8_t permissions, bool shared_login) {
    return !shared_login && (permissions & 3) != 0;
  }

  // Payload type numbers, mirrored from Packet.h so this header stays
  // firmware-free (Filter.cpp checks they still match).
  enum : uint8_t {
    TYPE_REQ = 0x00,
    TYPE_RESPONSE = 0x01,
    TYPE_TXT_MSG = 0x02,
    TYPE_GRP_TXT = 0x05,
    TYPE_ANON_REQ = 0x07,
    TYPE_PATH = 0x08,
  };

  static uint8_t classOf(uint8_t type) {
    switch (type) {
      case TYPE_REQ:
      case TYPE_RESPONSE: return FLOW_REQ;
      case TYPE_TXT_MSG:
      case TYPE_PATH: return FLOW_CONV;
      case TYPE_GRP_TXT: return FLOW_GROUP;
      case TYPE_ANON_REQ: return FLOW_ANON;
      default: return FLOW_NONE;
    }
  }

  // The flow a packet belongs to. `first_hop` / `hop_len` is the first relay
  // hash in a flood path (nullptr / 0 when the packet came straight from its
  // origin, or is direct-routed). False when the packet is in no flow class or
  // too short to carry its key.
  bool classify(uint8_t type, const uint8_t* payload, uint8_t payload_len, const uint8_t* first_hop,
                uint8_t hop_len, uint8_t* cls, uint32_t* key) const {
    uint8_t c = classOf(type);
    if (c == FLOW_NONE || payload == nullptr) return false;
    uint32_t h = 2166136261UL ^ _salt;
    auto feed = [&h](const uint8_t* p, uint8_t n) {
      for (uint8_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619UL;
      }
    };
    feed(&c, 1);
    switch (c) {
      case FLOW_REQ:
      case FLOW_CONV:
        if (payload_len < 2) return false;
        feed(payload, 2);   // dest hash, src hash
        break;
      case FLOW_GROUP:
        if (payload_len < 1) return false;
        feed(payload, 1);   // channel hash
        if (first_hop != nullptr && hop_len > 0) {
          feed(&hop_len, 1);
          feed(first_hop, hop_len);
        }
        break;
      case FLOW_ANON:
        if (payload_len < 1 + FLOW_ANON_KEY_PREFIX) return false;
        feed(payload, 1 + FLOW_ANON_KEY_PREFIX);   // dest hash, sender key prefix
        break;
    }
    *cls = c;
    *key = mix(h);
    return true;
  }

  // ---- configuration -------------------------------------------------------

  // Rules are copied in; secs is clamped to 1..FLOW_SECS_MAX. Live flows keep
  // their tokens (clamped to the new bucket on their next packet).
  void configure(const FlowRule* rules) {
    for (int i = 0; i < FLOW_CLASS_COUNT; i++) {
      _rules[i] = rules[i];
      if (_rules[i].secs < 1) _rules[i].secs = 1;
      if (_rules[i].secs > FLOW_SECS_MAX) _rules[i].secs = FLOW_SECS_MAX;
    }
  }

  // Reseeds the key hash (and forgets every flow, whose keys no longer line up).
  void setSalt(uint32_t salt) {
    _salt = salt;
    clear();
  }

  void clear() {
    memset(_e, 0, sizeof(_e));
    for (int i = 0; i < FLOW_SLOTS; i++) _e[i].cls = FLOW_NONE;
  }

  void resetStats() {
    memset(_drops, 0, sizeof(_drops));
    _direct_drops = 0;
    _evicted = 0;
  }

  // ---- the check -----------------------------------------------------------

  // Takes a token from the flow's bucket: true when it may be forwarded. `mult`
  // (1..FLOW_ACL_MAX) scales both the bucket and its refill rate. A drop is
  // counted against the class, and against direct traffic when `direct`.
  bool allow(uint8_t cls, uint32_t key, uint8_t mult, uint32_t now_ms, bool direct = false) {
    if (cls >= FLOW_CLASS_COUNT) return true;
    const FlowRule& r = _rules[cls];
    if (r.burst == 0) return true;   // class not limited
    uint32_t cap = capacity(r.burst, mult);

    FlowEntry* e = nullptr;
    for (int i = 0; i < FLOW_SLOTS; i++) {
      if (_e[i].cls == cls && _e[i].key == key) {
        e = &_e[i];
        break;
      }
    }

    if (e == nullptr) {
      bool busy;
      e = &_e[slotFor(now_ms, &busy)];
      if (busy) bump(_evicted);
      e->key = key;
      e->cls = cls;
      e->last_ms = now_ms;
      e->tokens = cap;
      e->ivl_ds = 0;
      e->regular = 0;
    } else {
      uint32_t elapsed = now_ms - e->last_ms;   // unsigned: wrap-safe
      uint32_t gap_ds = elapsed / 100;
      uint16_t cur_ds = gap_ds > 0xFFFF ? 0xFFFF : (uint16_t)gap_ds;
      if (cur_ds >= FLOW_MACHINE_MIN_MS / 100) {
        if (e->ivl_ds != 0) {
          if (regularInterval(e->ivl_ds, cur_ds)) {
            if (e->regular < FLOW_REGULAR_CAP) e->regular++;
          } else {
            e->regular = e->regular >= 2 ? e->regular - 2 : 0;
          }
        }
        e->ivl_ds = cur_ds;
      }
      uint32_t add = refill(elapsed, r.burst, r.secs, mult, isMachine(*e));
      if (e->tokens > cap) e->tokens = cap;
      e->tokens = add >= cap - e->tokens ? cap : e->tokens + add;
      e->last_ms = now_ms;
    }

    if (e->tokens >= FLOW_UNIT) {
      e->tokens -= FLOW_UNIT;
      return true;
    }
    bump(_drops[cls]);
    if (direct) bump(_direct_drops);
    return false;
  }

  // ---- stats ---------------------------------------------------------------

  uint32_t drops(uint8_t cls) const { return cls < FLOW_CLASS_COUNT ? _drops[cls] : 0; }
  uint32_t directDrops() const { return _direct_drops; }
  uint32_t evicted() const { return _evicted; }
  int capacitySlots() const { return FLOW_SLOTS; }

  // Flows still holding information (bucket not yet refilled) at `now_ms`.
  int tracked(uint32_t now_ms) const {
    int n = 0;
    for (int i = 0; i < FLOW_SLOTS; i++) {
      if (!idle(_e[i], now_ms)) n++;
    }
    return n;
  }

  int machineCount(uint32_t now_ms) const {
    int n = 0;
    for (int i = 0; i < FLOW_SLOTS; i++) {
      if (!idle(_e[i], now_ms) && isMachine(_e[i])) n++;
    }
    return n;
  }

  const FlowEntry* entries() const { return _e; }
};
