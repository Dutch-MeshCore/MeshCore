#pragma once

#include <stdint.h>
#include <string.h>

// Two request-pattern checks for the repeater packet filter, beside the
// per-flow limiter (FlowLimiter.h). Both look only at what is readable in the
// clear and keep small fixed tables in RAM.
//
// Login sweep (`filter flow sweep <targets> <minutes>`)
//   One login key (an ANON_REQ sender's public key) may log in to at most
//   `targets` different nodes per window through this repeater. Logins to a
//   node it already used in the window always pass, so a user retrying a
//   password is left to the per-flow `anon` bucket; a key walking through every
//   repeater and room server in range is stopped at the budget. The window
//   starts at the key's first login and runs `minutes` from there.
//   Table: SWEEP_SLOTS keys of 20 bytes. A new key takes an empty or expired
//   slot, else the one whose window started longest ago.
//
// Dead target (`filter flow dead <requests> <minutes>`)
//   A request flow A->B (REQ, or a login ANON_REQ) whose last `requests`
//   requests through here saw no reply from B to A is held: from then on one
//   request per `minutes` passes, the rest are dropped. Any reply from B to A
//   seen here (RESPONSE, PATH or TXT_MSG) clears the flow, and a flow quiet for
//   DEAD_QUIET_MS starts over. Pollers of a node that left the mesh stop
//   flooding it; the occasional request still gets through, so the target is
//   found again as soon as it answers.
//   Flows are keyed on the 1-byte destination and source hashes (a login's
//   source is the first byte of its key), the same bytes a reply carries in
//   the other order. Table: DEAD_SLOTS flows of 12 bytes. A new flow takes an
//   empty or quiet slot, else the least recently requested one that is not
//   held, else the least recently requested one.
//
// Undo: a check that lets a packet through records how the entry it changed
// looked before, and undo() puts it back. The filter calls undo() when a later
// rule drops the packet after all, so only packets that are really relayed use
// up a key's budget or count as a request.
//
// Time is millis-based and compared by unsigned subtraction, so the 49-day wrap
// is harmless. Header-only and firmware-free so it runs on the `native` env.

#define SWEEP_SLOTS        16
#define SWEEP_TARGETS_MAX  8
#define SWEEP_MINS_MAX     1440
#define DEAD_SLOTS         32
#define DEAD_REQUESTS_MAX  50
#define DEAD_MINS_MAX      1440
#define DEAD_QUIET_MS      (24UL * 3600UL * 1000UL)

struct FlowGuardPrefs {
  uint8_t sweep_targets = 0;   // 0 = sweep check off
  uint8_t dead_requests = 0;   // 0 = dead-target hold off
  uint16_t sweep_mins = 60;
  uint16_t dead_mins = 10;
  uint16_t reserved = 0;
};

static_assert(sizeof(FlowGuardPrefs) == 8, "FlowGuardPrefs is stored raw in /filter_prefs");

struct SweepEntry {
  uint32_t key;        // salted hash of the sender's public key
  uint32_t start_ms;   // first login of this window
  uint8_t n;           // targets used (0 = empty slot)
  uint8_t dests[SWEEP_TARGETS_MAX];
  uint8_t pad[3];
};

static_assert(sizeof(SweepEntry) == 20, "sweep table entry should stay 20 bytes");

struct DeadEntry {
  uint32_t last_req_ms;    // last request seen (passed or held)
  uint32_t last_pass_ms;   // last request let through while held
  uint8_t dst;
  uint8_t src;
  uint8_t unanswered;      // requests since the last reply, saturating; 0 = empty slot
  uint8_t held;
};

static_assert(sizeof(DeadEntry) == 12, "dead-target table entry should stay 12 bytes");

class FlowGuard {
  SweepEntry _sweep[SWEEP_SLOTS];
  DeadEntry _dead[DEAD_SLOTS];
  uint32_t _salt;
  uint32_t _sweep_drops;
  uint32_t _dead_drops;
  uint32_t _dead_cleared;   // held flows a reply brought back
  int8_t _undo_sweep;       // slot changed by the last sweepAllow() that passed, -1 = none
  int8_t _undo_dead;
  SweepEntry _sweep_before;
  DeadEntry _dead_before;

  static void bump(uint32_t& c) {
    if (c < 0xFFFFFFFFUL) c++;
  }

public:
  // Payload type numbers, mirrored from Packet.h so this header stays
  // firmware-free (Filter.cpp checks they still match).
  enum : uint8_t {
    TYPE_REQ = 0x00,
    TYPE_RESPONSE = 0x01,
    TYPE_TXT_MSG = 0x02,
    TYPE_ANON_REQ = 0x07,
    TYPE_PATH = 0x08,
  };
  static const uint8_t KEY_LEN = 32;

  FlowGuard() : _salt(0xBB67AE85UL) {
    clear();
    resetStats();
  }

  // Forget the recorded changes (start of a new packet).
  void forgetUndo() {
    _undo_sweep = -1;
    _undo_dead = -1;
  }

  // Put back the entries the current packet changed.
  void undo() {
    if (_undo_sweep >= 0) _sweep[_undo_sweep] = _sweep_before;
    if (_undo_dead >= 0) _dead[_undo_dead] = _dead_before;
    forgetUndo();
  }

  void setSalt(uint32_t salt) {
    _salt = salt;
    clearSweep();
  }

  void clear() {
    clearSweep();
    clearDead();
  }
  void clearSweep() {
    memset(_sweep, 0, sizeof(_sweep));
    _undo_sweep = -1;
  }
  void clearDead() {
    memset(_dead, 0, sizeof(_dead));
    _undo_dead = -1;
  }

  void resetStats() {
    _sweep_drops = 0;
    _dead_drops = 0;
    _dead_cleared = 0;
  }

  // ---- packet shapes (tested directly) --------------------------------------

  // A request A->B: true with its destination and source hash bytes.
  static bool requestOf(uint8_t type, const uint8_t* payload, uint8_t len, uint8_t* dst, uint8_t* src) {
    if (payload == nullptr) return false;
    if (type == TYPE_REQ && len >= 2) {
      *dst = payload[0];
      *src = payload[1];
      return true;
    }
    if (type == TYPE_ANON_REQ && len >= 1 + KEY_LEN) {
      *dst = payload[0];
      *src = payload[1];   // the first byte of the sender's key is its hash
      return true;
    }
    return false;
  }

  // A reply B->A: true with its destination (A) and source (B) hash bytes.
  static bool replyOf(uint8_t type, const uint8_t* payload, uint8_t len, uint8_t* dst, uint8_t* src) {
    if (payload == nullptr || len < 2) return false;
    if (type != TYPE_RESPONSE && type != TYPE_PATH && type != TYPE_TXT_MSG) return false;
    *dst = payload[0];
    *src = payload[1];
    return true;
  }

  uint32_t keyHash(const uint8_t* key) const {
    uint32_t h = 2166136261UL ^ _salt;
    for (uint8_t i = 0; i < KEY_LEN; i++) {
      h ^= key[i];
      h *= 16777619UL;
    }
    return h ? h : 1;
  }

  // ---- login sweep ------------------------------------------------------------

  // A login from `key` (KEY_LEN bytes) to the node with hash `dest`: false when
  // it would be one target too many for this key's window.
  bool sweepAllow(const uint8_t* key, uint8_t dest, uint8_t targets, uint16_t mins, uint32_t now_ms) {
    if (targets == 0 || key == nullptr) return true;
    if (targets > SWEEP_TARGETS_MAX) targets = SWEEP_TARGETS_MAX;
    uint32_t window_ms = (uint32_t)(mins == 0 ? 1 : mins) * 60000UL;
    uint32_t k = keyHash(key);

    int slot = -1;
    for (int i = 0; i < SWEEP_SLOTS; i++) {
      if (_sweep[i].n != 0 && _sweep[i].key == k) {
        slot = i;
        break;
      }
    }
    bool fresh = slot < 0 || now_ms - _sweep[slot].start_ms >= window_ms;   // unknown, or window over
    if (slot < 0) {
      uint32_t oldest = 0;
      for (int i = 0; i < SWEEP_SLOTS; i++) {
        uint32_t age = now_ms - _sweep[i].start_ms;
        if (_sweep[i].n == 0 || age >= window_ms) {
          slot = i;
          break;
        }
        if (slot < 0 || age >= oldest) {
          oldest = age;
          slot = i;
        }
      }
    }
    SweepEntry* e = &_sweep[slot];
    _sweep_before = *e;
    _undo_sweep = (int8_t)slot;

    if (fresh) {
      memset(e, 0, sizeof(*e));
      e->key = k;
      e->start_ms = now_ms;
      e->n = 1;
      e->dests[0] = dest;
      return true;
    }

    for (uint8_t i = 0; i < e->n && i < SWEEP_TARGETS_MAX; i++) {
      if (e->dests[i] == dest) return true;   // a node it already logged in to
    }
    if (e->n < targets) {
      e->dests[e->n++] = dest;
      return true;
    }
    _undo_sweep = -1;   // nothing changed
    bump(_sweep_drops);
    return false;
  }

  // Keys inside a live window at `now_ms`.
  int sweepTracked(uint16_t mins, uint32_t now_ms) const {
    uint32_t window_ms = (uint32_t)(mins == 0 ? 1 : mins) * 60000UL;
    int n = 0;
    for (int i = 0; i < SWEEP_SLOTS; i++) {
      if (_sweep[i].n != 0 && now_ms - _sweep[i].start_ms < window_ms) n++;
    }
    return n;
  }

  // ---- dead target -------------------------------------------------------------

  // A request A->B (`dst` = B, `src` = A): false when the flow is held and its
  // one request per `mins` has already gone through.
  bool deadAllow(uint8_t dst, uint8_t src, uint8_t requests, uint16_t mins, uint32_t now_ms) {
    if (requests == 0) return true;
    uint32_t hold_ms = (uint32_t)(mins == 0 ? 1 : mins) * 60000UL;

    int slot = -1;
    for (int i = 0; i < DEAD_SLOTS; i++) {
      if (_dead[i].unanswered != 0 && _dead[i].dst == dst && _dead[i].src == src) {
        slot = i;
        break;
      }
    }
    // a new flow, or one quiet for a day, starts from nothing; a slot taken over
    // from another flow must not keep any of that flow's state
    bool fresh = slot < 0 || now_ms - _dead[slot].last_req_ms >= DEAD_QUIET_MS;
    if (slot < 0) slot = deadSlot(now_ms);
    DeadEntry* e = &_dead[slot];
    _dead_before = *e;
    _undo_dead = (int8_t)slot;

    if (fresh) {
      memset(e, 0, sizeof(*e));
      e->dst = dst;
      e->src = src;
    }
    e->last_req_ms = now_ms;

    if (e->held) {
      if (now_ms - e->last_pass_ms >= hold_ms) {
        e->last_pass_ms = now_ms;
        return true;
      }
      _undo_dead = -1;   // a held request seen: keep it, the flow is not quiet
      bump(_dead_drops);
      return false;
    }
    if (e->unanswered < 0xFF) e->unanswered++;
    if (e->unanswered >= requests) {
      // this is the last unanswered request let through freely; the next one
      // waits a full hold period
      e->held = 1;
      e->last_pass_ms = now_ms;
    }
    return true;
  }

  // A reply B->A (`dst` = A, `src` = B): clears the flow A->B.
  void deadReply(uint8_t dst, uint8_t src) {
    for (int i = 0; i < DEAD_SLOTS; i++) {
      DeadEntry& e = _dead[i];
      if (e.unanswered != 0 && e.dst == src && e.src == dst) {
        if (e.held) bump(_dead_cleared);
        memset(&e, 0, sizeof(e));
        if (_undo_dead == i) _undo_dead = -1;
      }
    }
  }

  int deadHeld(uint32_t now_ms) const {
    int n = 0;
    for (int i = 0; i < DEAD_SLOTS; i++) {
      if (_dead[i].unanswered != 0 && _dead[i].held && now_ms - _dead[i].last_req_ms < DEAD_QUIET_MS) n++;
    }
    return n;
  }

  int deadTracked(uint32_t now_ms) const {
    int n = 0;
    for (int i = 0; i < DEAD_SLOTS; i++) {
      if (_dead[i].unanswered != 0 && now_ms - _dead[i].last_req_ms < DEAD_QUIET_MS) n++;
    }
    return n;
  }

  uint32_t sweepDrops() const { return _sweep_drops; }
  uint32_t deadDrops() const { return _dead_drops; }
  uint32_t deadCleared() const { return _dead_cleared; }
  const DeadEntry* deadEntries() const { return _dead; }

private:
  int deadSlot(uint32_t now_ms) const {
    int free_quiet = -1;
    int lru_open = -1, lru_any = 0;
    uint32_t age_open = 0, age_any = 0;
    for (int i = 0; i < DEAD_SLOTS; i++) {
      const DeadEntry& e = _dead[i];
      uint32_t age = now_ms - e.last_req_ms;
      if (e.unanswered == 0 || age >= DEAD_QUIET_MS) {
        free_quiet = i;
        break;
      }
      if (!e.held && (lru_open < 0 || age >= age_open)) {
        age_open = age;
        lru_open = i;
      }
      if (age >= age_any) {
        age_any = age;
        lru_any = i;
      }
    }
    if (free_quiet >= 0) return free_quiet;
    return lru_open >= 0 ? lru_open : lru_any;
  }
};
