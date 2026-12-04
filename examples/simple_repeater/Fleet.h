#pragma once

// Fleet jobs: signed CLI scripts sent to many repeaters at once over a fleet
// channel. See docs/dmc_fleet_design.md (design) and docs/fleet_reference.md
// (usage). Everything here is radio-free logic behind FleetHost, so it can be
// unit tested natively; MyMesh supplies crypto, CLI execution and transmit.

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include <helpers/ConfigSerializer.h>

#define FLEET_DATA_TYPE      0xFFD0   // GRP_DATA data_type (dev range)
#define FLEET_VERSION        1
#define FLEET_SIG_LEN        64
#define FLEET_PUB_LEN        32
#define FLEET_KEY_ID_LEN     4
#define FLEET_HDR_LEN        19
#define FLEET_MAX_BLOB       165      // MAX_GROUP_DATA_LENGTH
#define FLEET_TEXT_MAX       (FLEET_MAX_BLOB - FLEET_HDR_LEN - FLEET_SIG_LEN)   // 82: target + script
#define FLEET_KEY_SLOTS      2
#define FLEET_MAX_CMDS       8
#define FLEET_TAGS_MAX       48       // chars, excluding the terminator
#define FLEET_MAX_TAGS       8
#define FLEET_CHAN_ID_LEN    8
#define FLEET_DOMAIN         "DMCFLEET1"
#define FLEET_DOMAIN_LEN     9
#define FLEET_ACK_DOMAIN     "DMCFACK1"
#define FLEET_ACK_DOMAIN_LEN 8
#define FLEET_ACK_MAX        120      // ack line, excluding the "name: " prefix
#define FLEET_ACK_TAG_LEN    4
#define FLEET_REPLY_SIZE     160      // CLI reply buffer size
#define FLEET_CLOCK_MIN      1735689600UL           // 2025-01-01: earlier = clock not set
#define FLEET_SCHED_MAX_SECS (7UL * 24 * 3600)      // run_at at most 7 days ahead
#define FLEET_VERIFY_PER_MIN 6
#define FLEET_EXEC_PER_HOUR  12
#define FLEET_ACK_SPREAD_DEF 30       // seconds
#define FLEET_ACK_PER_HOP_MS 2000
#define FLEET_TERMINAL_WAIT_MS 5000   // after the ack went out, before reboot & co.

#define FLEET_PREFS_FILE     "/fleet.json"
#define FLEET_REPLAY_FILE    "/fleet_rp"

// job flags
#define FLEET_F_ACK_MASK     0x03
#define FLEET_ACK_NONE       0
#define FLEET_ACK_ERRORS     1
#define FLEET_ACK_ALL        2
#define FLEET_F_ACK_DONE     0x04
#define FLEET_F_STRICT       0x08

enum FleetLevel : uint8_t {
  FLEET_LVL_READ = 0,
  FLEET_LVL_CONFIG = 1,
  FLEET_LVL_ADMIN = 2,
  FLEET_LVL_KEYS = 3,
  FLEET_LVL_NEVER = 4,
};

struct FleetJob {
  uint8_t ver;
  uint8_t flags;
  uint8_t key_id[FLEET_KEY_ID_LEN];
  uint32_t counter;
  uint32_t expires;
  uint32_t run_at;
  char target[FLEET_TEXT_MAX + 1];
  char script[FLEET_TEXT_MAX + 1];
  const uint8_t* sig;   // points into the parsed blob
  size_t body_len;      // bytes of the blob covered by the signature
};

namespace fleet {
  bool parseJob(const uint8_t* blob, size_t len, FleetJob& job);
  // DOMAIN || chan_id || blob[0..body_len). Returns length, 0 if out_max too small.
  size_t buildSignedMessage(uint8_t* out, size_t out_max, const uint8_t* chan_id, const uint8_t* blob, size_t body_len);
  bool tagsValid(const char* tags);
  bool hasTag(const char* tags, const char* tag, size_t tag_len);
  bool targetMatches(const char* selector, const char* tags, const uint8_t* pub_key, size_t pub_len);
  // Splits in place on ';' and '\n', trimming spaces. -1 if empty or more than max commands.
  int splitScript(char* script, char* cmds[], int max);
  uint8_t commandLevel(const char* cmd);
  bool isTerminalCommand(const char* cmd);   // reboot & co: must be last, run after the ack
  const char* levelName(uint8_t level);
  bool parseLevel(const char* s, uint8_t& level);
  bool isErrorReply(const char* reply);
  bool clockPlausible(uint32_t now);
  void toHex(char* dest, const uint8_t* src, size_t len);
  bool fromHex(uint8_t* dest, size_t len, const char* hex);   // exactly len bytes, nothing after
  bool fromBase64(uint8_t* dest, size_t len, const char* s);  // standard or URL alphabet, '=' optional
}

// Per-key "which counters have run" window: highest counter + the 63 below it.
struct FleetReplay {
  enum Result { OK, DUP, STALE, ORDER };
  uint32_t high = 0;
  uint64_t bits = 0;     // bit i = counter (high - i) has run

  Result check(uint32_t counter, bool strict) const;
  void mark(uint32_t counter);
  void reset() { high = 0; bits = 0; }
};

// At most N events per window (ring of the last N timestamps).
template <int N>
class FleetRate {
  uint32_t _t[N];
  int _count = 0;
  int _next = 0;
public:
  bool allow(uint32_t now_ms, uint32_t window_ms) {
    if (_count == N && (uint32_t)(now_ms - _t[_next]) < window_ms) return false;
    _t[_next] = now_ms;
    _next = (_next + 1) % N;
    if (_count < N) _count++;
    return true;
  }
  void reset() { _count = 0; _next = 0; }
};

struct FleetStats {
  uint32_t rx, bad, untargeted, dup, stale, bad_sig, denied, expired;
  uint32_t rl_verify, rl_exec, busy, run, failed, acks, ack_suppressed;
};

class FleetHost {
public:
  virtual bool fleetVerify(const uint8_t* pub, const uint8_t* sig, const uint8_t* msg, size_t len) = 0;
  virtual void fleetExec(char* cmd, char* reply) = 0;        // reply is FLEET_REPLY_SIZE
  virtual bool fleetAckAllowed() = 0;                         // false while duty / battery gated
  virtual void fleetSendAck(const char* line, const uint8_t* path, uint8_t path_len) = 0;
  virtual void fleetAckTag(const uint8_t* signer_pub, const uint8_t* msg, size_t len, uint8_t tag[FLEET_ACK_TAG_LEN]) = 0;
  virtual void fleetSha256(uint8_t* out, size_t out_len, const uint8_t* data, size_t len) = 0;
  virtual uint32_t fleetRandom(uint32_t max) = 0;             // 0 .. max-1
  virtual void fleetSavePrefs() = 0;
  virtual void fleetSaveReplay() = 0;
};

class FleetPrefs : public ConfigSerializer {
public:
  class Slot : public ConfigSerializer {
  protected:
    void structure() override {
      def("pub", pub, sizeof(pub));
      def("lvl", level);
      def("used", used);
    }
  public:
    uint8_t pub[FLEET_PUB_LEN];
    uint8_t level = FLEET_LVL_READ;
    uint8_t used = 0;
    Slot() { memset(pub, 0, sizeof(pub)); }
  };

  uint8_t enabled = 0;
  uint8_t chan_set = 0;
  uint8_t chan_secret[32];
  char tags[FLEET_TAGS_MAX + 1];
  uint8_t max_level = FLEET_LVL_CONFIG;
  uint16_t ack_spread = FLEET_ACK_SPREAD_DEF;
  Slot slots[FLEET_KEY_SLOTS];

  FleetPrefs() { memset(chan_secret, 0, sizeof(chan_secret)); tags[0] = 0; }

protected:
  void structure() override {
    def("on", enabled);
    def("chset", chan_set);
    def("chan", chan_secret, sizeof(chan_secret));
    def("tags", tags, sizeof(tags));
    def("maxlvl", max_level);
    def("spread", ack_spread);
    def("k0", slots[0]);
    def("k1", slots[1]);
  }
};

class FleetReplayPrefs : public ConfigSerializer {
  FleetReplay* _rp;
protected:
  void structure() override {
    def("h0", _rp[0].high);
    def("b0", &_rp[0].bits, sizeof(_rp[0].bits));
    def("h1", _rp[1].high);
    def("b1", &_rp[1].bits, sizeof(_rp[1].bits));
  }
public:
  FleetReplayPrefs(FleetReplay* rp) : _rp(rp) { }
};

class Fleet {
public:
  enum Status { ST_OK, ST_ERR, ST_DENY, ST_STALE, ST_EXPIRED, ST_NOCLOCK, ST_BUSY, ST_DONE };

private:
  struct Job {
    bool used = false;
    uint8_t slot;
    uint8_t flags;
    uint32_t counter;
    uint32_t run_at;
    uint8_t signer[FLEET_PUB_LEN];
    char script[FLEET_TEXT_MAX + 1];
    uint8_t path[64];
    uint8_t path_len;   // encoded (hash size + count), already reversed
  };

  FleetHost* _host = nullptr;
  uint8_t _self_pub[FLEET_PUB_LEN];
  FleetPrefs _prefs;
  FleetReplay _replay[FLEET_KEY_SLOTS];
  FleetStats _stats;
  FleetRate<FLEET_VERIFY_PER_MIN> _verify_rate;
  FleetRate<FLEET_EXEC_PER_HOUR> _exec_rate;
  uint8_t _chan_hash = 0;
  uint8_t _chan_id[FLEET_CHAN_ID_LEN];

  Job _active, _sched;
  char* _cmds[FLEET_MAX_CMDS];
  int _ncmds = 0, _cmd_idx = 0;
  bool _active_err = false;
  bool _active_started = false;
  bool _finalised = false;
  uint32_t _terminal_after_ms = 0;
  char _first_reply[FLEET_REPLY_SIZE];

  bool _ack_pending = false;
  uint32_t _ack_due_ms = 0;
  char _ack_line[FLEET_ACK_MAX + 1];
  uint8_t _ack_path[64];
  uint8_t _ack_path_len = 0;

  // last job seen (for `fleet status`)
  uint8_t _last_key_id[FLEET_KEY_ID_LEN];
  uint32_t _last_counter = 0;
  uint8_t _last_status = 0;
  uint32_t _last_ms = 0;
  bool _have_last = false;

  int findSlot(const uint8_t* key_id) const;
  uint8_t effectiveLevel(int slot) const;
  void noteLast(const FleetJob& job, Status st, uint32_t now_ms);
  void queueAck(const uint32_t counter, Status st, const char* reply, const uint8_t* signer,
                const uint8_t* path, uint8_t path_len, uint32_t now_ms);
  void respond(const FleetJob& job, int slot, Status st, const uint8_t* path, uint8_t path_len, uint32_t now_ms);
  void startActive(uint32_t now_ms);
  void finishActive(uint32_t now_ms);
  void refreshChannel();

public:
  static const char* statusName(uint8_t st);
  static void reversePath(uint8_t* dest, const uint8_t* src, uint8_t path_len);

  Fleet() { memset(_self_pub, 0, sizeof(_self_pub)); memset(&_stats, 0, sizeof(_stats)); memset(_chan_id, 0, sizeof(_chan_id)); }

  void begin(FleetHost* host, const uint8_t* self_pub);
  FleetPrefs& prefs() { return _prefs; }
  FleetReplay* replay() { return _replay; }
  const FleetStats& stats() const { return _stats; }
  void resetStats() { memset(&_stats, 0, sizeof(_stats)); }
  void onPrefsLoaded() { refreshChannel(); }

  bool isEnabled() const { return _prefs.enabled && _prefs.chan_set; }
  bool channelMatches(uint8_t hash) const { return isEnabled() && hash == _chan_hash; }
  const uint8_t* channelSecret() const { return _prefs.chan_secret; }
  uint8_t channelHash() const { return _chan_hash; }
  bool isBusy() const { return _active.used || _sched.used; }

  // A decoded GRP_DATA blob of type FLEET_DATA_TYPE. path/path_len as received (flood path).
  void onJob(const uint8_t* blob, size_t len, const uint8_t* path, uint8_t path_len, uint32_t now, uint32_t now_ms);
  void loop(uint32_t now, uint32_t now_ms);

  // `fleet ...` CLI (serial / admin login, and allowed parts from fleet jobs)
  void handleCommand(char* command, char* reply);
};
