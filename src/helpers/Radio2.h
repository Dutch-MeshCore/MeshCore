#pragma once

// radio2: one transceiver serving two LoRa presets.
//
// The node's normal preset stays the protected "home" preset. In short,
// scheduled windows the radio retunes to a second "alt" preset to listen
// and, by policy, to carry adverts and group-channel floods between the
// two networks. Everything here is pure logic (no radio, clock or file
// system) so it runs in the native tests; the repeater wires it up.
//
// Off by default. While off, nothing in here is consulted.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <Packet.h>

#define RADIO2_HOME  0
#define RADIO2_ALT   1

// what may cross (bit mask)
#define RADIO2_CROSS_NONE      0
#define RADIO2_CROSS_ADVERTS   1
#define RADIO2_CROSS_CHANNELS  2
#define RADIO2_CROSS_ALL       3

// which way (bit mask)
#define RADIO2_DIR_IN    1    // alt -> home
#define RADIO2_DIR_OUT   2    // home -> alt
#define RADIO2_DIR_BOTH  3

#define RADIO2_PERIOD_MIN_S     10
#define RADIO2_PERIOD_MAX_S     3600
#define RADIO2_WINDOW_MIN_MS    500
#define RADIO2_WINDOW_MAX_MS    60000
#define RADIO2_WAIT_MAX_MS      30000
#define RADIO2_TTL_MAX_S        7200

struct Radio2Prefs {
  uint8_t  enabled = 0;
  float    freq = 0;          // 0 = alt preset not configured
  float    bw = 0;
  uint8_t  sf = 0;
  uint8_t  cr = 0;
  uint16_t period_s = 60;     // one alt window per period
  uint16_t window_ms = 3000;  // time spent on the alt preset per window
  uint16_t wait_ms = 2000;    // how long to wait for home to go quiet before skipping a window
  uint16_t ttl_s = 0;         // deadline for packets waiting for alt; 0 = 2 x period
  uint8_t  tx = 1;            // 0 = listen only on alt
  uint8_t  cross = RADIO2_CROSS_ALL;
  uint8_t  dir = RADIO2_DIR_BOTH;

  bool hasParams() const { return freq > 0 && bw > 0 && sf > 0 && cr > 0; }

  // bring values loaded from storage back into range
  void sanitize() {
    enabled = enabled ? 1 : 0;
    tx = tx ? 1 : 0;
    cross &= RADIO2_CROSS_ALL;
    dir &= RADIO2_DIR_BOTH;
    if (dir == 0) dir = RADIO2_DIR_BOTH;
    if (period_s < RADIO2_PERIOD_MIN_S) period_s = RADIO2_PERIOD_MIN_S;
    if (period_s > RADIO2_PERIOD_MAX_S) period_s = RADIO2_PERIOD_MAX_S;
    if (window_ms < RADIO2_WINDOW_MIN_MS) window_ms = RADIO2_WINDOW_MIN_MS;
    if (window_ms > RADIO2_WINDOW_MAX_MS) window_ms = RADIO2_WINDOW_MAX_MS;
    if (wait_ms > RADIO2_WAIT_MAX_MS) wait_ms = RADIO2_WAIT_MAX_MS;
    if (ttl_s > RADIO2_TTL_MAX_S) ttl_s = RADIO2_TTL_MAX_S;
    if (!(freq >= 150.0f && freq <= 2500.0f && bw >= 7.0f && bw <= 500.0f && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8)) {
      freq = bw = 0; sf = cr = 0;   // unusable preset: forget it
    }
    if (!hasParams()) enabled = 0;
  }
  uint32_t ttlMillis() const { return (uint32_t)(ttl_s ? ttl_s : 2 * (uint32_t)period_s) * 1000UL; }
  // windows may take at most a quarter of the period
  uint32_t effectiveWindowMs() const {
    uint32_t cap = (uint32_t)period_s * 1000UL / 4;
    return window_ms > cap ? cap : window_ms;
  }
};

// ---- policy ---------------------------------------------------------------

enum Radio2Route : uint8_t {
  RADIO2_ROUTE_DROP = 0,      // do not retransmit at all
  RADIO2_ROUTE_HOME,          // retransmit on home only (today's behaviour)
  RADIO2_ROUTE_HOME_AND_ALT,  // retransmit on home, plus a copy for alt
  RADIO2_ROUTE_TO_HOME,       // arrived on alt, carry it to home
};

// Can this payload type cross at all, given the 'cross' setting?
// Only adverts and group-channel traffic ever cross; DMs, ACKs, path
// returns, traces, requests and responses never do.
inline bool radio2TypeCrosses(uint8_t payload_type, uint8_t cross) {
  switch (payload_type) {
    case PAYLOAD_TYPE_ADVERT:
      return (cross & RADIO2_CROSS_ADVERTS) != 0;
    case PAYLOAD_TYPE_GRP_TXT:
    case PAYLOAD_TYPE_GRP_DATA:
      return (cross & RADIO2_CROSS_CHANNELS) != 0;
    default:
      return false;
  }
}

// Decide where a packet the mesh layer wants to retransmit goes.
// 'alt_tx' is false in listen-only mode.
inline Radio2Route radio2RouteRetransmit(uint8_t arrived_on, bool is_flood, uint8_t payload_type,
                                         uint8_t cross, uint8_t dir, bool alt_tx) {
  bool crosses = is_flood && radio2TypeCrosses(payload_type, cross);
  if (arrived_on == RADIO2_ALT) {
    // a guest on alt: never repeat alt traffic on alt, only carry it home
    return (crosses && (dir & RADIO2_DIR_IN)) ? RADIO2_ROUTE_TO_HOME : RADIO2_ROUTE_DROP;
  }
  return (crosses && alt_tx && (dir & RADIO2_DIR_OUT)) ? RADIO2_ROUTE_HOME_AND_ALT : RADIO2_ROUTE_HOME;
}

// ---- scheduler ------------------------------------------------------------

class Radio2Scheduler {
public:
  enum State : uint8_t { R2_IDLE = 0, R2_HOME, R2_WAIT_SAFE, R2_ALT, R2_RETURNING };
  enum Action : uint8_t { R2_NONE = 0, R2_GO_ALT, R2_GO_HOME };

  struct Inputs {
    bool tx_busy;     // a transmit is in flight
    bool rx_busy;     // the radio is mid-receive (preamble/header seen, or a packet not yet read)
    bool home_due;    // the home outbound queue has packets due now
  };

  uint32_t windows_run = 0, windows_skipped = 0, windows_cut = 0;

  Radio2Scheduler() : _state(R2_IDLE), _period(60000), _window(3000), _wait(2000), _cap(3000),
                      _next(0), _mark(0) { }

  void configure(uint32_t period_ms, uint32_t window_ms, uint32_t wait_ms, uint32_t cap_ms) {
    _period = period_ms; _window = window_ms; _wait = wait_ms; _cap = cap_ms;
  }
  void setReturnCap(uint32_t cap_ms) { _cap = cap_ms; }

  // First window one full period from now.
  void start(uint32_t now) { _state = R2_HOME; _next = now + _period; }

  // Back to idle. If the radio is on alt the caller must retune home itself.
  void stop() { _state = R2_IDLE; }

  void resetCounters() { windows_run = windows_skipped = windows_cut = 0; }

  State state() const { return _state; }
  bool isRunning() const { return _state != R2_IDLE; }
  bool onAlt() const { return _state == R2_ALT || _state == R2_RETURNING; }

  // ms left in the current alt window (0 if not in one)
  uint32_t windowRemaining(uint32_t now) const {
    if (_state != R2_ALT) return 0;
    int32_t left = (int32_t)(_mark + _window - now);
    return left > 0 ? (uint32_t)left : 0;
  }

  // ms until the next window is due (0 if due/active or idle)
  uint32_t nextWindowIn(uint32_t now) const {
    if (_state != R2_HOME) return 0;
    int32_t left = (int32_t)(_next - now);
    return left > 0 ? (uint32_t)left : 0;
  }

  Action tick(uint32_t now, const Inputs& in) {
    switch (_state) {
      case R2_IDLE:
        return R2_NONE;

      case R2_HOME:
        if (!reached(now, _next)) return R2_NONE;
        _state = R2_WAIT_SAFE;
        _mark = now;
        // fall through: maybe it is safe right now

      case R2_WAIT_SAFE:
        if (!in.tx_busy && !in.rx_busy && !in.home_due) {
          _state = R2_ALT;
          _mark = now;          // window start
          windows_run++;
          return R2_GO_ALT;
        }
        if ((uint32_t)(now - _mark) >= _wait) {
          windows_skipped++;    // home never went quiet: home wins, try next period
          _state = R2_HOME;
          advanceNext(now);
        }
        return R2_NONE;

      case R2_ALT:
        if ((uint32_t)(now - _mark) < _window) return R2_NONE;
        _state = R2_RETURNING;
        _mark = now;            // return start
        // fall through

      case R2_RETURNING:
        if (in.tx_busy) return R2_NONE;   // never leave mid-TX (the dispatcher's own TX timeout bounds this)
        if (in.rx_busy && (uint32_t)(now - _mark) < _cap) return R2_NONE;
        if (in.rx_busy) windows_cut++;   // channel stayed busy past the cap
        _state = R2_HOME;
        advanceNext(now);
        return R2_GO_HOME;
    }
    return R2_NONE;
  }

private:
  State _state;
  uint32_t _period, _window, _wait, _cap;
  uint32_t _next;   // when the next window is due
  uint32_t _mark;   // R2_WAIT_SAFE: wait start; R2_ALT: window start; R2_RETURNING: return start

  static bool reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

  // keep the phase of the schedule, but never schedule in the past
  void advanceNext(uint32_t now) {
    do { _next += _period; } while (reached(now, _next));
  }
};

// ---- bounded queue for packets waiting for the alt preset -----------------

template <typename T, int N>
class Radio2Queue {
  T* _items[N];
  uint32_t _due[N];
  uint32_t _deadline[N];
  uint8_t _pri[N];
  int _num;

  static bool reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

  // best due entry: lowest priority value, then earliest due time
  int bestDue(uint32_t now) const {
    int best = -1;
    for (int i = 0; i < _num; i++) {
      if (!reached(now, _due[i])) continue;
      if (best < 0 || _pri[i] < _pri[best]
          || (_pri[i] == _pri[best] && (int32_t)(_due[i] - _due[best]) < 0)) {
        best = i;
      }
    }
    return best;
  }

public:
  Radio2Queue() : _num(0) { }

  int count() const { return _num; }
  int capacity() const { return N; }
  bool isFull() const { return _num >= N; }

  bool add(T* item, uint8_t pri, uint32_t due_at, uint32_t deadline) {
    if (_num >= N) return false;
    _items[_num] = item;
    _pri[_num] = pri;
    _due[_num] = due_at;
    _deadline[_num] = deadline;
    _num++;
    return true;
  }

  int countDue(uint32_t now) const {
    int n = 0;
    for (int i = 0; i < _num; i++) if (reached(now, _due[i])) n++;
    return n;
  }

  T* peekNext(uint32_t now) const {
    int i = bestDue(now);
    return i < 0 ? NULL : _items[i];
  }

  T* takeNext(uint32_t now) {
    int i = bestDue(now);
    return i < 0 ? NULL : removeAt(i);
  }

  // one entry whose deadline has passed (caller frees it), or NULL
  T* takeExpired(uint32_t now) {
    for (int i = 0; i < _num; i++) {
      if (reached(now, _deadline[i])) return removeAt(i);
    }
    return NULL;
  }

  // any entry (to drain the queue), or NULL
  T* takeAny() { return _num > 0 ? removeAt(_num - 1) : NULL; }

private:
  T* removeAt(int i) {
    T* item = _items[i];
    _num--;
    for (int j = i; j < _num; j++) {
      _items[j] = _items[j + 1];
      _pri[j] = _pri[j + 1];
      _due[j] = _due[j + 1];
      _deadline[j] = _deadline[j + 1];
    }
    return item;
  }
};

// ---- CLI (configuration part) ----------------------------------------------

#define RADIO2_CMD_UNHANDLED  0   // not a config command (status etc.), caller handles it
#define RADIO2_CMD_OK         1   // handled, nothing changed
#define RADIO2_CMD_CHANGED    2   // handled, prefs changed: save + re-apply

inline const char* radio2CrossName(uint8_t cross) {
  switch (cross & RADIO2_CROSS_ALL) {
    case RADIO2_CROSS_NONE: return "none";
    case RADIO2_CROSS_ADVERTS: return "adverts";
    case RADIO2_CROSS_CHANNELS: return "channels";
    default: return "all";
  }
}

inline const char* radio2DirName(uint8_t dir) {
  switch (dir & RADIO2_DIR_BOTH) {
    case RADIO2_DIR_IN: return "in";
    case RADIO2_DIR_OUT: return "out";
    default: return "both";
  }
}

// a float with up to 3 decimals, without needing printf float support
inline void radio2FormatFloat(char* dest, float v) {
  long milli = (long)(v * 1000.0f + (v >= 0 ? 0.5f : -0.5f));
  long whole = milli / 1000;
  long frac = milli % 1000;
  if (frac < 0) frac = -frac;
  if (frac == 0) {
    sprintf(dest, "%ld", whole);
  } else if (frac % 100 == 0) {
    sprintf(dest, "%ld.%ld", whole, frac / 100);
  } else if (frac % 10 == 0) {
    sprintf(dest, "%ld.%02ld", whole, frac / 10);
  } else {
    sprintf(dest, "%ld.%03ld", whole, frac);
  }
}

inline void radio2FormatConfig(const Radio2Prefs& p, char* reply) {
  char f[16], bw[16];
  radio2FormatFloat(f, p.freq);
  radio2FormatFloat(bw, p.bw);
  sprintf(reply, "> %s, params %s,%s,%d,%d, period %ds, window %dms, wait %dms, ttl %lus, tx %s, cross %s, dir %s",
          p.enabled ? "on" : "off", f, bw, (int)p.sf, (int)p.cr, (int)p.period_s, (int)p.window_ms,
          (int)p.wait_ms, (unsigned long)(p.ttlMillis() / 1000), p.tx ? "on" : "off",
          radio2CrossName(p.cross), radio2DirName(p.dir));
}

inline bool radio2ParseOnOff(const char* s, uint8_t& out) {
  if (strcmp(s, "on") == 0 || strcmp(s, "1") == 0) { out = 1; return true; }
  if (strcmp(s, "off") == 0 || strcmp(s, "0") == 0) { out = 0; return true; }
  return false;
}

// strict unsigned integer parse
inline bool radio2ParseUint(const char* s, uint32_t& out) {
  if (*s == 0) return false;
  char* end = NULL;
  unsigned long v = strtoul(s, &end, 10);
  if (end == s || *end != 0 || *s == '-') return false;
  out = (uint32_t)v;
  return true;
}

inline bool radio2ParseParams(const char* s, float& freq, float& bw, uint8_t& sf, uint8_t& cr) {
  char tmp[48];
  if (strlen(s) >= sizeof(tmp)) return false;
  strcpy(tmp, s);
  char* parts[4];
  int n = 0;
  char* p = tmp;
  for (;;) {
    if (n == 4) return false;   // more than 4 parts
    parts[n++] = p;
    char* c = strchr(p, ',');
    if (c == NULL) break;
    *c = 0;
    p = c + 1;
  }
  if (n != 4) return false;
  float f = strtof(parts[0], NULL);
  float b = strtof(parts[1], NULL);
  uint32_t s_, c_;
  if (!radio2ParseUint(parts[2], s_) || !radio2ParseUint(parts[3], c_)) return false;
  if (!(f >= 150.0f && f <= 2500.0f && b >= 7.0f && b <= 500.0f && s_ >= 5 && s_ <= 12 && c_ >= 5 && c_ <= 8)) {
    return false;
  }
  freq = f; bw = b; sf = (uint8_t)s_; cr = (uint8_t)c_;
  return true;
}

// Handles 'radio2', 'radio2 on|off' and the setting commands. 'args' is
// everything after "radio2" (leading spaces allowed). Returns one of the
// RADIO2_CMD_* codes; for RADIO2_CMD_UNHANDLED reply is left untouched.
inline int radio2HandleConfigCommand(Radio2Prefs& p, const char* args, char* reply) {
  while (*args == ' ') args++;
  if (*args == 0) {
    radio2FormatConfig(p, reply);
    return RADIO2_CMD_OK;
  }

  char cmd[64];
  if (strlen(args) >= sizeof(cmd)) { strcpy(reply, "Err - too long"); return RADIO2_CMD_OK; }
  strcpy(cmd, args);
  // trim trailing spaces
  for (int i = (int)strlen(cmd) - 1; i >= 0 && cmd[i] == ' '; i--) cmd[i] = 0;

  char* val = strchr(cmd, ' ');
  if (val) {
    *val++ = 0;
    while (*val == ' ') val++;
  } else {
    val = cmd + strlen(cmd);   // empty
  }

  uint32_t n;
  if (strcmp(cmd, "on") == 0 && *val == 0) {
    if (!p.hasParams()) { strcpy(reply, "Err - set 'radio2 params' first"); return RADIO2_CMD_OK; }
    p.enabled = 1;
    strcpy(reply, "OK - radio2 on");
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "off") == 0 && *val == 0) {
    p.enabled = 0;
    strcpy(reply, "OK - radio2 off");
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "params") == 0) {
    float f, b; uint8_t s, c;
    if (!radio2ParseParams(val, f, b, s, c)) {
      strcpy(reply, "Err - usage: radio2 params <freq>,<bw>,<sf>,<cr>");
      return RADIO2_CMD_OK;
    }
    p.freq = f; p.bw = b; p.sf = s; p.cr = c;
    strcpy(reply, "OK");
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "period") == 0) {
    if (!radio2ParseUint(val, n) || n < RADIO2_PERIOD_MIN_S || n > RADIO2_PERIOD_MAX_S) {
      sprintf(reply, "Err - period %d..%d s", RADIO2_PERIOD_MIN_S, RADIO2_PERIOD_MAX_S);
      return RADIO2_CMD_OK;
    }
    p.period_s = (uint16_t)n;
    strcpy(reply, "OK");
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "window") == 0) {
    if (!radio2ParseUint(val, n) || n < RADIO2_WINDOW_MIN_MS || n > RADIO2_WINDOW_MAX_MS) {
      sprintf(reply, "Err - window %d..%d ms", RADIO2_WINDOW_MIN_MS, RADIO2_WINDOW_MAX_MS);
      return RADIO2_CMD_OK;
    }
    p.window_ms = (uint16_t)n;
    if (n > (uint32_t)p.period_s * 1000UL / 4) {
      sprintf(reply, "OK - capped to %lu ms (1/4 of period)", (unsigned long)p.effectiveWindowMs());
    } else {
      strcpy(reply, "OK");
    }
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "wait") == 0) {
    if (!radio2ParseUint(val, n) || n > RADIO2_WAIT_MAX_MS) {
      sprintf(reply, "Err - wait 0..%d ms", RADIO2_WAIT_MAX_MS);
      return RADIO2_CMD_OK;
    }
    p.wait_ms = (uint16_t)n;
    strcpy(reply, "OK");
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "ttl") == 0) {
    if (!radio2ParseUint(val, n) || n > RADIO2_TTL_MAX_S) {
      sprintf(reply, "Err - ttl 0..%d s (0 = 2 x period)", RADIO2_TTL_MAX_S);
      return RADIO2_CMD_OK;
    }
    p.ttl_s = (uint16_t)n;
    strcpy(reply, "OK");
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "tx") == 0) {
    uint8_t b;
    if (!radio2ParseOnOff(val, b)) { strcpy(reply, "Err - usage: radio2 tx on|off"); return RADIO2_CMD_OK; }
    p.tx = b;
    strcpy(reply, "OK");
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "cross") == 0) {
    uint8_t c;
    if (strcmp(val, "none") == 0) c = RADIO2_CROSS_NONE;
    else if (strcmp(val, "adverts") == 0) c = RADIO2_CROSS_ADVERTS;
    else if (strcmp(val, "channels") == 0) c = RADIO2_CROSS_CHANNELS;
    else if (strcmp(val, "all") == 0) c = RADIO2_CROSS_ALL;
    else { strcpy(reply, "Err - usage: radio2 cross none|adverts|channels|all"); return RADIO2_CMD_OK; }
    p.cross = c;
    strcpy(reply, "OK");
    return RADIO2_CMD_CHANGED;
  }
  if (strcmp(cmd, "dir") == 0) {
    uint8_t d;
    if (strcmp(val, "in") == 0) d = RADIO2_DIR_IN;
    else if (strcmp(val, "out") == 0) d = RADIO2_DIR_OUT;
    else if (strcmp(val, "both") == 0) d = RADIO2_DIR_BOTH;
    else { strcpy(reply, "Err - usage: radio2 dir in|out|both"); return RADIO2_CMD_OK; }
    p.dir = d;
    strcpy(reply, "OK");
    return RADIO2_CMD_CHANGED;
  }
  return RADIO2_CMD_UNHANDLED;
}
