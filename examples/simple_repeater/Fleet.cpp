#include "Fleet.h"

#include <stdio.h>
#include <stdlib.h>

namespace fleet {

static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool copyText(char* dest, const uint8_t* src, size_t len, bool allow_newline) {
  for (size_t i = 0; i < len; i++) {
    uint8_t c = src[i];
    if (c == '\n' && allow_newline) { dest[i] = (char)c; continue; }
    if (c < 0x20 || c > 0x7E) return false;
    dest[i] = (char)c;
  }
  dest[len] = 0;
  return true;
}

bool parseJob(const uint8_t* blob, size_t len, FleetJob& job) {
  if (blob == nullptr || len < FLEET_HDR_LEN + FLEET_SIG_LEN + 1 || len > FLEET_MAX_BLOB) return false;
  if (blob[0] != FLEET_VERSION) return false;
  job.ver = blob[0];
  job.flags = blob[1];
  if ((job.flags & FLEET_F_ACK_MASK) > FLEET_ACK_ALL) return false;
  memcpy(job.key_id, &blob[2], FLEET_KEY_ID_LEN);
  job.counter = rd32(&blob[6]);
  job.expires = rd32(&blob[10]);
  job.run_at = rd32(&blob[14]);
  if (job.counter == 0) return false;

  size_t tlen = blob[18];
  size_t body_len = len - FLEET_SIG_LEN;
  if (FLEET_HDR_LEN + tlen >= body_len) return false;   // need at least one script byte
  size_t slen = body_len - FLEET_HDR_LEN - tlen;
  if (tlen == 0 || tlen > FLEET_TEXT_MAX || slen > FLEET_TEXT_MAX) return false;

  if (!copyText(job.target, &blob[FLEET_HDR_LEN], tlen, false)) return false;
  if (!copyText(job.script, &blob[FLEET_HDR_LEN + tlen], slen, true)) return false;
  job.sig = &blob[body_len];
  job.body_len = body_len;
  return true;
}

size_t buildSignedMessage(uint8_t* out, size_t out_max, const uint8_t* chan_id, const uint8_t* blob, size_t body_len) {
  size_t n = FLEET_DOMAIN_LEN + FLEET_CHAN_ID_LEN + body_len;
  if (n > out_max) return 0;
  memcpy(out, FLEET_DOMAIN, FLEET_DOMAIN_LEN);
  memcpy(&out[FLEET_DOMAIN_LEN], chan_id, FLEET_CHAN_ID_LEN);
  memcpy(&out[FLEET_DOMAIN_LEN + FLEET_CHAN_ID_LEN], blob, body_len);
  return n;
}

static bool isTagChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

bool tagsValid(const char* tags) {
  size_t len = strlen(tags);
  if (len > FLEET_TAGS_MAX) return false;
  if (len == 0) return true;
  int count = 0;
  size_t run = 0;
  for (size_t i = 0; i <= len; i++) {
    char c = tags[i];
    if (c == ',' || c == 0) {
      if (run == 0) return false;   // empty tag
      count++;
      run = 0;
    } else if (isTagChar(c)) {
      run++;
    } else {
      return false;
    }
  }
  return count <= FLEET_MAX_TAGS;
}

bool hasTag(const char* tags, const char* tag, size_t tag_len) {
  if (tag_len == 0) return false;
  const char* p = tags;
  while (*p) {
    const char* e = strchr(p, ',');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    if (n == tag_len && memcmp(p, tag, n) == 0) return true;
    if (!e) break;
    p = e + 1;
  }
  return false;
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static bool pubPrefixMatches(const char* hex, size_t hex_len, const uint8_t* pub, size_t pub_len) {
  if (hex_len < 4 || (hex_len & 1) || hex_len / 2 > pub_len) return false;
  for (size_t i = 0; i < hex_len / 2; i++) {
    int hi = hexVal(hex[2 * i]), lo = hexVal(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    if (pub[i] != (uint8_t)((hi << 4) | lo)) return false;
  }
  return true;
}

bool targetMatches(const char* selector, const char* tags, const uint8_t* pub_key, size_t pub_len) {
  bool has_positive = false, positive_hit = false, any_term = false;
  const char* p = selector;
  while (*p) {
    while (*p == ' ') p++;
    if (!*p) break;
    const char* s = p;
    while (*p && *p != ' ') p++;
    size_t n = p - s;
    any_term = true;

    if (n == 1 && s[0] == '*') {
      has_positive = positive_hit = true;
    } else if (s[0] == '!') {
      if (hasTag(tags, s + 1, n - 1)) return false;
    } else if (s[0] == '+') {
      if (!hasTag(tags, s + 1, n - 1)) return false;
    } else if (s[0] == '@') {
      has_positive = true;
      if (pubPrefixMatches(s + 1, n - 1, pub_key, pub_len)) positive_hit = true;
    } else {
      has_positive = true;
      if (hasTag(tags, s, n)) positive_hit = true;
    }
  }
  if (!any_term) return false;
  return has_positive ? positive_hit : true;
}

int splitScript(char* script, char* cmds[], int max) {
  int n = 0;
  char* p = script;
  while (true) {
    char* s = p;
    while (*p && *p != ';' && *p != '\n') p++;
    bool end = (*p == 0);
    *p = 0;
    while (*s == ' ') s++;
    char* e = s + strlen(s);
    while (e > s && e[-1] == ' ') *--e = 0;
    if (*s) {
      if (n >= max) return -1;
      cmds[n++] = s;
    }
    if (end) break;
    p++;
  }
  return n == 0 ? -1 : n;
}

// `cmd` equals `word`, or starts with `word` followed by a space
static bool is(const char* cmd, const char* word) {
  size_t n = strlen(word);
  return strncmp(cmd, word, n) == 0 && (cmd[n] == 0 || cmd[n] == ' ');
}

static bool startsWith(const char* cmd, const char* prefix) {
  return strncmp(cmd, prefix, strlen(prefix)) == 0;
}

uint8_t commandLevel(const char* cmd) {
  while (*cmd == ' ') cmd++;
  if (*cmd == 0) return FLEET_LVL_NEVER;
  if (strchr(cmd, '|') != nullptr) return FLEET_LVL_NEVER;   // no "xx|" CLI prefixes

  // never over the air
  static const char* const never[] = {
    "password", "erase", "region load", "log erase", "set guest.password", "set ro.password",
    "set prv.key", "get prv.key", "get guest.password", "get ro.password", "set bridge.secret",
    "get bridge.secret", "fleet channel", "fleet maxlevel", "fleet on",
  };
  for (auto w : never) if (is(cmd, w)) return FLEET_LVL_NEVER;

  if (is(cmd, "fleet key set") || is(cmd, "fleet key del") || is(cmd, "fleet off")) return FLEET_LVL_KEYS;
  if (is(cmd, "fleet tags") || is(cmd, "fleet ack.spread")) return FLEET_LVL_CONFIG;
  if (strcmp(cmd, "fleet") == 0 || strcmp(cmd, "fleet status") == 0 || strcmp(cmd, "fleet stats") == 0
      || strcmp(cmd, "fleet key") == 0) return FLEET_LVL_READ;
  if (is(cmd, "fleet")) return FLEET_LVL_NEVER;   // any other fleet sub-command

  static const char* const admin[] = {
    "reboot", "clkreboot", "shutdown", "poweroff", "start ota", "tempradio", "time", "clock sync",
    "setperm", "set freq", "set radio", "set tx", "set af", "set extra.sf", "set allow.read.only",
  };
  for (auto w : admin) if (is(cmd, w)) return FLEET_LVL_ADMIN;
  if (startsWith(cmd, "set bridge.")) return FLEET_LVL_ADMIN;

  static const char* const read_exact[] = {
    "ver", "board", "clock", "neighbors", "stats-core", "stats-radio", "stats-packets", "power",
    "powersaving", "sensor list", "region", "filter", "filter help", "filter types",
  };
  for (auto w : read_exact) if (strcmp(cmd, w) == 0) return FLEET_LVL_READ;
  if (is(cmd, "get") || is(cmd, "sensor get") || is(cmd, "filter stats") || is(cmd, "filter list"))
    return FLEET_LVL_READ;

  static const char* const config[] = {
    "set", "filter", "advert", "advert.zerohop", "region", "clear stats", "log start", "log stop",
    "neighbor.remove", "discover.neighbors", "sensor set", "powersaving on", "powersaving off", "gps",
  };
  for (auto w : config) if (is(cmd, w)) return FLEET_LVL_CONFIG;

  return FLEET_LVL_ADMIN;   // unknown: fail closed
}

bool isTerminalCommand(const char* cmd) {
  while (*cmd == ' ') cmd++;
  return is(cmd, "reboot") || is(cmd, "clkreboot") || is(cmd, "shutdown") || is(cmd, "poweroff")
      || is(cmd, "start ota");
}

static const char* const LEVEL_NAMES[] = { "read", "config", "admin", "keys", "never" };

const char* levelName(uint8_t level) {
  return level <= FLEET_LVL_NEVER ? LEVEL_NAMES[level] : "?";
}

bool parseLevel(const char* s, uint8_t& level) {
  for (uint8_t i = 0; i <= FLEET_LVL_KEYS; i++) {
    if (strcmp(s, LEVEL_NAMES[i]) == 0) { level = i; return true; }
  }
  return false;
}

bool isErrorReply(const char* reply) {
  return startsWith(reply, "Err") || startsWith(reply, "ERR") || startsWith(reply, "err")
      || startsWith(reply, "Unknown") || startsWith(reply, "unknown") || startsWith(reply, "Invalid")
      || startsWith(reply, "invalid");
}

bool clockPlausible(uint32_t now) { return now >= FLEET_CLOCK_MIN; }

void toHex(char* dest, const uint8_t* src, size_t len) {
  static const char* digits = "0123456789abcdef";
  for (size_t i = 0; i < len; i++) {
    *dest++ = digits[src[i] >> 4];
    *dest++ = digits[src[i] & 0x0F];
  }
  *dest = 0;
}

bool fromHex(uint8_t* dest, size_t len, const char* hex) {
  if (strlen(hex) != len * 2) return false;
  for (size_t i = 0; i < len; i++) {
    int hi = hexVal(hex[2 * i]), lo = hexVal(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    dest[i] = (uint8_t)((hi << 4) | lo);
  }
  return true;
}

static int b64Val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

bool fromBase64(uint8_t* dest, size_t len, const char* s) {
  size_t sl = strlen(s);
  while (sl > 0 && s[sl - 1] == '=') sl--;
  if (sl != (len * 4 + 2) / 3) return false;
  uint32_t acc = 0;
  int bits = 0;
  size_t out = 0;
  for (size_t i = 0; i < sl; i++) {
    int v = b64Val(s[i]);
    if (v < 0) return false;
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (out < len) dest[out++] = (uint8_t)(acc >> bits);
    }
  }
  return out == len && (acc & ((1u << bits) - 1)) == 0;   // no stray low bits
}

}  // namespace fleet

// ---------------------------------------------------------------------------

FleetReplay::Result FleetReplay::check(uint32_t counter, bool strict) const {
  if (counter > high) return OK;
  uint32_t age = high - counter;
  if (age >= 64) return STALE;
  if (bits & ((uint64_t)1 << age)) return DUP;
  return strict ? ORDER : OK;
}

void FleetReplay::mark(uint32_t counter) {
  if (counter > high) {
    uint32_t shift = counter - high;
    bits = (high == 0 || shift >= 64) ? 0 : (bits << shift);
    high = counter;
    bits |= 1;
  } else {
    uint32_t age = high - counter;
    if (age < 64) bits |= ((uint64_t)1 << age);
  }
}

// ---------------------------------------------------------------------------

static const char* const STATUS_NAMES[] = { "ok", "err", "deny", "stale", "expired", "noclock", "busy", "done" };

const char* Fleet::statusName(uint8_t st) { return st <= ST_DONE ? STATUS_NAMES[st] : "?"; }

void Fleet::reversePath(uint8_t* dest, const uint8_t* src, uint8_t path_len) {
  uint8_t sz = (path_len >> 6) + 1;
  uint8_t count = path_len & 63;
  for (uint8_t i = 0; i < count; i++) {
    memcpy(&dest[i * sz], &src[(count - 1 - i) * sz], sz);
  }
}

void Fleet::begin(FleetHost* host, const uint8_t* self_pub) {
  _host = host;
  memcpy(_self_pub, self_pub, FLEET_PUB_LEN);
  refreshChannel();
}

void Fleet::refreshChannel() {
  if (!_host || !_prefs.chan_set) return;
  bool is128 = true;
  for (int i = 16; i < 32; i++) if (_prefs.chan_secret[i]) { is128 = false; break; }
  size_t len = is128 ? 16 : 32;
  _host->fleetSha256(&_chan_hash, 1, _prefs.chan_secret, len);
  _host->fleetSha256(_chan_id, FLEET_CHAN_ID_LEN, _prefs.chan_secret, len);
}

int Fleet::findSlot(const uint8_t* key_id) const {
  for (int i = 0; i < FLEET_KEY_SLOTS; i++) {
    if (_prefs.slots[i].used && memcmp(_prefs.slots[i].pub, key_id, FLEET_KEY_ID_LEN) == 0) return i;
  }
  return -1;
}

uint8_t Fleet::effectiveLevel(int slot) const {
  uint8_t l = _prefs.slots[slot].level;
  return l < _prefs.max_level ? l : _prefs.max_level;
}

void Fleet::noteLast(const FleetJob& job, Status st, uint32_t now_ms) {
  memcpy(_last_key_id, job.key_id, FLEET_KEY_ID_LEN);
  _last_counter = job.counter;
  _last_status = st;
  _last_ms = now_ms;
  _have_last = true;
}

void Fleet::queueAck(uint32_t counter, Status st, const char* reply, const uint8_t* signer,
                     const uint8_t* path, uint8_t path_len, uint32_t now_ms) {
  if (_ack_pending) { _stats.ack_suppressed++; return; }   // one ack in flight at a time

  // line without the tag: "#<counter> <status> <pk6>[ <reply>]"
  char pk[7];
  fleet::toHex(pk, _self_pub, 3);
  char head[40];
  int hl = snprintf(head, sizeof(head), "#%lu %s %s", (unsigned long)counter, statusName(st), pk);

  char body[FLEET_ACK_MAX + 1];
  size_t room = FLEET_ACK_MAX - hl - 1 - (FLEET_ACK_TAG_LEN * 2) - 1;   // " <tag8> "
  size_t bl = 0;
  if (reply) {
    for (const char* r = reply; *r && bl < room; r++) {
      char c = *r;
      body[bl++] = (c == '\n' || c == '\r') ? ' ' : ((c < 0x20 || c > 0x7E) ? '?' : c);
    }
  }
  while (bl > 0 && body[bl - 1] == ' ') bl--;
  body[bl] = 0;

  // tag over DOMAIN || head [|| ' ' || body]
  uint8_t msg[FLEET_ACK_DOMAIN_LEN + FLEET_ACK_MAX + 2];
  size_t ml = 0;
  memcpy(msg, FLEET_ACK_DOMAIN, FLEET_ACK_DOMAIN_LEN); ml += FLEET_ACK_DOMAIN_LEN;
  memcpy(&msg[ml], head, hl); ml += hl;
  if (bl) { msg[ml++] = ' '; memcpy(&msg[ml], body, bl); ml += bl; }
  uint8_t tag[FLEET_ACK_TAG_LEN];
  _host->fleetAckTag(signer, msg, ml, tag);
  char tag_hex[FLEET_ACK_TAG_LEN * 2 + 1];
  fleet::toHex(tag_hex, tag, FLEET_ACK_TAG_LEN);

  if (bl) snprintf(_ack_line, sizeof(_ack_line), "%s %s %s", head, tag_hex, body);
  else snprintf(_ack_line, sizeof(_ack_line), "%s %s", head, tag_hex);

  memcpy(_ack_path, path, sizeof(_ack_path));
  _ack_path_len = path_len;
  uint32_t hops = path_len & 63;
  uint32_t spread_ms = (uint32_t)_prefs.ack_spread * 1000;
  _ack_due_ms = now_ms + (spread_ms ? _host->fleetRandom(spread_ms) : 0) + hops * FLEET_ACK_PER_HOP_MS;
  _ack_pending = true;
}

void Fleet::respond(const FleetJob& job, int slot, Status st, const uint8_t* path, uint8_t path_len, uint32_t now_ms) {
  noteLast(job, st, now_ms);
  uint8_t mode = job.flags & FLEET_F_ACK_MASK;
  bool want = (st == ST_DONE) ? (job.flags & FLEET_F_ACK_DONE) != 0
            : (mode == FLEET_ACK_ALL || (mode == FLEET_ACK_ERRORS && st != ST_OK));
  if (!want) return;
  uint8_t rev[64];
  reversePath(rev, path, path_len);
  queueAck(job.counter, st, nullptr, _prefs.slots[slot].pub, rev, path_len, now_ms);
}

void Fleet::onJob(const uint8_t* blob, size_t len, const uint8_t* path, uint8_t path_len, uint32_t now, uint32_t now_ms) {
  if (!isEnabled() || !_host) return;
  _stats.rx++;

  static FleetJob job;   // ~200 bytes: keep it off the stack
  if (!fleet::parseJob(blob, len, job)) { _stats.bad++; return; }
  int slot = findSlot(job.key_id);
  if (slot < 0) { _stats.bad++; return; }
  if (!fleet::targetMatches(job.target, _prefs.tags, _self_pub, FLEET_PUB_LEN)) { _stats.untargeted++; return; }

  bool strict = (job.flags & FLEET_F_STRICT) != 0;
  FleetReplay::Result rr = _replay[slot].check(job.counter, strict);
  bool in_queue = (_active.used && _active.slot == slot && _active.counter == job.counter)
               || (_sched.used && _sched.slot == slot && _sched.counter == job.counter);
  if (rr == FleetReplay::STALE) { _stats.stale++; return; }
  if (in_queue) { _stats.dup++; return; }
  if (rr == FleetReplay::DUP) {
    _stats.dup++;
    if (!(job.flags & FLEET_F_ACK_DONE)) return;   // nothing to say: don't even verify
  }

  if (!_verify_rate.allow(now_ms, 60000UL)) { _stats.rl_verify++; return; }
  static uint8_t msg[FLEET_DOMAIN_LEN + FLEET_CHAN_ID_LEN + FLEET_MAX_BLOB];
  size_t ml = fleet::buildSignedMessage(msg, sizeof(msg), _chan_id, blob, job.body_len);
  if (ml == 0 || !_host->fleetVerify(_prefs.slots[slot].pub, job.sig, msg, ml)) { _stats.bad_sig++; return; }

  if (path_len != 0 && (path_len & 63) * ((path_len >> 6) + 1) > 64) { _stats.bad++; return; }

  if (rr == FleetReplay::DUP) { respond(job, slot, ST_DONE, path, path_len, now_ms); return; }
  if (rr == FleetReplay::ORDER) { _stats.stale++; respond(job, slot, ST_STALE, path, path_len, now_ms); return; }

  bool clock_ok = fleet::clockPlausible(now);
  if (job.expires && clock_ok && now > job.expires) {
    _stats.expired++; respond(job, slot, ST_EXPIRED, path, path_len, now_ms); return;
  }

  // classify every command before anything runs
  char tmp[FLEET_TEXT_MAX + 1];
  strcpy(tmp, job.script);
  char* cmds[FLEET_MAX_CMDS];
  int n = fleet::splitScript(tmp, cmds, FLEET_MAX_CMDS);
  uint8_t allowed = effectiveLevel(slot);
  bool deny = (n < 0);
  for (int i = 0; !deny && i < n; i++) {
    if (fleet::commandLevel(cmds[i]) > allowed) deny = true;
    if (fleet::isTerminalCommand(cmds[i]) && i != n - 1) deny = true;
  }
  if (deny) { _stats.denied++; respond(job, slot, ST_DENY, path, path_len, now_ms); return; }

  if (job.run_at) {
    if (!clock_ok) { respond(job, slot, ST_NOCLOCK, path, path_len, now_ms); return; }
    if (job.run_at > now + FLEET_SCHED_MAX_SECS) { _stats.denied++; respond(job, slot, ST_DENY, path, path_len, now_ms); return; }
  }
  bool scheduled = job.run_at && job.run_at > now;
  Job& dest = scheduled ? _sched : _active;
  if (dest.used) {
    _stats.busy++; respond(job, slot, ST_BUSY, path, path_len, now_ms); return;
  }
  if (!_exec_rate.allow(now_ms, 3600000UL)) { _stats.rl_exec++; return; }

  dest.used = true;
  dest.slot = (uint8_t)slot;
  dest.flags = job.flags;
  dest.counter = job.counter;
  dest.run_at = job.run_at;
  memcpy(dest.signer, _prefs.slots[slot].pub, FLEET_PUB_LEN);
  strcpy(dest.script, job.script);
  reversePath(dest.path, path, path_len);
  dest.path_len = path_len;
  noteLast(job, ST_OK, now_ms);
  if (!scheduled) startActive(now_ms);
}

void Fleet::startActive(uint32_t now_ms) {
  _ncmds = fleet::splitScript(_active.script, _cmds, FLEET_MAX_CMDS);
  if (_ncmds < 0) _ncmds = 0;
  _cmd_idx = 0;
  _active_err = false;
  _active_started = true;
  _finalised = false;
  _terminal_after_ms = 0;
  _first_reply[0] = 0;
}

void Fleet::finishActive(uint32_t now_ms) {
  if (_finalised) return;
  _finalised = true;
  _replay[_active.slot].mark(_active.counter);
  _host->fleetSaveReplay();
  _stats.run++;
  if (_active_err) _stats.failed++;
  Status st = _active_err ? ST_ERR : ST_OK;
  _last_status = st;
  uint8_t mode = _active.flags & FLEET_F_ACK_MASK;
  if (mode == FLEET_ACK_ALL || (mode == FLEET_ACK_ERRORS && _active_err)) {
    queueAck(_active.counter, st, _first_reply, _active.signer, _active.path, _active.path_len, now_ms);
  }
}

void Fleet::loop(uint32_t now, uint32_t now_ms) {
  if (!_host) return;

  if (_ack_pending && (int32_t)(now_ms - _ack_due_ms) >= 0) {
    _ack_pending = false;
    if (_host->fleetAckAllowed()) {
      _host->fleetSendAck(_ack_line, _ack_path, _ack_path_len);
      _stats.acks++;
    } else {
      _stats.ack_suppressed++;
    }
    if (_terminal_after_ms == 0 && _active.used && _finalised) _terminal_after_ms = now_ms + FLEET_TERMINAL_WAIT_MS;
  }

  if (!_active.used && _sched.used && now >= _sched.run_at) {
    _active = _sched;
    _sched.used = false;
    startActive(now_ms);
  }

  if (!_active.used) return;

  if (_cmd_idx < _ncmds) {
    char* cmd = _cmds[_cmd_idx];
    bool last = (_cmd_idx == _ncmds - 1);
    if (last && fleet::isTerminalCommand(cmd)) {
      // record + ack first; run once the ack has gone out (or there is none)
      finishActive(now_ms);
      if (_ack_pending) return;
      if (_terminal_after_ms == 0) _terminal_after_ms = now_ms + FLEET_TERMINAL_WAIT_MS;
      if ((int32_t)(now_ms - _terminal_after_ms) < 0) return;
      _cmd_idx++;
      _active.used = false;   // the command may not return (reboot)
      char reply[FLEET_REPLY_SIZE];
      reply[0] = 0;
      _host->fleetExec(cmd, reply);
      return;
    }
    char reply[FLEET_REPLY_SIZE];
    reply[0] = 0;
    char buf[FLEET_TEXT_MAX + 1];
    strcpy(buf, cmd);   // handlers may modify the command text
    _host->fleetExec(buf, reply);
    reply[FLEET_REPLY_SIZE - 1] = 0;
    if (_cmd_idx == 0) strcpy(_first_reply, reply);
    if (fleet::isErrorReply(reply)) {
      _active_err = true;
      if (_cmd_idx != 0) strcpy(_first_reply, reply);   // report the failing command
    }
    _cmd_idx++;
    return;
  }

  finishActive(now_ms);
  _active.used = false;
}

// ---------------------------------------------------------------------------

void Fleet::handleCommand(char* command, char* reply) {
  char* arg = command + 5;   // after "fleet"
  while (*arg == ' ') arg++;

  if (*arg == 0 || strcmp(arg, "status") == 0) {
    char kid[9] = "-";
    int n = snprintf(reply, FLEET_REPLY_SIZE, "fleet %s ch:%s keys:%d tags:%s max:%s",
                     _prefs.enabled ? "on" : "off", _prefs.chan_set ? "set" : "none",
                     (int)_prefs.slots[0].used + (int)_prefs.slots[1].used,
                     _prefs.tags[0] ? _prefs.tags : "-", fleet::levelName(_prefs.max_level));
    if (_have_last && n > 0 && n < FLEET_REPLY_SIZE) {
      fleet::toHex(kid, _last_key_id, FLEET_KEY_ID_LEN);
      snprintf(reply + n, FLEET_REPLY_SIZE - n, " last:%s:%lu %s", kid, (unsigned long)_last_counter,
               statusName(_last_status));
    }
  } else if (strcmp(arg, "stats") == 0) {
    const FleetStats& s = _stats;
    snprintf(reply, FLEET_REPLY_SIZE,
             "rx:%lu bad:%lu nt:%lu dup:%lu st:%lu sig:%lu dn:%lu ex:%lu rv:%lu re:%lu by:%lu run:%lu fail:%lu ack:%lu sup:%lu",
             (unsigned long)s.rx, (unsigned long)s.bad, (unsigned long)s.untargeted, (unsigned long)s.dup,
             (unsigned long)s.stale, (unsigned long)s.bad_sig, (unsigned long)s.denied, (unsigned long)s.expired,
             (unsigned long)s.rl_verify, (unsigned long)s.rl_exec, (unsigned long)s.busy, (unsigned long)s.run,
             (unsigned long)s.failed, (unsigned long)s.acks, (unsigned long)s.ack_suppressed);
  } else if (strcmp(arg, "on") == 0) {
    if (!_prefs.chan_set) { strcpy(reply, "Error: set fleet channel first"); return; }
    _prefs.enabled = 1;
    _host->fleetSavePrefs();
    strcpy(reply, "OK - fleet on");
  } else if (strcmp(arg, "off") == 0) {
    _prefs.enabled = 0;
    _active.used = _sched.used = false;
    _ack_pending = false;
    _host->fleetSavePrefs();
    strcpy(reply, "OK - fleet off");
  } else if (memcmp(arg, "channel ", 8) == 0) {
    const char* v = arg + 8;
    uint8_t secret[32];
    memset(secret, 0, sizeof(secret));
    if (v[0] == '#') {
      if (strlen(v) < 2) { strcpy(reply, "Error: bad channel"); return; }
      _host->fleetSha256(secret, 16, (const uint8_t*)v, strlen(v));
    } else if (!fleet::fromHex(secret, 16, v) && !fleet::fromHex(secret, 32, v)) {
      strcpy(reply, "Error: need 32/64 hex chars or #name");
      return;
    }
    memcpy(_prefs.chan_secret, secret, sizeof(secret));
    _prefs.chan_set = 1;
    refreshChannel();
    _host->fleetSavePrefs();
    sprintf(reply, "OK - fleet channel hash %02x", (unsigned)_chan_hash);
  } else if (strcmp(arg, "key") == 0) {
    int n = 0;
    for (int i = 0; i < FLEET_KEY_SLOTS; i++) {
      if (_prefs.slots[i].used) {
        char kid[9];
        fleet::toHex(kid, _prefs.slots[i].pub, FLEET_KEY_ID_LEN);
        n += snprintf(reply + n, FLEET_REPLY_SIZE - n, "%s%d:%s %s", i ? " " : "", i, kid,
                      fleet::levelName(_prefs.slots[i].level));
      } else {
        n += snprintf(reply + n, FLEET_REPLY_SIZE - n, "%s%d:-", i ? " " : "", i);
      }
    }
  } else if (memcmp(arg, "key set ", 8) == 0) {
    // key set <slot> <pubhex> <level>
    char* p = arg + 8;
    char* parts[3];
    int n = 0;
    while (*p && n < 3) {
      while (*p == ' ') p++;
      if (!*p) break;
      parts[n++] = p;
      while (*p && *p != ' ') p++;
      if (*p) *p++ = 0;
    }
    uint8_t level;
    uint8_t pub[FLEET_PUB_LEN];
    if (n != 3 || (strcmp(parts[0], "0") != 0 && strcmp(parts[0], "1") != 0)
        || !(fleet::fromHex(pub, FLEET_PUB_LEN, parts[1]) || fleet::fromBase64(pub, FLEET_PUB_LEN, parts[1])) || !fleet::parseLevel(parts[2], level)) {
      strcpy(reply, "Error: fleet key set <0|1> <pubkey hex|base64> <read|config|admin|keys>");
      return;
    }
    int slot = parts[0][0] - '0';
    bool same = _prefs.slots[slot].used && memcmp(_prefs.slots[slot].pub, pub, FLEET_PUB_LEN) == 0;
    memcpy(_prefs.slots[slot].pub, pub, FLEET_PUB_LEN);
    _prefs.slots[slot].level = level;
    _prefs.slots[slot].used = 1;
    if (!same) { _replay[slot].reset(); _host->fleetSaveReplay(); }
    _host->fleetSavePrefs();
    sprintf(reply, "OK - key %d set", slot);
  } else if (memcmp(arg, "key del ", 8) == 0) {
    const char* s = arg + 8;
    if (strcmp(s, "0") != 0 && strcmp(s, "1") != 0) { strcpy(reply, "Error: fleet key del <0|1>"); return; }
    int slot = s[0] - '0';
    memset(_prefs.slots[slot].pub, 0, FLEET_PUB_LEN);
    _prefs.slots[slot].used = 0;
    _prefs.slots[slot].level = FLEET_LVL_READ;
    _replay[slot].reset();
    _host->fleetSaveReplay();
    _host->fleetSavePrefs();
    sprintf(reply, "OK - key %d deleted", slot);
  } else if (strcmp(arg, "tags") == 0) {
    sprintf(reply, "tags: %s", _prefs.tags[0] ? _prefs.tags : "-");
  } else if (memcmp(arg, "tags ", 5) == 0) {
    const char* v = arg + 5;
    if (strcmp(v, "-") == 0) v = "";
    if (!fleet::tagsValid(v)) { strcpy(reply, "Error: tags a-z 0-9 . _ - comma separated, max 8 / 48 chars"); return; }
    strcpy(_prefs.tags, v);
    _host->fleetSavePrefs();
    strcpy(reply, "OK");
  } else if (memcmp(arg, "maxlevel ", 9) == 0) {
    uint8_t level;
    if (!fleet::parseLevel(arg + 9, level)) { strcpy(reply, "Error: read|config|admin|keys"); return; }
    _prefs.max_level = level;
    _host->fleetSavePrefs();
    strcpy(reply, "OK");
  } else if (memcmp(arg, "ack.spread ", 11) == 0) {
    int v = atoi(arg + 11);
    if (v < 0 || v > 600) { strcpy(reply, "Error: 0-600 seconds"); return; }
    _prefs.ack_spread = (uint16_t)v;
    _host->fleetSavePrefs();
    strcpy(reply, "OK");
  } else {
    strcpy(reply, "Error: fleet [status|stats|on|off|channel|key|tags|maxlevel|ack.spread]");
  }
}
