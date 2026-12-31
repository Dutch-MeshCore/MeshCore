#pragma once

#include "Mesh.h"

#include <helpers/AdvertDataHelpers.h>
#include <helpers/ClientACL.h>
#include <helpers/TxtDataHelpers.h>

#include <new>
#include <type_traits>

#include "AdvertLimiter.h"
#include "AdvertTime.h"
#include "AirMeter.h"
#include "ChannelBudget.h"
#include "ChannelKey.h"
#include "FilterChecks.h"
#include "FilterFeatures.h"
#include "FilterStats.h"
#include "FlowGuard.h"
#include "FlowLimiter.h"
#include "ForgedHops.h"
#include "KeyRules.h"
#include "Limiter.h"
#include "MessageAge.h"
#include "MessageContent.h"
#include "PathBlock.h"
#include "PathLoop.h"
#include "RuleStore.h"
#include "SenderRules.h"

#define FILTER_PREFS_FILE    "/filter_prefs"
#define FILTER_SENDERS_FILE  "/filter_senders"   // RuleStore.h; only for a list /filter_prefs cannot hold
#define FILTER_TEXTS_FILE    "/filter_texts"

// Size of the `reply` buffer every CLI command writes into, both over serial
// (main.cpp) and over the mesh (MyMesh.cpp).
#define FILTER_REPLY_SIZE    160

// Channels `filter whitelist` can hold; the same as the block list.
#define FILTER_WHITELIST_COUNT 16

// Prefixes `filter path` can hold: the first FILTER_PATH_COUNT are stored where
// they always were in /filter_prefs, the rest in path_more at the end.
#define FILTER_PATH_REPEATER FILTER_PATH_SLOTS
#define FILTER_PATH_MORE (FILTER_PATH_REPEATER - FILTER_PATH_COUNT)

static const uint8_t PUBLIC_CHANNEL_SECRET[PUB_KEY_SIZE] = { 0x8B, 0x33, 0x87, 0xE9, 0xC5, 0xCD, 0xEA, 0x6A,
                                                             0xC9, 0xE5, 0xED, 0xBA, 0xA1, 0x15, 0xCD, 0x72,
                                                             0,    0,    0,    0,    0,    0,    0,    0,
                                                             0,    0,    0,    0,    0,    0,    0,    0 };
static const uint8_t PUBLIC_CHANNEL_HASH = 0x11;

struct FilterChannel {
  mesh::GroupChannel channel;
  char name[32];

  FilterChannel() {
    name[0] = '\0';
    memset(channel.hash, 0, sizeof(channel.hash));
    memset(channel.secret, 0, sizeof(channel.secret));
  }
};

struct FilterPrefs {
  uint8_t filter_enabled = false;
  PayloadPrefs payload_prefs[PAYLOAD_TYPE_COUNT] = {
    [PAYLOAD_TYPE_REQ] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
    [PAYLOAD_TYPE_RESPONSE] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
    [PAYLOAD_TYPE_TXT_MSG] = { .hops_max = 8, .rate_limit = 20, .rate_secs = 60 },
    [PAYLOAD_TYPE_ACK] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
    [PAYLOAD_TYPE_ADVERT] = { .hops_max = 8, .rate_limit = 10, .rate_secs = 60 },
    [PAYLOAD_TYPE_GRP_TXT] = { .hops_max = 32, .rate_limit = 20, .rate_secs = 60 },
    [PAYLOAD_TYPE_GRP_DATA] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
    [PAYLOAD_TYPE_ANON_REQ] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
    [PAYLOAD_TYPE_PATH] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
    [PAYLOAD_TYPE_TRACE] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
    [PAYLOAD_TYPE_MULTIPART] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
    [PAYLOAD_TYPE_CONTROL] = { .hops_max = 8, .rate_limit = 5, .rate_secs = 60 },
  };
  FilterChannel filter_channels[FILTER_CHANNEL_COUNT];
  uint8_t minimal_hash_bytes = 1;
  uint8_t filter_malformed = false;
  // Appended at the end of the struct so older /filter_prefs files (which lack
  // these bytes) still load: a short read leaves them at 0 = soft cutoff off.
  uint16_t soft_limit[PAYLOAD_TYPE_COUNT] = {};
  // Likewise appended, in this order; load() defaults each one a shorter file
  // did not cover.
  uint16_t advert_hours = 0;                       // per-origin advert window, 0 = off
  uint8_t dryrun = false;                          // count drops but still forward
  PathPrefix path_block[FILTER_PATH_COUNT] = {};   // blocked path-ID prefixes
  OldSenderRule sender_rules[FILTER_OLD_RULES] = {};  // group-text sender rules (ordered)
  OldTextRule text_rules[FILTER_OLD_RULES] = {};      // group-text text rules (ordered)
  FilterChannel watch_channels[FILTER_WATCH_COUNT]; // channels decrypted for the rules, besides Public
  uint16_t age_mins = 0;                           // drop group text older than this, 0 = off
  // Per filter_channels slot: 1 = match on the channel hash byte alone, 0 = the
  // MAC must also check out under the channel's key. Files without this field
  // load as 0, so existing entries no longer drop the ~1 in 256 other channels
  // that share their hash byte.
  uint8_t channel_hash_only[FILTER_CHANNEL_COUNT] = {};
  // Per watch_channels slot: 0 = the key is derived from the #name, 16 or 32 =
  // a private channel whose PSK of that length is kept in channel.secret.
  uint8_t watch_keylen[FILTER_WATCH_COUNT] = {};
  AllowRule allow_rules[FILTER_ALLOW_COUNT] = {};   // senders the sender/text rules let through
  int8_t snr_min = FILTER_SNR_OFF;                  // quarter dB; flood packets heard below are not relayed
  uint8_t loop_check = false;                       // drop floods whose 2-/3-byte path repeats a hash
  // Channel whitelist (`filter whitelist`): when on and not empty, only group
  // texts on a listed channel are relayed. Appended like the fields above, so
  // older files load it as off and empty. An entry's name is a #name, Public,
  // or a bare hash byte ("5A") for a channel known only by its PSK.
  uint8_t whitelist_enabled = false;
  FilterChannel whitelist_channels[FILTER_WHITELIST_COUNT];
  uint8_t whitelist_hash_only[FILTER_WHITELIST_COUNT] = {};   // 1 = match the hash byte alone
  // Small checks (FilterChecks.h, AdvertTime.h), appended in this order.
  uint8_t multipart_check = false;                  // MULTIPART also meets its carried type's hop limits
  uint8_t unscoped_hops[PAYLOAD_TYPE_COUNT] = {     // per type, un-scoped floods only; FILTER_HOPS_OFF = none
    FILTER_HOPS_OFF, FILTER_HOPS_OFF, FILTER_HOPS_OFF, FILTER_HOPS_OFF, FILTER_HOPS_OFF, FILTER_HOPS_OFF,
    FILTER_HOPS_OFF, FILTER_HOPS_OFF, FILTER_HOPS_OFF, FILTER_HOPS_OFF, FILTER_HOPS_OFF, FILTER_HOPS_OFF,
  };
  uint8_t advert_time = false;                      // drop replayed / future-stamped adverts
  uint16_t advert_skew_mins = ADVTIME_SKEW_DEFAULT; // how far ahead of our clock an advert may be
  FlowPrefs flow;                                   // per-flow limiter (FlowLimiter.h), 20 bytes
  // `filter whitelist limit`: an unlisted channel may still send this many
  // group packets a day (0 = off: every one is dropped, as before), counted per
  // hash byte and checked daily at whitelist_limit_hour UTC. Appended like the
  // fields above; the counts and blocks themselves are kept in RAM only.
  uint16_t whitelist_limit = 0;
  uint8_t whitelist_limit_hour = 0;
  // `filter path`: prefixes 9-16 (path_block holds 1-8; a file without this
  // field loads them empty), and `filter path first`: match only the first
  // this-many hops, 0 = any hop as before.
  PathPrefix path_more[FILTER_PATH_MORE] = {};
  uint8_t path_first = 0;
  KeyRule key_rules[FILTER_KEY_COUNT] = {};         // full-key rules (KeyRules.h), 192 bytes
  FlowGuardPrefs guard;                             // login sweep + dead target (FlowGuard.h), 8 bytes
  ForgedPrefs forged;                               // `filter forged` (ForgedHops.h), 387 bytes
  AirPrefs air;                                     // `filter air` (AirMeter.h), 2 bytes
  // `filter forged dm`: the made-up hops rule drops flooded direct messages too.
  // Aligned to start after the 3 padding bytes that ended the file before this
  // field: a field in those bytes would load whatever an older file has there.
  // The same goes for the next field: this one is again followed by 3.
  alignas(4) uint8_t forged_dm = false;
  // Which rule lists are in a file of their own (RuleStore.h): sender_rules and
  // text_rules above are then only the first rules of the list. A file without
  // this field was saved by older firmware, which knew no other rules than those.
  uint32_t rule_files = 0;
};
static_assert(offsetof(FilterPrefs, rule_files) == 3756, "/filter_prefs layout: rule_files must follow the older file");
static_assert(offsetof(FilterPrefs, forged_dm) == 3752, "/filter_prefs layout: forged_dm must follow the older file");
static_assert(PAYLOAD_TYPE_COUNT == 12, "unscoped_hops initialiser lists one entry per payload type");

class Filter {
  ClientACL *_acl;
  mesh::RTCClock *_rtc;
  FilterPrefs _prefs;
  Limiter _limiters[PAYLOAD_TYPE_COUNT];
  AdvertLimiter _advert;
#ifndef DMC_NO_FILTER_ADVERT_TIME
  AdvertTime _advtime;
#endif
#ifndef DMC_NO_FILTER_FLOW
  FlowLimiter _flow;
#endif
#ifndef DMC_NO_FILTER_KEY
  KeyRuleState _keys;
#endif
#ifndef DMC_NO_FILTER_FLOW
  FlowGuard _guard;
#endif
#ifndef DMC_NO_FILTER_AIR
  AirMeter _air;
  const float *_freq = nullptr;   // MHz, for the legal airtime limit
  uint32_t _air_drops = 0;
#endif
#ifndef DMC_NO_FILTER_FORGED
  uint32_t _forged_dm_drops = 0;   // direct messages; _cnt.forged is the channel floods
#endif
#ifndef DMC_NO_FILTER_BIG_RULES
  SenderRule _senders[FILTER_SENDER_RULES] = {};
  TextRule _texts[FILTER_TEXT_RULES] = {};
  uint8_t _rules_dirty = 0;                     // lists that the next save must write
#endif
  uint32_t _sender_last[FILTER_SENDER_RULES];   // throttle state per sender rule (millis, 0 = never)
  uint32_t _text_last[FILTER_TEXT_RULES];       // throttle state per text rule
  mesh::Radio *_radio;   // optional: airtime estimate for the saved-airtime stat
  Counters _cnt;
  FilterChecks::CheckCounters _chk;
#ifndef DMC_NO_FILTER_WHITELIST
  ChannelBudget _budget;   // per-hash-byte counts for `filter whitelist limit`
#endif
  PathPrefix _paths[FILTER_PATH_REPEATER];   // the whole path block list; _prefs holds it in two parts
  uint32_t _rng_state;

  // _paths -> the two parts in _prefs, after every change and before a save.
  void storePaths() {
    memcpy(_prefs.path_block, _paths, sizeof(_prefs.path_block));
    memcpy(_prefs.path_more, _paths + FILTER_PATH_COUNT, sizeof(_prefs.path_more));
  }

#ifndef DMC_NO_FILTER_BIG_RULES
  enum RuleList : uint8_t { SENDER_LIST = 1, TEXT_LIST = 2 };   // bits of rule_files and _rules_dirty
  SenderRule *senders() { return _senders; }
  TextRule *texts() { return _texts; }
  template <typename Rule, typename Old>
  bool writeList(FILESYSTEM *fs, const Rule *rules, int count, Old *old, RuleList list, const char *path, bool *changed);
  bool saveLists(FILESYSTEM *fs, uint8_t lists);
  template <typename Rule, typename Old>
  void loadList(FILESYSTEM *fs, Rule *rules, int count, const Old *old, RuleList list, const char *path, bool older);
#else
  SenderRule *senders() { return _prefs.sender_rules; }
  TextRule *texts() { return _prefs.text_rules; }
#endif
  void handleRuleCommand(FILESYSTEM *fs, const char **parts, int n, char *reply);
  bool savePrefs(FILESYSTEM *fs) const;
  // After a change to one list. False when it could not be written.
  bool saveRules(FILESYSTEM *fs, bool sender);
  void clearRules(bool sender);

  void loadPaths() {
    memcpy(_paths, _prefs.path_block, sizeof(_prefs.path_block));
    memcpy(_paths + FILTER_PATH_COUNT, _prefs.path_more, sizeof(_prefs.path_more));
  }

  // Every drop funnels through here so dry-run and the airtime estimate apply
  // to every reason alike. Returns the forwarding verdict.
  bool drop(const mesh::Packet *packet);

  // Consumes one slot of this payload type's rate budget; true when over it.
  bool overRateLimit(uint8_t type);

#ifndef DMC_NO_FILTER_FLOW
  // Per-flow limiter: false when the packet's flow is out of tokens.
  bool flowAllow(const mesh::Packet *packet);
  // 1, or the configured multiplier when the packet is to or from a saved,
  // non-guest access-list entry.
  uint8_t flowMult(const mesh::Packet *packet, uint8_t cls) const;
  void handleFlowCommand(FILESYSTEM *fs, const char **parts, int n, char *reply);
  void formatFlow(char *reply) const;
  void formatFlowStats(char *reply) const;
  // Login sweep and dead-target hold: false when either holds the request back.
  bool guardAllow(const mesh::Packet *packet);
  // A saved, non-guest access-list entry with this 1-byte hash / this full key.
  bool aclHash(uint8_t hash) const;
  bool aclKey(const uint8_t *pub_key) const;
  bool handleGuardCommand(FILESYSTEM *fs, const char **parts, int n, char *reply);
#endif
#ifndef DMC_NO_FILTER_KEY
  // Full-key rules: false when a rule blocks or throttles the packet.
  bool keyAllow(const mesh::Packet *packet);
  void handleKeyCommand(FILESYSTEM *fs, const char **parts, int n, char *reply);
  // From the `from`-th rule (1-based) on, as many as fit; ends with "more: <n>"
  // when rule n and later did not.
  void formatKeyList(char *reply, bool with_counts, long from = 1) const;
#endif

#ifndef DMC_NO_FILTER_AIR
  // The airtime limit in tenths of a percent of an hour, 0 = none.
  uint32_t airLimit() const;
  void formatAirLimit(char *out, size_t cap) const;
  // True when the gate is on and the neighbour this flood came from is at the limit.
  bool airGateDrops(const mesh::Packet *packet);
  void handleAirCommand(FILESYSTEM *fs, const char **parts, int n, char *reply);
  void formatAir(char *reply);
  void formatAirGateStats(char *reply);
#endif

  // Rebuild the per-type rate limiters from _prefs. Every path that replaces
  // the prefs (defaults, reset, load) must end here, or the limiters keep
  // enforcing whatever they held before (all-zero = no limit at all).
  void initLimiters() {
    for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; ++i) {
      _limiters[i].init(_prefs.payload_prefs[i].rate_limit, _prefs.payload_prefs[i].rate_secs, _prefs.soft_limit[i]);
    }
  }

  // xorshift32: cheap, dependency-free source of a random byte for the soft
  // cutoff. State is never allowed to reach 0 (that would freeze the sequence).
  uint8_t nextRandom() {
    uint32_t x = _rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    _rng_state = x ? x : 0xA5A5F00D;
    return (uint8_t)(_rng_state >> 24);
  }

public:
  enum ResponseType {
      HOPS,
      RATE
  };

  Filter(ClientACL &acl, mesh::RTCClock &rtc) : _acl(&acl), _rtc(&rtc), _radio(nullptr), _rng_state(0xA5A5F00D) {
    memset(_sender_last, 0, sizeof(_sender_last));
    memset(_text_last, 0, sizeof(_text_last));
    initLimiters();
    loadPaths();
  }
  void setRadio(mesh::Radio *radio) { _radio = radio; }
  // The tuned frequency in MHz; must outlive the filter.
  void setFrequency(const float *freq) {
#ifndef DMC_NO_FILTER_AIR
    _freq = freq;
#endif
  }
  // Every packet received, duplicates included, for `filter air`.
  void recordHeard(const mesh::Packet *packet, uint32_t airtime_ms);
  void resetPrefs(void) {
    // Rebuilt in place: `_prefs = FilterPrefs()` puts a 3 KB temporary on the
    // stack, and the nRF52 loop task has only 4 KB (issue 155).
    static_assert(std::is_trivially_destructible<FilterPrefs>::value, "resetPrefs() skips the destructor");
    new (&_prefs) FilterPrefs();
    clearRules(true);
    clearRules(false);
#ifndef DMC_NO_FILTER_BIG_RULES
    _rules_dirty = SENDER_LIST | TEXT_LIST;
#endif
    _advert.setWindowHours(0);
    _advert.clear();
#ifndef DMC_NO_FILTER_ADVERT_TIME
    _advtime.clear();
#endif
    initLimiters();
    loadPaths();
#ifndef DMC_NO_FILTER_FLOW
    _flow.configure(_prefs.flow.rules);
    _flow.clear();
#endif
#ifndef DMC_NO_FILTER_WHITELIST
    _budget.start(millis(), _rtc->getCurrentTime());
#endif
#ifndef DMC_NO_FILTER_KEY
    _keys.clear();
    _keys.resetStats();
#endif
#ifndef DMC_NO_FILTER_FLOW
    _guard.clear();
#endif
  }
  void resetStats(void) {
    _cnt.reset();
    _chk.reset();
#ifndef DMC_NO_FILTER_AIR
    _air_drops = 0;
#endif
#ifndef DMC_NO_FILTER_FORGED
    _forged_dm_drops = 0;
#endif
#ifndef DMC_NO_FILTER_FLOW
    _flow.resetStats();
#endif
#ifndef DMC_NO_FILTER_WHITELIST
    _budget.resetStats();
#endif
#ifndef DMC_NO_FILTER_KEY
    _keys.resetStats();
#endif
#ifndef DMC_NO_FILTER_FLOW
    _guard.resetStats();
#endif
  }
  // Read-only access for the MQTT filter-stats publisher.
  const Counters& getCounters(void) const { return _cnt; }
  const FilterPrefs& getPrefs(void) const { return _prefs; }
  const FilterChecks::CheckCounters& getCheckCounters(void) const { return _chk; }
#ifndef DMC_NO_FILTER_FLOW
  const FlowLimiter& getFlow(void) const { return _flow; }
  const FlowGuard& getGuard(void) const { return _guard; }
#endif
#ifndef DMC_NO_FILTER_WHITELIST
  const ChannelBudget& getBudget(void) const { return _budget; }
#endif
#ifndef DMC_NO_FILTER_KEY
  const KeyRuleState& getKeys(void) const { return _keys; }
#endif
#ifndef DMC_NO_FILTER_FORGED
  uint32_t getForgedDmDrops(void) const { return _forged_dm_drops; }
#endif
#ifndef DMC_NO_FILTER_AIR
  uint32_t getAirLimit(void) const { return airLimit(); }   // tenths of a percent, 0 = none
  uint32_t getAirDrops(void) const { return _air_drops; }
  // Neighbours at the limit now, by the gate's own test. Mesh loop only: it expires old airtime.
  int airOverLimit(uint32_t now) {
    uint32_t limit_ms = airLimit() * (AIR_HOUR_MS / 1000), used;
    uint16_t id;
    int over = 0;
    while (limit_ms > 0 && _air.top(over, now, &id, &used) && used >= limit_ms) over++;
    return over;
  }
#endif
  bool isEnabled(void) const { return _prefs.filter_enabled; }
  int getAdvertCacheCount(void) const { return _advert.getCount(); }
  int getAdvertCacheCapacity(void) const { return _advert.getCapacity(); }
  bool allowPacketForward(const mesh::Packet *packet);
  bool hasPriority(const mesh::Packet *packet);
  static bool srcHash(const mesh::Packet *packet, uint8_t *out);
  static bool channelKeyMatch(const mesh::Packet *packet, const uint8_t *secret);
  void handleCommand(FILESYSTEM *fs, char *command, char *reply);
  void formatResponse(char *reply, ResponseType rtype);
  bool addChannel(const char *name, bool hash_only = false);
  bool removeChannel(const char *name);
  static bool getChannelHash(const char *name, mesh::GroupChannel *gc);
  static bool validChannelName(const char *name);
  void listChannelNames(char *out_buf, size_t out_size, bool with_counts = false);
  bool addWhitelist(const char *name, bool hash_only = false);
  bool removeWhitelist(const char *name);
  void listWhitelist(char *out_buf, size_t out_size);
  int whitelistCount(void) const;
#ifndef DMC_NO_FILTER_WHITELIST
  bool whitelistActive(void) const { return _prefs.whitelist_enabled && whitelistCount() > 0; }
#else
  bool whitelistActive(void) const { return false; }   // compiled out: never drops
#endif
  bool onWhitelist(const mesh::Packet *packet, uint8_t channel_hash) const;
  bool channelListsDrop(const mesh::Packet *packet, uint8_t channel_hash);
#ifndef DMC_NO_FILTER_WHITELIST
  void whitelistLimitCommand(FILESYSTEM *fs, const char *const *parts, int n, char *reply);
  void formatWhitelistLimit(char *reply);
#endif
#ifndef DMC_NO_FILTER_FORGED
  // The types the made-up hops rule looks at: channel traffic, and direct
  // messages when `filter forged dm` is on.
  bool forgedType(uint8_t type) const {
    return type == PAYLOAD_TYPE_GRP_TXT || type == PAYLOAD_TYPE_GRP_DATA ||
           (_prefs.forged_dm && type == PAYLOAD_TYPE_TXT_MSG);
  }
  void handleForgedCommand(FILESYSTEM *fs, const char **parts, int n, char *reply);
  void formatForgedStats(char *reply) const;
#endif
  static bool parseHashByte(const char *text, uint8_t *hash);
  bool addPath(const char *hex, char *formatted);
  bool removePath(const char *hex, char *formatted);
  void formatPathFirst(char *reply) const;
  bool addSenderRule(const char *name, uint16_t secs, uint8_t prob);
  bool removeSenderRule(const char *name);
  bool addTextRule(const char *text, uint16_t secs, uint8_t prob);
  bool removeTextRule(const char *text);
  bool addWatch(const char *name, const uint8_t *key = nullptr, int key_len = 0);
  bool removeWatch(const char *name);
  void listWatchNames(char *out_buf, size_t out_size);
  bool resolveChannel(const char *name, uint8_t *hash) const;
  bool addAllow(const char *sender, const char *channel);
  bool removeAllow(const char *sender, const char *channel);
  void listAllow(char *out_buf, size_t out_size, bool with_counts);
  bool hasContentRules(void) const;
  const SenderRule *getSenderRules() const { return const_cast<Filter *>(this)->senders(); }
  const TextRule *getTextRules() const { return const_cast<Filter *>(this)->texts(); }
  int decryptWatched(const mesh::Packet *packet, uint8_t channel_hash, uint8_t *data) const;
  bool validMessageContent(const uint8_t *data, uint8_t len, uint8_t *reason);
  static bool isValidUTF8(const uint8_t *data, uint8_t len);
  bool load(FILESYSTEM *fs);
  bool save(FILESYSTEM *fs);
};