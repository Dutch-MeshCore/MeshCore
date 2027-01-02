#include "Filter.h"

#include <helpers/DutyCycleLimits.h>
#include <limits.h>
#if defined(ESP32_PLATFORM) || defined(NRF52_PLATFORM)
#include "Sentinel.h"
#include "SentinelLog.h"
static Sentinel sentinel;
static_assert(MAX_HASH_SIZE == 8, "Sentinel log hash format");
#if defined(ESP32_PLATFORM)
static FILESYSTEM* sentinelLogFS = nullptr;
static const char* const sentinelLogPath = "/sentinel_log";
static const size_t sentinelLogLimit = 64 * 1024;
static bool sentinelLogFull = false;

void Filter::sentinelLogCommand(FILESYSTEM* fs, bool erase, char* reply) {
  if (!fs) { strcpy(reply, "Sentinel log unavailable"); return; }
  if (erase) {
    if (fs->exists(sentinelLogPath) && !fs->remove(sentinelLogPath)) {
      strcpy(reply, "Sentinel log erase failed");
      return;
    }
    sentinelLogFull = false;
    strcpy(reply, "Sentinel log erased");
    return;
  }
  File f = fs->open(sentinelLogPath, "r");
  if (f) {
    Serial.println("event,time,packet_hash,decision,signals");
    while (f.available()) {
      char line[224];
      size_t n = f.readBytesUntil('\n', line, sizeof(line)-1);
      if (n == 0) break;
      line[n] = 0;
      Serial.println(line);
    }
    f.close();
  }
  strcpy(reply, sentinelLogFull ? "Sentinel log EOF (capture limit reached)" : "Sentinel log EOF");
}
#endif

static void logSentinel(const mesh::Packet* packet, unsigned signals, uint32_t now, bool dryrun) {
  if (!signals) return;
  uint8_t hash[MAX_HASH_SIZE];
  packet->calculatePacketHash(hash);
  char line[224];
  int n = SentinelLog::format(line, sizeof(line), now, hash, signals, sentinel.mode, dryrun);
  if (n <= 0 || size_t(n) >= sizeof(line)) return;
  Serial.print(line);
#if defined(ESP32_PLATFORM)
  if (sentinelLogFS && !sentinelLogFull) {
    File f = sentinelLogFS->open(sentinelLogPath, "a", true);
    if (!f) return;
    if (f.size() + size_t(n) > sentinelLogLimit) {
      sentinelLogFull = true;
    } else if (f.write(reinterpret_cast<const uint8_t*>(line), size_t(n)) != size_t(n)) {
      sentinelLogFull = true;
    }
    f.close();
  }
#endif
}
#endif

// These are copied into the reply buffer verbatim, so each is guarded at
// compile time against FILTER_REPLY_SIZE (the 160-byte remote CLI reply).
//
// Help is split into groups so it never outgrows one reply: `filter help`
// lists the core commands and the group names, `filter help <group>` lists one
// group's settings and their `filter stats` topics. A new rule adds its name
// to one group, so only that group's line grows; when a group's static_assert
// fails, split the group and add the new name to FILTER_HELP's group list.
//
// A rule a small-flash build leaves out (FilterFeatures.h) is not listed: its
// name comes from one of the FH_ pieces below, which are empty then.
#ifndef DMC_NO_FILTER_FLOW
  #define FH_FLOW "|flow"
  #define FH_FLOW_GUARD "|sweep|dead"   // stats topics of `filter flow sweep|dead`
#else
  #define FH_FLOW ""
  #define FH_FLOW_GUARD ""
#endif
#ifndef DMC_NO_FILTER_MULTIPART
  #define FH_MULTIPART "|multipart"
#else
  #define FH_MULTIPART ""
#endif
#ifndef DMC_NO_FILTER_UNSCOPED
  #define FH_UNSCOPED "|unscoped"
#else
  #define FH_UNSCOPED ""
#endif
#ifndef DMC_NO_FILTER_WHITELIST
  #define FH_WHITELIST "|whitelist"
#else
  #define FH_WHITELIST ""
#endif
#ifndef DMC_NO_FILTER_AGE
  #define FH_AGE "|age"
#else
  #define FH_AGE ""
#endif
#ifndef DMC_NO_FILTER_WATCH
  #define FH_WATCH "|watch"
#else
  #define FH_WATCH ""
#endif
#ifndef DMC_NO_FILTER_KEY
  #define FH_KEY "|key"
#else
  #define FH_KEY ""
#endif
#ifndef DMC_NO_FILTER_FORGED
  #define FH_FORGED "|forged"
#else
  #define FH_FORGED ""
#endif
#ifndef DMC_NO_FILTER_AIR
  #define FH_AIR "|air"   // its stats topic is `air gate`, beside the core topic `air`
#else
  #define FH_AIR ""
#endif
#ifndef DMC_NO_FILTER_ALLOW
  #define FH_ALLOW "|allow"
#else
  #define FH_ALLOW ""
#endif
#ifndef DMC_NO_FILTER_BIG_RULES
  #define FH_RULES "|rules"
#else
  #define FH_RULES ""
#endif
static const char FILTER_HELP[] =
    "> filter [help|on|off|reset|dryrun|types|count|stats]\n"
    "> filter help [limits|route|channels|content]";
static const char FILTER_HELP_LIMITS[] =
    "> filter [hops|rate|snr" FH_AGE "|advert" FH_MULTIPART FH_FLOW FH_AIR "]\n"
    "> filter stats [hops|rate|snr" FH_AGE "|advert" FH_UNSCOPED FH_MULTIPART FH_FLOW FH_FLOW_GUARD "]";
static const char FILTER_HELP_ROUTE[] =
    "> filter [path|loop|hash" FH_KEY FH_FORGED "]\n"
    "> filter stats [path|loop|hash" FH_KEY FH_FORGED "]";
static const char FILTER_HELP_CHANNELS[] =
    "> filter [channel" FH_WHITELIST FH_WATCH "]\n"
    "> filter stats [channel" FH_WHITELIST "]";
static const char FILTER_HELP_CONTENT[] =
    "> filter [sender|text" FH_RULES FH_ALLOW "|malformed]\n"
    "> filter stats [sender|text" FH_ALLOW "|malformed]";
// `filter stats` alone, or an unknown topic: the topics that belong to no
// group, and where to find the rest. Fixed size; it does not grow per rule.
static const char FILTER_STATS_HELP[] =
    "> filter stats [top|air|<topic>]\n"
    "> topics: filter help [limits|route|channels|content]";

struct FilterHelpGroup {
  const char* name;
  const char* text;
};
// Contract with the Toolbox, which reads `filter help <group>` to find out which
// filter features a radio has. Do not rename the groups (limits, route,
// channels, content) or the command and stats topic names in them, and keep
// the two-line format: `> filter [...]`, then `> filter stats [...]`. Every
// stats topic appears in exactly one group. Splitting a group only adds a new
// group name; the existing names keep answering. test_filter_help pins this.
// A rule a board does not build (FilterFeatures.h) is the one name a group
// leaves out; its command then replies FILTER_ABSENT_REPLY.
static const FilterHelpGroup FILTER_HELP_GROUPS[] = {
  { "limits", FILTER_HELP_LIMITS },
  { "route", FILTER_HELP_ROUTE },
  { "channels", FILTER_HELP_CHANNELS },
  { "content", FILTER_HELP_CONTENT },
};
#ifndef DMC_NO_FILTER_PATH_FIRST
  #define FH_PATH_FIRST " | first [1-3 | off]"
#else
  #define FH_PATH_FIRST ""
#endif
static const char FILTER_PATH_HELP[] =
    "> filter path [ list | add | remove ] <hex prefix, 2-8 digits>" FH_PATH_FIRST;
#ifndef DMC_NO_FILTER_BIG_RULES
static const char FILTER_RULE_HELP[] =
    "> filter sender|text [ list [from] | clear | add <pattern> [secs] [prob] | remove <pattern> ]";
static const char FILTER_RULES_SAVE_ERR[] =
    "> Filter: error rules not saved, storage full";
#else
static const char FILTER_RULE_HELP[] =
    "> filter sender|text [ list | add <pattern> [secs] [prob] | remove <pattern> ]";
static const char FILTER_RULES_SAVE_ERR[] = "Failed";   // never sent: saveRules() always succeeds here
#endif
static const char FILTER_WATCH_HELP[] =
    "> filter watch [ list | add <#name> | add <name> <hex key> | remove <name> ]";
static const char FILTER_ALLOW_HELP[] =
    "> filter allow [ list | add <sender> [channel] | remove <sender> [channel] ]";
static const char FILTER_WHITELIST_HELP[] =
    "> filter whitelist [ on | off | list | add [hash] <#name | Public | hex byte> | remove <name> | limit ]";
static const char FILTER_WHITELIST_LIMIT_HELP[] =
    "> filter whitelist limit [ <1-9999> | off | hour <0-23> | list | reset ]";
static const char FILTER_WHITELIST_NAME_ERR[] =
    "> Filter: error whitelist is #name, Public or a hash byte";
static const char FILTER_HOPS_UNSCOPED_ERR[] =
    "> Filter: syntax error 'filter hops unscoped [<type> <max_hops | off>]'";
static const char FILTER_PATTERN_ERR[] =
    "> Filter: error bad <pattern> syntax";
static const char FILTER_RULE_ARGS_ERR[] =
    "> Filter: error <secs> range is 0-65535, <prob> range is 1-100";
static const char FILTER_CHANNEL_NAME_ERR[] =
    "> Filter: error channel is #name or Public";
static const char FILTER_FLOW_HELP[] =
    "> filter flow [ on | off | clear | direct on|off | acl <1-16> | req|conv|group|anon <burst 0-255> <secs 1-3600> | sweep|dead <n> <mins> | off ]";
static const char FILTER_SWEEP_ERR[] =
    "> Filter: syntax error 'filter flow sweep <targets 1-8> <minutes 1-1440> | off'";
static const char FILTER_DEAD_ERR[] =
    "> Filter: syntax error 'filter flow dead <requests 1-50> <minutes 1-1440> | off'";
static const char FILTER_FORGED_HELP[] =
    "> filter forged [ list [from] | clear | add <hash,hash,...> | remove <hash,...> | run <2-8> | dm <on|off> ]";
static const char FILTER_AIR_HELP[] =
    "> filter air [ gate on|off | limit <1-100 | auto> | clear ]";
static const char FILTER_AIR_NO_LIMIT[] =
    "> Filter: air gate on, but this frequency has no limit: set 'filter air limit <1-100>'";
static const char FILTER_WATCH_NAME_ERR[] =
    "> Filter: error watch is #name, or <name> <hex key>";

// Commands ("name" or "name sub") and stats topics this build left out
// (FilterFeatures.h). They answer FILTER_ABSENT_REPLY instead of a command error.
static const char* const FILTER_ABSENT_COMMANDS[] = {
#ifdef DMC_NO_FILTER_FLOW
  "flow",
#endif
#ifdef DMC_NO_FILTER_WHITELIST
  "whitelist",
#endif
#ifdef DMC_NO_FILTER_MULTIPART
  "multipart",
#endif
#ifdef DMC_NO_FILTER_UNSCOPED
  "hops unscoped",
#endif
#ifdef DMC_NO_FILTER_ADVERT_TIME
  "advert time",
#endif
#ifdef DMC_NO_FILTER_PATH_FIRST
  "path first",
#endif
#ifdef DMC_NO_FILTER_KEY
  "key",
#endif
#ifdef DMC_NO_FILTER_FORGED
  "forged",
#endif
#ifdef DMC_NO_FILTER_AIR
  "air",
#endif
#ifdef DMC_NO_FILTER_AGE
  "age",
#endif
#ifdef DMC_NO_FILTER_WATCH
  "watch",
#endif
#ifdef DMC_NO_FILTER_ALLOW
  "allow",
#endif
#ifdef DMC_NO_FILTER_BIG_RULES
  "rules",
#endif
  nullptr
};
static const char* const FILTER_ABSENT_TOPICS[] = {
#ifdef DMC_NO_FILTER_FLOW
  "flow",
  "sweep",
  "dead",
#endif
#ifdef DMC_NO_FILTER_WHITELIST
  "whitelist",
#endif
#ifdef DMC_NO_FILTER_MULTIPART
  "multipart",
#endif
#ifdef DMC_NO_FILTER_UNSCOPED
  "unscoped",
#endif
#ifdef DMC_NO_FILTER_AGE
  "age",
#endif
#ifdef DMC_NO_FILTER_ALLOW
  "allow",
#endif
#ifdef DMC_NO_FILTER_KEY
  "key",
#endif
#ifdef DMC_NO_FILTER_FORGED
  "forged",
#endif
#ifdef DMC_NO_FILTER_AIR
  "air gate",
#endif
  nullptr
};

static const bool FILTER_ANY_ABSENT = sizeof(FILTER_ABSENT_COMMANDS) > sizeof(FILTER_ABSENT_COMMANDS[0]);

// True (and the reply written) when the command or stats topic is one this
// build left out.
static bool filterAbsent(const char** parts, int n, char* reply) {
  if (n < 2) return false;
  bool stats = strcmp(parts[1], "stats") == 0;
  if (stats && n < 3) return false;
  for (const char* const* a = stats ? FILTER_ABSENT_TOPICS : FILTER_ABSENT_COMMANDS; *a != nullptr; a++) {
    const char* word = stats ? parts[2] : parts[1];
    const char* sub = strchr(*a, ' ');
    size_t len = sub != nullptr ? (size_t)(sub - *a) : strlen(*a);
    if (strncmp(word, *a, len) != 0 || word[len] != '\0') continue;
    int at = stats ? 3 : 2;   // where the second word is
    if (sub != nullptr && (n <= at || strcmp(parts[at], sub + 1) != 0)) continue;
    snprintf(reply, FILTER_REPLY_SIZE, FILTER_ABSENT_REPLY, *a);
    return true;
  }
  return false;
}

// A number argument; anything that is not one reads as `bad`, which every
// caller's range check refuses.
static long cliNumber(const char* s, long bad = -1) {
  long v;
  return FilterRules::parseLong(s, &v) ? v : bad;
}

static_assert(sizeof(FILTER_HELP) <= FILTER_REPLY_SIZE, "filter help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_HELP_LIMITS) <= FILTER_REPLY_SIZE, "filter help limits no longer fits the reply buffer: split the group");
static_assert(sizeof(FILTER_HELP_ROUTE) <= FILTER_REPLY_SIZE, "filter help route no longer fits the reply buffer: split the group");
static_assert(sizeof(FILTER_HELP_CHANNELS) <= FILTER_REPLY_SIZE, "filter help channels no longer fits the reply buffer: split the group");
static_assert(sizeof(FILTER_HELP_CONTENT) <= FILTER_REPLY_SIZE, "filter help content no longer fits the reply buffer: split the group");
static_assert(sizeof(FILTER_STATS_HELP) <= FILTER_REPLY_SIZE, "filter stats help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_PATH_HELP) <= FILTER_REPLY_SIZE, "filter path help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_RULE_HELP) <= FILTER_REPLY_SIZE, "filter rule help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_WATCH_HELP) <= FILTER_REPLY_SIZE, "filter watch help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_ALLOW_HELP) <= FILTER_REPLY_SIZE, "filter allow help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_WHITELIST_HELP) <= FILTER_REPLY_SIZE, "filter whitelist help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_FLOW_HELP) <= FILTER_REPLY_SIZE, "filter flow help text no longer fits the reply buffer");
static_assert(sizeof(FilterKeys::HELP) <= FILTER_REPLY_SIZE, "filter key help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_AIR_HELP) <= FILTER_REPLY_SIZE, "filter air help text no longer fits the reply buffer");
static_assert(sizeof(FILTER_AIR_NO_LIMIT) <= FILTER_REPLY_SIZE, "filter air gate warning no longer fits the reply buffer");
static_assert(sizeof(FILTER_FORGED_HELP) <= FILTER_REPLY_SIZE, "filter forged help text no longer fits the reply buffer");

// KeyRules.h keeps its own copy of the payload type numbers to stay firmware-free.
static_assert(FilterKeys::TYPE_ADVERT == PAYLOAD_TYPE_ADVERT && FilterKeys::TYPE_ANON_REQ == PAYLOAD_TYPE_ANON_REQ,
              "KeyRules payload type numbers out of step with Packet.h");
static_assert(FILTER_KEY_PUB_LEN == PUB_KEY_SIZE, "KeyRules public key length out of step with MeshCore");

// FlowGuard.h keeps its own copy of the payload type numbers to stay firmware-free.
static_assert(FlowGuard::TYPE_REQ == PAYLOAD_TYPE_REQ && FlowGuard::TYPE_RESPONSE == PAYLOAD_TYPE_RESPONSE &&
              FlowGuard::TYPE_TXT_MSG == PAYLOAD_TYPE_TXT_MSG && FlowGuard::TYPE_ANON_REQ == PAYLOAD_TYPE_ANON_REQ &&
              FlowGuard::TYPE_PATH == PAYLOAD_TYPE_PATH && FlowGuard::KEY_LEN == PUB_KEY_SIZE,
              "FlowGuard payload type numbers out of step with Packet.h");
static_assert(sizeof(FILTER_SWEEP_ERR) <= FILTER_REPLY_SIZE, "filter flow sweep error no longer fits the reply buffer");
static_assert(sizeof(FILTER_DEAD_ERR) <= FILTER_REPLY_SIZE, "filter flow dead error no longer fits the reply buffer");

// FlowLimiter.h keeps its own copy of the payload type numbers to stay firmware-free.
static_assert(FlowLimiter::TYPE_REQ == PAYLOAD_TYPE_REQ && FlowLimiter::TYPE_RESPONSE == PAYLOAD_TYPE_RESPONSE &&
              FlowLimiter::TYPE_TXT_MSG == PAYLOAD_TYPE_TXT_MSG && FlowLimiter::TYPE_GRP_TXT == PAYLOAD_TYPE_GRP_TXT &&
              FlowLimiter::TYPE_ANON_REQ == PAYLOAD_TYPE_ANON_REQ && FlowLimiter::TYPE_PATH == PAYLOAD_TYPE_PATH,
              "FlowLimiter payload type numbers out of step with Packet.h");

static const char* const FLOW_CLASS_NAMES[FLOW_CLASS_COUNT] = { "req", "conv", "group", "anon" };
static_assert(sizeof(FILTER_WHITELIST_LIMIT_HELP) <= FILTER_REPLY_SIZE, "filter whitelist limit help text no longer fits the reply buffer");

bool Filter::drop(const mesh::Packet* packet) {
  // The airtime this drop saves is what the repeater would have billed for
  // relaying it; in dry-run it is what the drop *would* save.
  if (_radio != nullptr) {
    FilterStat::recordAir(_cnt, _radio->getEstAirtimeFor(packet->getRawLength()));
  }
  if (!_prefs.dryrun) {
    // a key throttle period, a sweep target or an unanswered request this
    // packet would have used is given back: it is not relayed after all
#ifndef DMC_NO_FILTER_KEY
    _keys.undo();
#endif
#ifndef DMC_NO_FILTER_FLOW
    _guard.undo();
#endif
  }
  return _prefs.dryrun;   // dry-run: counted, but still forwarded
}

bool Filter::allowPacketForward(const mesh::Packet* packet) {
  if (!_prefs.filter_enabled) return true;
#ifndef DMC_NO_FILTER_KEY
  _keys.forgetUndo();
#endif
#ifndef DMC_NO_FILTER_FLOW
  _guard.forgetUndo();
#endif

#ifndef DMC_NO_FILTER_WHITELIST
  // the whitelist limit's daily check, on every packet so it never waits long
  if (_prefs.whitelist_limit > 0) {
    _budget.tick(millis(), _rtc->getCurrentTime(), _prefs.whitelist_limit_hour, _prefs.whitelist_limit);
  }
#endif

#ifndef DMC_NO_FILTER_KEY
  // Full-key rules, first of all: an explicit verdict on one node, for flood
  // and direct packets alike, ahead of the access-list free pass and before the
  // packet can use up any flow or rate budget.
  if (!keyAllow(packet)) {
    uint8_t src;
    if (srcHash(packet, &src)) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }
#endif

  // A reply B->A proves B is still there: it clears a held dead-target flow,
  // whether or not anything below drops the reply itself, and for direct
  // packets too (a reply often comes back over a learned route).
  bool direct = packet->isRouteDirect();
#ifndef DMC_NO_FILTER_FLOW
  uint8_t r_dst, r_src;
  if (_prefs.guard.dead_requests != 0 &&
      FlowGuard::replyOf(packet->getPayloadType(), packet->payload, packet->payload_len, &r_dst, &r_src)) {
    _guard.deadReply(r_dst, r_src);
  }

  // Login sweep and dead-target hold, then the per-flow limiter: ahead of the
  // access-list free pass below (ACL flows are exempt here, or get a wider
  // bucket, rather than skipping these) and ahead of the shared per-type limit
  // (a noisy flow runs dry before it eats everyone's budget). Direct-routed
  // packets only when `filter flow direct on`.
  bool flow_scope = !direct || _prefs.flow.direct;
  if (flow_scope && !guardAllow(packet)) {
    uint8_t src;
    if (srcHash(packet, &src)) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }
  if (_prefs.flow.enabled && flow_scope && !flowAllow(packet)) {
    uint8_t src;
    if (srcHash(packet, &src)) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }
#endif

  // do not filter direct
  if (direct) return true;

  // priority
  if (hasPriority(packet)) return true;

  uint8_t type = packet->getPayloadType();

  uint8_t src;
  bool have_src = srcHash(packet, &src);

  // minimum SNR: a flood heard this faintly is left to repeaters closer to it
  if (SnrGate::tooWeak(packet->_snr, _prefs.snr_min)) {
    FilterStat::recordSnr(_cnt);
    if (have_src) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }

  // multi hash bytes
  if (packet->getPathHashSize() < _prefs.minimal_hash_bytes) {
    FilterStat::recordHash(_cnt, packet->getPathHashSize(), type);
    if (have_src) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }

  // looped flood: the same 2- or 3-byte repeater hash twice in the path. Ahead
  // of the rate limiters so a loop never uses up a type's budget.
  if (_prefs.loop_check && FilterLoop::hasRepeat(packet->path, packet->getPathHashSize(), packet->getPathHashCount())) {
    FilterStat::recordLoop(_cnt, type);
    if (have_src) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }

  // blocked path prefixes (a rogue upstream repeater), anywhere in the path or
  // with `filter path first` only where the packet entered the mesh
#ifndef DMC_NO_FILTER_PATH_FIRST
  const uint8_t path_first = _prefs.path_first;
#else
  const uint8_t path_first = 0;   // any hop
#endif
  int path_slot = FilterPath::findMatchFirst(packet->path, packet->getPathHashSize(), packet->getPathHashCount(),
                                             path_first, _paths, FILTER_PATH_REPEATER);
  if (path_slot >= 0) {
    FilterStat::recordPath(_cnt, path_slot);
    if (have_src) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }
  if (path_first > 0 && FilterPath::matchesLater(packet->path, packet->getPathHashSize(),
                                                        packet->getPathHashCount(), path_first, _paths,
                                                        FILTER_PATH_REPEATER)) {
    FilterStat::bump(_cnt.path_later);   // relayed: the blocked repeater only passed it on
  }

#ifndef DMC_NO_FILTER_FORGED
  // a channel flood that starts with made-up hops from the list, or a direct
  // message with `filter forged dm on`. Other types over a real route of listed
  // repeaters are left alone.
  if (forgedType(type) &&
      FilterForged::matches(_prefs.forged, packet->path, packet->getPathHashSize(), packet->getPathHashCount())) {
    FilterStat::bump(type == PAYLOAD_TYPE_TXT_MSG ? _forged_dm_drops : _cnt.forged);
    if (have_src) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }
#endif

#ifndef DMC_NO_FILTER_AIR
  // a neighbour at its airtime limit; ahead of the rate limiters, so its
  // traffic uses up nobody else's budget
  if (airGateDrops(packet)) {
    if (_air_drops != 0xFFFFFFFFu) _air_drops++;
    if (have_src) FilterStat::recordSrc(_cnt, src);
    return drop(packet);
  }
#endif

  if (type < PAYLOAD_TYPE_COUNT) {
    // hops max
    if (packet->getPathHashCount() >= _prefs.payload_prefs[type].hops_max) {
      FilterStat::recordHops(_cnt, type);
      if (have_src) FilterStat::recordSrc(_cnt, src);
      return drop(packet);
    }
#ifndef DMC_NO_FILTER_UNSCOPED
    // un-scoped floods of this type: a second, usually lower, hop limit
    if (FilterChecks::overUnscopedHops(packet, _prefs.unscoped_hops[type])) {
      FilterChecks::recordUnscoped(_chk, type);
      if (have_src) FilterStat::recordSrc(_cnt, src);
      return drop(packet);
    }
#endif
#ifndef DMC_NO_FILTER_MULTIPART
    // a MULTIPART packet also meets the hop limits of the type it carries
    int inner = _prefs.multipart_check ? FilterChecks::multipartInner(packet) : -1;
    if (inner >= 0 && FilterChecks::hopCheck(packet, (uint8_t)inner, _prefs.payload_prefs, _prefs.unscoped_hops) !=
                          FilterChecks::HOP_OK) {
      FilterChecks::recordMultipart(_chk, (uint8_t)inner);
      return drop(packet);
    }
#endif
#ifndef DMC_NO_FILTER_ADVERT_TIME
    // advert timestamp: a replay of an older advert, or one stamped too far
    // ahead; ahead of the advert window so a replay never starts or uses one
    bool advert_time = _prefs.advert_time && type == PAYLOAD_TYPE_ADVERT && packet->payload_len >= ADVTIME_KEY_LEN + 4;
    uint32_t advert_ts = 0;
    if (advert_time) {
      memcpy(&advert_ts, &packet->payload[ADVTIME_KEY_LEN], 4);   // pub_key, then the timestamp
      AdvertTimeVerdict v = _advtime.check(packet->payload, advert_ts, _rtc->getCurrentTime(), _prefs.advert_skew_mins);
      if (v != ADVTIME_PASS) {
        FilterStat::bump(v == ADVTIME_REPLAY ? _chk.adv_replay : _chk.adv_future);
        if (have_src) FilterStat::recordSrc(_cnt, src);
        return drop(packet);
      }
    }
#endif
    // per-origin advert window, ahead of the per-type limiter so a repeat
    // advert never eats the budget of a legitimate one
    bool advert_window = type == PAYLOAD_TYPE_ADVERT && packet->payload_len >= ADVERT_KEY_LEN;
    if (advert_window && !_advert.check(packet->payload, millis())) {   // payload starts with the origin's pub_key
      FilterStat::recordAdvert(_cnt);
      if (have_src) FilterStat::recordSrc(_cnt, src);
      return drop(packet);
    }
    // rate limiter (with optional probabilistic soft cutoff). Group text and
    // group data are limited last instead, after the channel lists (and for
    // text the content rules), so traffic those already drop never uses up the
    // budget every channel shares.
    if (type != PAYLOAD_TYPE_GRP_TXT && type != PAYLOAD_TYPE_GRP_DATA && overRateLimit(type)) {
      FilterStat::recordRate(_cnt, type);
      if (have_src) FilterStat::recordSrc(_cnt, src);
      return drop(packet);
    }
    // only an advert that is really relayed starts its origin's window; one
    // the rate limit dropped must not be held back for hours on top of that
    if (advert_window) _advert.record(packet->payload);
#ifndef DMC_NO_FILTER_ADVERT_TIME
    if (advert_time) _advtime.record(packet->payload, advert_ts, _rtc->getCurrentTime(), _prefs.advert_skew_mins);
#endif
  }

  // group data: the channel lists, then its rate limit. It is not text, so the
  // content checks below do not apply. One too short to hold a hash and a MAC
  // skips the lists but is still rate limited.
  if (type == PAYLOAD_TYPE_GRP_DATA) {
    if (packet->payload_len > PATH_HASH_SIZE + CIPHER_MAC_SIZE && channelListsDrop(packet, packet->payload[0])) {
      return drop(packet);
    }
    if (overRateLimit(type)) {
      FilterStat::recordRate(_cnt, type);
      return drop(packet);
    }
  }

  // channels
  if (type == PAYLOAD_TYPE_GRP_TXT) {
    // too short to hold a channel hash plus a MAC, so it cannot be a group text
    // regardless of the malformed scan setting. Counted so the drop is visible.
    if (packet->payload_len <= PATH_HASH_SIZE + CIPHER_MAC_SIZE) {
      FilterStat::recordMalformed(_cnt, MALFORMED_SHORT);
      return drop(packet);
    }

    uint8_t channel_hash = packet->payload[0];

    if (channelListsDrop(packet, channel_hash)) return drop(packet);

    // Content checks need the plaintext: the malformed scan (Public only), and
    // the age limit and sender/text rules (Public plus the watch list).
    bool want_malformed = _prefs.filter_malformed && channel_hash == PUBLIC_CHANNEL_HASH;
    bool want_rules = hasContentRules();
#if defined(ESP32_PLATFORM) || defined(NRF52_PLATFORM)
    const bool scanPublic = channel_hash == PUBLIC_CHANNEL_HASH && sentinel.mode != Sentinel::Disabled;
    want_rules = want_rules || scanPublic;
#endif
#ifndef DMC_NO_FILTER_AGE
    bool want_age = _prefs.age_mins > 0;
#else
    const bool want_age = false;
#endif
    bool want_content = want_rules || want_age;
    if (want_malformed || want_content) {
      uint8_t data[MAX_PACKET_PAYLOAD + 1];
      // The hash byte is shared by about one channel in 256, so every key that
      // has it is tried until one's MAC checks out: Public's first, then the
      // watch list's. len stays 0 when none opens it (a channel without a key here).
      int len = 0;
      bool is_public = false;
      if (channel_hash == PUBLIC_CHANNEL_HASH) {
        len = mesh::Utils::MACThenDecrypt(PUBLIC_CHANNEL_SECRET, data, &packet->payload[PATH_HASH_SIZE],
                                          packet->payload_len - PATH_HASH_SIZE);
        is_public = len > 0;
      }
#ifndef DMC_NO_FILTER_WATCH
      if (len <= 0 && want_content) len = decryptWatched(packet, channel_hash, data);
#endif
      bool readable = want_content && len > 0;

      // malformed: Public only, so not a private channel sharing Public's hash byte
      if (want_malformed && is_public) {
        uint8_t reason;
        if (!validMessageContent(data, len, &reason)) {
          FilterStat::recordMalformed(_cnt, reason);
          return drop(packet);
        }
      }

      // message age; only a readable message has a timestamp to read
      if (readable && want_age && len >= 4) {
        uint32_t ts;
        memcpy(&ts, &data[0], 4);
        if (MessageAge::outsideLimit(ts, _rtc->getCurrentTime(), _prefs.age_mins)) {
          FilterStat::recordAge(_cnt);
          return drop(packet);
        }
      }

      // sender / text rules, on a message one of our keys opened
      if (readable && want_rules) {
        FilterRules::GroupText gt;
        FilterRules::Budget budget;   // shared by all patterns on this message
        int allow_slot = -1;
        bool parsed = FilterRules::parseGroupText(data, len, &gt);
#ifndef DMC_NO_FILTER_ALLOW
        if (parsed) {
          allow_slot = FilterRules::findAllow(_prefs.allow_rules, FILTER_ALLOW_COUNT, channel_hash, gt.sender, gt.sender_len,
                                              &budget);
          if (allow_slot >= 0) FilterStat::recordAllow(_cnt, allow_slot);
        }
#endif
        if (parsed && allow_slot < 0) {
#if defined(ESP32_PLATFORM) || defined(NRF52_PLATFORM)
          if (scanPublic && is_public && packet->isRouteFlood()) {
            uint32_t received = _rtc->getCurrentTime();
            unsigned signals = sentinel.inspect(gt.sender, gt.sender_len, gt.text, gt.text_len, received);
            logSentinel(packet, signals, received, _prefs.dryrun);
            if (sentinel.block(signals)) return drop(packet);
          }
#endif
          uint32_t now = millis();
          uint8_t roll = nextRandom() % 100;
          int slot = FilterRules::evaluate(senders(), FILTER_SENDER_RULES, now, roll, _sender_last, _cnt.sender_pass,
                                           [&](const SenderRule& r) { return FilterRules::matchName(r.name, gt.sender, gt.sender_len, &budget); });
          if (slot >= 0) {
            FilterStat::recordSender(_cnt, slot);
            return drop(packet);
          }
          slot = FilterRules::evaluate(texts(), FILTER_TEXT_RULES, now, roll, _text_last, _cnt.text_pass,
                                       [&](const TextRule& r) { return FilterRules::matchText(r.text, gt.text, gt.text_len, &budget); });
#ifndef DMC_NO_FILTER_BIG_RULES
          if (slot < 0 && budget.cut) FilterStat::bump(_cnt.rules_cut);   // perhaps a match not found
#endif
          if (slot >= 0) {
            FilterStat::recordText(_cnt, slot);
            return drop(packet);
          }
        }
      }
    }

    if (overRateLimit(type)) {
      FilterStat::recordRate(_cnt, type);
      return drop(packet);
    }
  }

  // allowed
  return true;
}

// The channel block list, then the whitelist, for a group packet (GRP_TXT or
// GRP_DATA) long enough to hold a hash byte and a MAC. Records the drop reason;
// the caller still has to go through drop() for dry-run.
bool Filter::channelListsDrop(const mesh::Packet* packet, uint8_t channel_hash) {
  // blocked; about one channel in 256 shares a hash byte, so an entry drops
  // only when the MAC also checks out under its key, unless it was added as
  // hash only. The MAC is computed only on a hash match.
  for (int i=0; i<FILTER_CHANNEL_COUNT; i++) {
    FilterChannel &ch = _prefs.filter_channels[i];
    if (ch.name[0] == '\0') continue;
    if (channel_hash != ch.channel.hash[0]) continue;
    if (!_prefs.channel_hash_only[i] && !channelKeyMatch(packet, ch.channel.secret)) continue;
    FilterStat::recordChannel(_cnt, i);
    return true;
  }

  // whitelist: after the block list, so a channel on both is dropped as blocked.
  // With a limit, an unlisted channel's hash byte may still send its daily
  // budget; over it, the drop counts as a whitelist drop like any other.
  if (whitelistActive() && !onWhitelist(packet, channel_hash)) {
#ifndef DMC_NO_FILTER_WHITELIST
    if (_prefs.whitelist_limit > 0 && _budget.allow(channel_hash, _prefs.whitelist_limit)) return false;
#endif
    FilterStat::recordWhitelist(_cnt);
    return true;
  }
  return false;
}

// True if the MAC of a group packet checks out under `secret`, i.e. the packet
// really is on that channel and does not just share its hash byte.
bool Filter::channelKeyMatch(const mesh::Packet* packet, const uint8_t* secret) {
  uint8_t data[MAX_PACKET_PAYLOAD + 1];
  return mesh::Utils::MACThenDecrypt(secret, data, &packet->payload[PATH_HASH_SIZE],
                                     packet->payload_len - PATH_HASH_SIZE) > 0;
}

#ifndef DMC_NO_FILTER_KEY
bool Filter::keyAllow(const mesh::Packet* packet) {
  const uint8_t* key = FilterKeys::packetKey(packet->getPayloadType(), packet->payload, packet->payload_len);
  if (key == nullptr) return true;
  int slot = FilterKeys::findMatch(_prefs.key_rules, FILTER_KEY_COUNT, key);
  return slot < 0 || _keys.allow(_prefs.key_rules, slot, millis());
}

// `filter key ...` with at least one argument (n >= 3).
void Filter::handleKeyCommand(FILESYSTEM* fs, const char** parts, int n, char* reply) {
  if (FilterKeys::command(_prefs.key_rules, FILTER_KEY_COUNT, _keys, parts, n, reply, FILTER_REPLY_SIZE)) save(fs);
}

#endif

#ifndef DMC_NO_FILTER_FORGED
// `filter forged ...` with at least one argument (n >= 3).
void Filter::handleForgedCommand(FILESYSTEM* fs, const char** parts, int n, char* reply) {
  if (strcmp(parts[2], "dm") == 0) {
    bool on = n == 4 && strcmp(parts[3], "on") == 0;
    if (n > 4 || (n == 4 && !on && strcmp(parts[3], "off") != 0)) {
      strcpy(reply, FILTER_FORGED_HELP);
      return;
    }
    if (n == 4) {
      _prefs.forged_dm = on;
      save(fs);
    }
    sprintf(reply, "> Filter: forged dm %s", _prefs.forged_dm ? "on" : "off");
    return;
  }
  if (FilterForged::command(_prefs.forged, parts, n, reply, FILTER_REPLY_SIZE, FILTER_FORGED_HELP)) save(fs);
}

void Filter::formatForgedStats(char* reply) const {
  FilterForged::formatStats(reply, FILTER_REPLY_SIZE, _prefs.forged, _cnt.forged);
  if (FilterForged::count(_prefs.forged) == 0) return;
  // a second line, so the first reads as before
  size_t len = strlen(reply);
  snprintf(reply + len, FILTER_REPLY_SIZE - len, "\n  Direct messages: %s, dropped %lu",
           _prefs.forged_dm ? "on" : "off", (unsigned long)_forged_dm_drops);
}
#endif

void Filter::recordHeard(const mesh::Packet* packet, uint32_t airtime_ms) {
#ifndef DMC_NO_FILTER_AIR
  uint16_t id;
  uint8_t size = packet->getPathHashSize(), count = packet->getPathHashCount();
  if (!packet->isRouteFlood() || !AirMeter::lastHop(packet->path, size, count, &id)) return;
#ifndef DMC_NO_FILTER_FORGED
  // Spam heard from the spammer itself: every hop is made up, so the last one
  // names a repeater that sent nothing.
  if (forgedType(packet->getPayloadType()) && count >= _prefs.forged.run) {
    uint8_t h = 0;
    while (h < count && FilterForged::find(_prefs.forged, packet->path + (size_t)h * size, size) >= 0) h++;
    if (h == count) return;
  }
#endif
  _air.record(id, airtime_ms, millis());
#endif
}

#ifndef DMC_NO_FILTER_AIR
uint32_t Filter::airLimit() const {
  if (_prefs.air.limit != AIR_LIMIT_AUTO) return _prefs.air.limit * 10u;
  float legal = _freq != nullptr ? getMaxDutyCyclePercent(*_freq) : DUTY_CYCLE_UNLIMITED;
  return legal >= DUTY_CYCLE_UNLIMITED ? 0 : (uint32_t)(legal * 10.0f + 0.5f);
}

// "10%", "0.1%" or "none"
void Filter::formatAirLimit(char* out, size_t cap) const {
  uint32_t limit = airLimit();
  if (limit == 0) {
    snprintf(out, cap, "none");
  } else if (limit % 10 == 0) {
    snprintf(out, cap, "%lu%%", (unsigned long)(limit / 10));
  } else {
    snprintf(out, cap, "%lu.%lu%%", (unsigned long)(limit / 10), (unsigned long)(limit % 10));
  }
}

// A tenth of a percent of an hour, the unit of airLimit().
static const uint32_t AIR_TENTH_MS = AIR_HOUR_MS / 1000;

// Channel traffic and adverts only: messages, logins and their replies still
// pass, so nobody is locked out of a repeater behind a busy neighbour.
bool Filter::airGateDrops(const mesh::Packet* packet) {
  uint32_t limit = _prefs.air.gate ? airLimit() : 0;
  if (limit == 0) return false;
  uint8_t type = packet->getPayloadType();
  bool group = type == PAYLOAD_TYPE_GRP_TXT || type == PAYLOAD_TYPE_GRP_DATA;
  if (!group && type != PAYLOAD_TYPE_ADVERT) return false;
  uint16_t id;
  if (!AirMeter::lastHop(packet->path, packet->getPathHashSize(), packet->getPathHashCount(), &id)) return false;
  if (_air.usedMs(id, millis()) < limit * AIR_TENTH_MS) return false;
  return !(group && packet->payload_len > PATH_HASH_SIZE + CIPHER_MAC_SIZE && whitelistActive() &&
           onWhitelist(packet, packet->payload[0]));
}

// "> Air: limit 10%, gate off", then the neighbours, busiest first, as many as fit.
void Filter::formatAir(char* reply) {
  char item[48];
  formatAirLimit(item, sizeof(item));
  size_t len = snprintf(reply, FILTER_REPLY_SIZE, "> Air: limit %s, gate %s\n", item, _prefs.air.gate ? "on" : "off");
  uint32_t limit = airLimit(), used, now = millis();
  uint16_t id;
  int rank = 0;
  for (; _air.top(rank, now, &id, &used); rank++) {
    uint32_t tenths = used / AIR_TENTH_MS;
    int n = snprintf(item, sizeof(item), "%s%04X %lu.%lu%%%s", rank > 0 ? ", " : "", (unsigned)id,
                     (unsigned long)(tenths / 10), (unsigned long)(tenths % 10),
                     limit > 0 && used >= limit * AIR_TENTH_MS ? " over" : "");
    if (len + n >= FILTER_REPLY_SIZE) break;
    memcpy(reply + len, item, n + 1);
    len += n;
  }
  if (rank == 0) strcpy(reply + len, "no neighbours heard");
}

// "> Air gate: on, limit 10%, dropped 17, over limit 2: A1B2, C3D4"
void Filter::formatAirGateStats(char* reply) {
  uint32_t limit = airLimit(), used, now = millis();
  uint16_t id;
  int over = 0;
  while (limit > 0 && _air.top(over, now, &id, &used) && used >= limit * AIR_TENTH_MS) over++;
  char text[16];
  formatAirLimit(text, sizeof(text));
  size_t len = snprintf(reply, FILTER_REPLY_SIZE, "> Air gate: %s, limit %s, dropped %lu, over limit %d",
                        _prefs.air.gate ? "on" : "off", text, (unsigned long)_air_drops, over);
  for (int i = 0; i < over && len + 7 <= FILTER_REPLY_SIZE; i++) {
    if (!_air.top(i, now, &id, &used)) break;
    len += snprintf(reply + len, FILTER_REPLY_SIZE - len, "%s%04X", i == 0 ? ": " : ", ", (unsigned)id);
  }
}

// `filter air ...` with at least one argument (n >= 3).
void Filter::handleAirCommand(FILESYSTEM* fs, const char** parts, int n, char* reply) {
  const char* arg = parts[2];
  const char* value = n >= 4 ? parts[3] : nullptr;

  if (strcmp(arg, "gate") == 0) {
    if (value != nullptr) {
      bool on = strcmp(value, "on") == 0;
      if (!on && strcmp(value, "off") != 0) {
        strcpy(reply, FILTER_AIR_HELP);
        return;
      }
      _prefs.air.gate = on;
      save(fs);
    }
    if (_prefs.air.gate && airLimit() == 0) {
      strcpy(reply, FILTER_AIR_NO_LIMIT);
    } else {
      sprintf(reply, "> Filter: air gate %s", _prefs.air.gate ? "on" : "off");
    }
  } else if (strcmp(arg, "limit") == 0) {
    if (value != nullptr) {
      bool is_auto = strcmp(value, "auto") == 0;
      long limit = is_auto ? AIR_LIMIT_AUTO : cliNumber(value);
      if (!is_auto && (limit < 1 || limit > AIR_LIMIT_MAX)) {
        strcpy(reply, "> Filter: error air limit is auto or 1-100");
        return;
      }
      _prefs.air.limit = (uint8_t)limit;
      save(fs);
    }
    char text[16];
    formatAirLimit(text, sizeof(text));
    bool is_auto = _prefs.air.limit == AIR_LIMIT_AUTO;
    sprintf(reply, "> Filter: air limit %s%s%s", is_auto ? "auto (" : "", text, is_auto ? ")" : "");
  } else if (strcmp(arg, "clear") == 0) {
    _air.clear();
    strcpy(reply, "> Filter: air meter cleared");
  } else {
    strcpy(reply, FILTER_AIR_HELP);
  }
}
#endif

#ifndef DMC_NO_FILTER_FLOW
bool Filter::aclHash(uint8_t hash) const {
  for (int i = 0; i < _acl->getNumClients(); i++) {
    ClientInfo* client = _acl->getClientByIdx(i);
    if (client != nullptr && FlowLimiter::aclCounts(client->permissions, client->shared_login) &&
        client->id.isHashMatch(&hash)) {
      return true;
    }
  }
  return false;
}

bool Filter::aclKey(const uint8_t* pub_key) const {
  for (int i = 0; i < _acl->getNumClients(); i++) {
    ClientInfo* client = _acl->getClientByIdx(i);
    if (client != nullptr && FlowLimiter::aclCounts(client->permissions, client->shared_login) &&
        memcmp(client->id.pub_key, pub_key, PUB_KEY_SIZE) == 0) {
      return true;
    }
  }
  return false;
}

bool Filter::guardAllow(const mesh::Packet* packet) {
  const FlowGuardPrefs& g = _prefs.guard;
  if (g.sweep_targets == 0 && g.dead_requests == 0) return true;
  uint8_t type = packet->getPayloadType();
  uint8_t dst, src;
  if (!FlowGuard::requestOf(type, packet->payload, packet->payload_len, &dst, &src)) return true;
  uint32_t now = millis();

  // login sweep: the sender's full key; a saved access-list contact is exempt
  if (type == PAYLOAD_TYPE_ANON_REQ && g.sweep_targets != 0 && !aclKey(&packet->payload[1]) &&
      !_guard.sweepAllow(&packet->payload[1], dst, g.sweep_targets, g.sweep_mins, now)) {
    return false;
  }
  // dead target: flooded requests only (a direct one is often answered by a
  // bare ACK, which names nobody); requests to or from an access-list contact
  // are never held
  if (g.dead_requests != 0 && packet->isRouteFlood() && !aclHash(dst) &&
      !(type == PAYLOAD_TYPE_ANON_REQ ? aclKey(&packet->payload[1]) : aclHash(src))) {
    return _guard.deadAllow(dst, src, g.dead_requests, g.dead_mins, now);
  }
  return true;
}

// `filter flow sweep|dead ...`; false when parts[2] is neither.
bool Filter::handleGuardCommand(FILESYSTEM* fs, const char** parts, int n, char* reply) {
  bool sweep = strcmp(parts[2], "sweep") == 0;
  if (!sweep && strcmp(parts[2], "dead") != 0) return false;
  FlowGuardPrefs& g = _prefs.guard;

  if (n == 4 && strcmp(parts[3], "off") == 0) {
    if (sweep) {
      g.sweep_targets = 0;
      _guard.clearSweep();
    } else {
      g.dead_requests = 0;
      _guard.clearDead();
    }
    save(fs);
    sprintf(reply, "> Filter: flow %s off", parts[2]);
    return true;
  }
  long count = n == 5 ? cliNumber(parts[3]) : -1;
  long mins = n == 5 ? cliNumber(parts[4]) : -1;
  long count_max = sweep ? SWEEP_TARGETS_MAX : DEAD_REQUESTS_MAX;
  long mins_max = sweep ? SWEEP_MINS_MAX : DEAD_MINS_MAX;
  if (count < 1 || count > count_max || mins < 1 || mins > mins_max) {
    strcpy(reply, sweep ? FILTER_SWEEP_ERR : FILTER_DEAD_ERR);
    return true;
  }
  if (sweep) {
    g.sweep_targets = (uint8_t)count;
    g.sweep_mins = (uint16_t)mins;
  } else {
    g.dead_requests = (uint8_t)count;
    g.dead_mins = (uint16_t)mins;
  }
  save(fs);
  strcpy(reply, "> Filter: OK");
  return true;
}

bool Filter::flowAllow(const mesh::Packet* packet) {
  // the first relay hop of a flood; a direct packet's path is the route ahead
  const uint8_t* hop = nullptr;
  uint8_t hop_len = 0;
  if (packet->isRouteFlood() && packet->getPathHashCount() > 0) {
    hop = packet->path;
    hop_len = packet->getPathHashSize();
  }
  uint8_t cls;
  uint32_t key;
  if (!_flow.classify(packet->getPayloadType(), packet->payload, packet->payload_len, hop, hop_len, &cls, &key)) {
    return true;   // not in a flow class
  }
  return _flow.allow(cls, key, flowMult(packet, cls), millis(), packet->isRouteDirect());
}

uint8_t Filter::flowMult(const mesh::Packet* packet, uint8_t cls) const {
  if (_prefs.flow.acl_mult <= 1 || cls == FLOW_GROUP) return 1;   // group text carries no identity in the clear
  // req / conv: dest hash, src hash. anon: dest hash, then the sender's full key.
  const uint8_t* dst = &packet->payload[0];
  const uint8_t* src = cls == FLOW_ANON ? nullptr : &packet->payload[1];
  const uint8_t* sender_key = cls == FLOW_ANON && packet->payload_len >= 1 + PUB_KEY_SIZE ? &packet->payload[1] : nullptr;
  for (int i = 0; i < _acl->getNumClients(); i++) {
    ClientInfo* client = _acl->getClientByIdx(i);
    if (client == nullptr || !FlowLimiter::aclCounts(client->permissions, client->shared_login)) continue;
    if (client->id.isHashMatch(dst) ||
        (src != nullptr && client->id.isHashMatch(src)) ||
        (sender_key != nullptr && memcmp(client->id.pub_key, sender_key, PUB_KEY_SIZE) == 0)) {
      return _prefs.flow.acl_mult;
    }
  }
  return 1;
}

void Filter::formatFlow(char* reply) const {
  FilterStat::Buf b(reply, FILTER_REPLY_SIZE);
  b.add("> Filter: flow %s, direct %s, acl x%u", _prefs.flow.enabled ? "on" : "off",
        _prefs.flow.direct ? "on" : "off", (unsigned)_prefs.flow.acl_mult);
  for (int i = 0; i < FLOW_CLASS_COUNT; i++) {
    const FlowRule& r = _prefs.flow.rules[i];
    if (r.burst == 0) {
      b.add(", %s off", FLOW_CLASS_NAMES[i]);
    } else {
      b.add(", %s %u/%us", FLOW_CLASS_NAMES[i], (unsigned)r.burst, (unsigned)r.secs);
    }
  }
  const FlowGuardPrefs& g = _prefs.guard;
  if (g.sweep_targets == 0) {
    b.add(", sweep off");
  } else {
    b.add(", sweep %u/%um", (unsigned)g.sweep_targets, (unsigned)g.sweep_mins);
  }
  if (g.dead_requests == 0) {
    b.add(", dead off");
  } else {
    b.add(", dead %u/%um", (unsigned)g.dead_requests, (unsigned)g.dead_mins);
  }
  b.markTruncated("..");
}

void Filter::formatFlowStats(char* reply) const {
  uint32_t now = millis();
  FilterStat::Buf b(reply, FILTER_REPLY_SIZE);
  b.add("flow %s, tracked %d/%d, machine %d, evicted %lu, drops", _prefs.flow.enabled ? "on" : "off",
        _flow.tracked(now), _flow.capacitySlots(), _flow.machineCount(now), (unsigned long)_flow.evicted());
  for (int i = 0; i < FLOW_CLASS_COUNT; i++) {
    b.add("%s %s: %lu", i == 0 ? "" : ",", FLOW_CLASS_NAMES[i], (unsigned long)_flow.drops(i));
  }
  b.add(", direct: %lu", (unsigned long)_flow.directDrops());
  b.markTruncated("..");
}

// `filter flow ...` with at least one argument (n >= 3).
void Filter::handleFlowCommand(FILESYSTEM* fs, const char** parts, int n, char* reply) {
  FlowPrefs& f = _prefs.flow;
  const char* arg = parts[2];

  if (strcmp(arg, "on") == 0 || strcmp(arg, "off") == 0) {
    f.enabled = strcmp(arg, "on") == 0;
    if (!f.enabled) _flow.clear();   // a later `on` starts every flow with a full bucket
    save(fs);
    sprintf(reply, "> Filter: flow %s", arg);
  } else if (strcmp(arg, "clear") == 0) {
    _flow.clear();
    _guard.clear();
    strcpy(reply, "> Filter: flow table cleared");
  } else if (handleGuardCommand(fs, parts, n, reply)) {
    // sweep / dead
  } else if (strcmp(arg, "direct") == 0) {
    if (n >= 4 && (strcmp(parts[3], "on") == 0 || strcmp(parts[3], "off") == 0)) {
      f.direct = strcmp(parts[3], "on") == 0;
      save(fs);
      sprintf(reply, "> Filter: flow direct %s", parts[3]);
    } else {
      strcpy(reply, "> Filter: syntax error 'filter flow direct <on | off>'");
    }
  } else if (strcmp(arg, "acl") == 0) {
    long m = n >= 4 ? cliNumber(parts[3]) : -1;
    if (m < 1 || m > FLOW_ACL_MAX) {
      strcpy(reply, "> Filter: error <acl> range is 1-16");
    } else {
      f.acl_mult = (uint8_t)m;
      save(fs);
      strcpy(reply, "> Filter: OK");
    }
  } else {
    int cls = -1;
    for (int i = 0; i < FLOW_CLASS_COUNT; i++) {
      if (strcmp(arg, FLOW_CLASS_NAMES[i]) == 0) cls = i;
    }
    if (cls < 0) {
      strcpy(reply, FILTER_FLOW_HELP);
    } else if (n != 5) {
      sprintf(reply, "> Filter: syntax error 'filter flow %s <burst> <secs>'", FLOW_CLASS_NAMES[cls]);
    } else {
      long burst = cliNumber(parts[3]);
      long secs = cliNumber(parts[4]);
      if (burst < 0 || burst > FLOW_BURST_MAX) {
        strcpy(reply, "> Filter: error <burst> range is 0-255 (0 = off)");
      } else if (secs < 1 || secs > FLOW_SECS_MAX) {
        strcpy(reply, "> Filter: error <secs> range is 1-3600");
      } else {
        f.rules[cls].burst = (uint8_t)burst;
        f.rules[cls].secs = (uint16_t)secs;
        _flow.configure(f.rules);
        save(fs);
        strcpy(reply, "> Filter: OK");
      }
    }
  }
}
#endif  // DMC_NO_FILTER_FLOW

bool Filter::overRateLimit(uint8_t type) {
  return !_limiters[type].allow(_rtc->getCurrentTime(), nextRandom());
}

// The 1-byte identity hash of whoever originated the packet, where the payload
// carries one. ACK and TRACE hold no identity and group traffic is encrypted,
// so those drops only ever show up in the totals.
bool Filter::srcHash(const mesh::Packet* packet, uint8_t* out) {
  switch (packet->getPayloadType()) {
    case PAYLOAD_TYPE_ADVERT:
      if (packet->payload_len < 1) return false;
      *out = packet->payload[0];   // payload starts with the sender's pub_key
      return true;

    case PAYLOAD_TYPE_REQ:
    case PAYLOAD_TYPE_RESPONSE:
    case PAYLOAD_TYPE_TXT_MSG:
    case PAYLOAD_TYPE_ANON_REQ:
    case PAYLOAD_TYPE_PATH:
      if (packet->payload_len < 2) return false;
      *out = packet->payload[1];   // dest hash first, then src
      return true;

    default:
      return false;
  }
}

bool Filter::hasPriority(const mesh::Packet* packet) {
  uint8_t type = packet->getPayloadType();
  if (type != PAYLOAD_TYPE_REQ &&
      type != PAYLOAD_TYPE_RESPONSE &&
      type != PAYLOAD_TYPE_TXT_MSG &&
      type != PAYLOAD_TYPE_ANON_REQ &&
      type != PAYLOAD_TYPE_PATH) return false;

  if (packet->payload_len < 2) return false;

  uint8_t dst_hash = packet->payload[0];
  uint8_t src_hash = packet->payload[1];

  // check ACL contacts
  for (int i = 0; i < _acl->getNumClients(); i++) {
    ClientInfo* client = _acl->getClientByIdx(i);
    if (client->id.isHashMatch(&src_hash) || client->id.isHashMatch(&dst_hash)) return true;
  }
  return false;
}

void Filter::handleCommand(FILESYSTEM* fs, char* command, char* reply) {
  const char* parts[6];
  int n = mesh::Utils::parseTextParts(command, parts, 6, ' ');

#if defined(ESP32_PLATFORM) || defined(NRF52_PLATFORM)
  if (n >= 2 && !strcmp(parts[1], "sentinel")) {
    if (n == 4) {
      sentinel.toggle(parts[2], parts[3], reply, FILTER_REPLY_SIZE);
      return;
    }
    sentinel.command(n == 2 ? "stats" : n == 3 ? parts[2] : "?", reply, FILTER_REPLY_SIZE,
                     _prefs.filter_enabled, _prefs.dryrun);
    return;
  }
#endif
  if (FILTER_ANY_ABSENT && filterAbsent(parts, n, reply)) return;

  if (n <= 1) {
    FilterStat::formatSummary(reply, FILTER_REPLY_SIZE, _cnt, _prefs.filter_enabled, _prefs.dryrun);
  }

  if (n == 2) {
    if (strcmp(parts[1], "help") == 0) {
      strcpy(reply, FILTER_HELP);
    } else if (strcmp(parts[1], "types") == 0) {
      strcpy(reply, "00=REQ\n01=RESPONSE\n02=TXT_MSG\n03=ACK\n04=ADVERT\n05=GRP_TXT\n06=GRP_DATA\n07=ANON_REQ\n08=PATH\n09=TRACE\n10=MULTIPART\n11=CONTROL");
    } else if (strcmp(parts[1], "on") == 0) {
      _prefs.filter_enabled = true;
      strcpy(reply, "> Filter: on");
      save(fs);
    } else if (strcmp(parts[1], "off") == 0) {
      _prefs.filter_enabled = false;
      strcpy(reply, "> Filter: off");
      save(fs);
    } else if (strcmp(parts[1], "reset") == 0) {
      resetPrefs();
      strcpy(reply, "> Filter: preferences reset");
      save(fs);
    } else if (strcmp(parts[1], "count") == 0) {
      FilterStat::formatCount(reply, FILTER_REPLY_SIZE, _cnt);
    } else if (strcmp(parts[1], "stats") == 0) {
      strcpy(reply, FILTER_STATS_HELP);
    } else if (strcmp(parts[1], "hops") == 0) {
      formatResponse(reply, ResponseType::HOPS);
    } else if (strcmp(parts[1], "rate") == 0) {
      formatResponse(reply, ResponseType::RATE);
    } else if (strcmp(parts[1], "channel") == 0) {
      strcpy(reply, "> filter channel [list | add [hash] | remove] <#name | Public>");
    } else if (strcmp(parts[1], "hash") == 0) {
      sprintf(reply, "> Filter: minimal %d bytes path hash size", _prefs.minimal_hash_bytes);
    } else if (strcmp(parts[1], "malformed") == 0) {
      sprintf(reply, "> Filter: malformed text scan %s", _prefs.filter_malformed ? "on" : "off");
    } else if (strcmp(parts[1], "dryrun") == 0) {
      sprintf(reply, "> Filter: dry-run %s", _prefs.dryrun ? "on" : "off");
    } else if (strcmp(parts[1], "loop") == 0) {
      sprintf(reply, "> Filter: loop check %s", _prefs.loop_check ? "on" : "off");
    } else if (strcmp(parts[1], "advert") == 0) {
      sprintf(reply, "> Filter: advert origin window %uh (cache %d/%d)", (unsigned)_prefs.advert_hours,
              _advert.getCount(), _advert.getCapacity());
#ifndef DMC_NO_FILTER_MULTIPART
    } else if (strcmp(parts[1], "multipart") == 0) {
      sprintf(reply, "> Filter: multipart check %s", _prefs.multipart_check ? "on" : "off");
#endif
    } else if (strcmp(parts[1], "path") == 0) {
      strcpy(reply, FILTER_PATH_HELP);
    } else if (strcmp(parts[1], "sender") == 0 || strcmp(parts[1], "text") == 0) {
      strcpy(reply, FILTER_RULE_HELP);
#ifndef DMC_NO_FILTER_WATCH
    } else if (strcmp(parts[1], "watch") == 0) {
      strcpy(reply, FILTER_WATCH_HELP);
#endif
#ifndef DMC_NO_FILTER_ALLOW
    } else if (strcmp(parts[1], "allow") == 0) {
      strcpy(reply, FILTER_ALLOW_HELP);
#endif
#ifndef DMC_NO_FILTER_WHITELIST
    } else if (strcmp(parts[1], "whitelist") == 0) {
      strcpy(reply, FILTER_WHITELIST_HELP);
#endif
    } else if (strcmp(parts[1], "snr") == 0) {
      FilterStat::formatStatsSnr(reply, FILTER_REPLY_SIZE, _cnt, _prefs.snr_min);
#ifndef DMC_NO_FILTER_FLOW
    } else if (strcmp(parts[1], "flow") == 0) {
      formatFlow(reply);
#endif
#ifndef DMC_NO_FILTER_BIG_RULES
    } else if (strcmp(parts[1], "rules") == 0) {
      FilterStat::formatRules(reply, FILTER_REPLY_SIZE, senders(), texts(), _cnt);
#endif
#ifndef DMC_NO_FILTER_KEY
    } else if (strcmp(parts[1], "key") == 0) {
      strcpy(reply, FilterKeys::HELP);
#endif
#ifndef DMC_NO_FILTER_FORGED
    } else if (strcmp(parts[1], "forged") == 0) {
      strcpy(reply, FILTER_FORGED_HELP);
#endif
#ifndef DMC_NO_FILTER_AIR
    } else if (strcmp(parts[1], "air") == 0) {
      formatAir(reply);
#endif
#ifndef DMC_NO_FILTER_AGE
    } else if (strcmp(parts[1], "age") == 0) {
      FilterStat::formatStatsAge(reply, FILTER_REPLY_SIZE, _cnt, _prefs.age_mins,
                                 MessageAge::clockSet(_rtc->getCurrentTime()));
#endif
    } else {
      strcpy(reply, "> Filter: command error");
    }
  }

  if (n >= 3) {

    // help <group>; an unknown group gets the top-level help
    if (strcmp(parts[1], "help") == 0) {
      strcpy(reply, FILTER_HELP);
      for (const FilterHelpGroup& g : FILTER_HELP_GROUPS) {
        if (strcmp(parts[2], g.name) == 0) {
          strcpy(reply, g.text);
          break;
        }
      }

    // stats
    } else if (strcmp(parts[1], "stats") == 0) {
      if (strcmp(parts[2], "hops") == 0) {
        FilterStat::formatStatsHops(reply, FILTER_REPLY_SIZE, _cnt, _prefs.payload_prefs);
      } else if (strcmp(parts[2], "rate") == 0) {
        FilterStat::formatStatsRate(reply, FILTER_REPLY_SIZE, _cnt, _prefs.payload_prefs);
      } else if (strcmp(parts[2], "hash") == 0) {
        FilterStat::formatStatsHash(reply, FILTER_REPLY_SIZE, _cnt);
      } else if (strcmp(parts[2], "channel") == 0) {
        listChannelNames(reply, FILTER_REPLY_SIZE, true);
      } else if (strcmp(parts[2], "malformed") == 0) {
        FilterStat::formatStatsMalformed(reply, FILTER_REPLY_SIZE, _cnt);
      } else if (strcmp(parts[2], "top") == 0) {
        FilterStat::formatStatsTop(reply, FILTER_REPLY_SIZE, _cnt);
      } else if (strcmp(parts[2], "advert") == 0) {
        FilterStat::formatStatsAdvert(reply, FILTER_REPLY_SIZE, _cnt, _prefs.advert_hours,
                                      _advert.getCount(), _advert.getCapacity());
#ifndef DMC_NO_FILTER_ADVERT_TIME
        // the timestamp check on its own line; the line above stays as it was for parsers
        size_t used = strlen(reply);
        snprintf(reply + used, FILTER_REPLY_SIZE - used, "\n> Advert time: %s, skew %um, replay %lu, future %lu",
                 _prefs.advert_time ? "on" : "off", (unsigned)_prefs.advert_skew_mins,
                 (unsigned long)_chk.adv_replay, (unsigned long)_chk.adv_future);
#endif
      } else if (strcmp(parts[2], "path") == 0) {
        FilterStat::formatPathList(reply, FILTER_REPLY_SIZE, _paths, &_cnt, FILTER_PATH_REPEATER);
#ifndef DMC_NO_FILTER_PATH_FIRST
        if (_prefs.path_first > 0) {
          // a second line, so the first reads as before
          size_t len = strlen(reply);
          snprintf(reply + len, FILTER_REPLY_SIZE - len, "\n  First %u hop%s: relayed %lu with a match further on",
                   (unsigned)_prefs.path_first, _prefs.path_first == 1 ? "" : "s", (unsigned long)_cnt.path_later);
        }
#endif
#ifndef DMC_NO_FILTER_AIR
      } else if (strcmp(parts[2], "air") == 0 && n >= 4 && strcmp(parts[3], "gate") == 0) {
        formatAirGateStats(reply);
#endif
      } else if (strcmp(parts[2], "air") == 0) {
        FilterStat::formatStatsAir(reply, FILTER_REPLY_SIZE, _cnt);
#ifndef DMC_NO_FILTER_BIG_RULES
      } else if (n >= 4 && strcmp(parts[2], "sender") == 0) {
        FilterStat::formatRulePage(reply, FILTER_REPLY_SIZE, senders(), FILTER_SENDER_RULES, _cnt.sender_slot,
                                   _cnt.sender_pass, cliNumber(parts[3], 1));
      } else if (n >= 4 && strcmp(parts[2], "text") == 0) {
        FilterStat::formatRulePage(reply, FILTER_REPLY_SIZE, texts(), FILTER_TEXT_RULES, _cnt.text_slot,
                                   _cnt.text_pass, cliNumber(parts[3], 1));
#endif
      } else if (strcmp(parts[2], "sender") == 0) {
        FilterStat::formatRuleList(reply, FILTER_REPLY_SIZE, senders(), FILTER_SENDER_RULES, _cnt.sender_slot, _cnt.sender_pass);
      } else if (strcmp(parts[2], "text") == 0) {
        FilterStat::formatRuleList(reply, FILTER_REPLY_SIZE, texts(), FILTER_TEXT_RULES, _cnt.text_slot, _cnt.text_pass);
#ifndef DMC_NO_FILTER_AGE
      } else if (strcmp(parts[2], "age") == 0) {
        FilterStat::formatStatsAge(reply, FILTER_REPLY_SIZE, _cnt, _prefs.age_mins,
                                   MessageAge::clockSet(_rtc->getCurrentTime()));
#endif
#ifndef DMC_NO_FILTER_ALLOW
      } else if (strcmp(parts[2], "allow") == 0) {
        listAllow(reply, FILTER_REPLY_SIZE, true);
#endif
      } else if (strcmp(parts[2], "snr") == 0) {
        FilterStat::formatStatsSnr(reply, FILTER_REPLY_SIZE, _cnt, _prefs.snr_min);
      } else if (strcmp(parts[2], "loop") == 0) {
        FilterStat::formatStatsLoop(reply, FILTER_REPLY_SIZE, _cnt, _prefs.loop_check);
#ifndef DMC_NO_FILTER_WHITELIST
      } else if (strcmp(parts[2], "whitelist") == 0) {
        FilterStat::formatStatsWhitelist(reply, FILTER_REPLY_SIZE, _cnt, _prefs.whitelist_enabled, whitelistCount());
        if (_prefs.whitelist_enabled && _prefs.whitelist_limit > 0) {
          // a second line, so the first reads as before
          const ChannelBudget::Stats& st = _budget.stats();
          size_t len = strlen(reply);
          snprintf(reply + len, FILTER_REPLY_SIZE - len, "\n  Limit %u/day: passed %lu, over %lu, blocked %d",
                   (unsigned)_prefs.whitelist_limit, (unsigned long)st.passed, (unsigned long)st.over,
                   _budget.blockedCount(_prefs.whitelist_limit));
        }
#endif
#ifndef DMC_NO_FILTER_UNSCOPED
      } else if (strcmp(parts[2], "unscoped") == 0) {
        FilterChecks::formatStatsUnscoped(reply, FILTER_REPLY_SIZE, _chk, _prefs.unscoped_hops);
#endif
#ifndef DMC_NO_FILTER_MULTIPART
      } else if (strcmp(parts[2], "multipart") == 0) {
        FilterChecks::formatStatsMultipart(reply, FILTER_REPLY_SIZE, _chk, _prefs.multipart_check);
#endif
#ifndef DMC_NO_FILTER_FLOW
      } else if (strcmp(parts[2], "flow") == 0) {
        formatFlowStats(reply);
#endif
#ifndef DMC_NO_FILTER_KEY
      } else if (strcmp(parts[2], "key") == 0) {
        FilterKeys::formatList(reply, FILTER_REPLY_SIZE, _prefs.key_rules, FILTER_KEY_COUNT, &_keys,
                               n >= 4 ? cliNumber(parts[3], 1) : 1);
#endif
#ifndef DMC_NO_FILTER_FORGED
      } else if (strcmp(parts[2], "forged") == 0) {
        formatForgedStats(reply);
#endif
#ifndef DMC_NO_FILTER_FLOW
      } else if (strcmp(parts[2], "sweep") == 0) {
        const FlowGuardPrefs& g = _prefs.guard;
        snprintf(reply, FILTER_REPLY_SIZE, "sweep %s, keys %d/%d, drops %lu", g.sweep_targets ? "on" : "off",
                 _guard.sweepTracked(g.sweep_mins, millis()), SWEEP_SLOTS, (unsigned long)_guard.sweepDrops());
      } else if (strcmp(parts[2], "dead") == 0) {
        uint32_t now = millis();
        snprintf(reply, FILTER_REPLY_SIZE, "dead %s, flows %d/%d, held %d, drops %lu, revived %lu",
                 _prefs.guard.dead_requests ? "on" : "off", _guard.deadTracked(now), DEAD_SLOTS, _guard.deadHeld(now),
                 (unsigned long)_guard.deadDrops(), (unsigned long)_guard.deadCleared());
#endif
      } else {
        strcpy(reply, FILTER_STATS_HELP);
      }

#ifndef DMC_NO_FILTER_FLOW
    // per-flow limiter
    } else if (strcmp(parts[1], "flow") == 0) {
      handleFlowCommand(fs, parts, n, reply);
#endif

#ifndef DMC_NO_FILTER_KEY
    // full-key rules
    } else if (strcmp(parts[1], "key") == 0) {
      handleKeyCommand(fs, parts, n, reply);
#endif

#ifndef DMC_NO_FILTER_FORGED
    // made-up hops
    } else if (strcmp(parts[1], "forged") == 0) {
      handleForgedCommand(fs, parts, n, reply);
#endif

#ifndef DMC_NO_FILTER_AIR
    // airtime per neighbour
    } else if (strcmp(parts[1], "air") == 0) {
      handleAirCommand(fs, parts, n, reply);
#endif

    // hops
    } else if (strcmp(parts[1], "hops") == 0) {

#ifndef DMC_NO_FILTER_UNSCOPED
      if (strcmp(parts[2], "unscoped") == 0) {
        if (n == 3) {
          FilterChecks::formatUnscopedList(reply, FILTER_REPLY_SIZE, _prefs.unscoped_hops);
        } else if (n == 5) {
          long type = cliNumber(parts[3]);
          uint8_t max;
          if (type < 0 || type >= PAYLOAD_TYPE_COUNT) {
            strcpy(reply, "> Filter: error <type> range is 0-11");
          } else if (!FilterChecks::parseUnscopedMax(parts[4], &max)) {
            strcpy(reply, "> Filter: error <max_hops> range is 0-64, or off");
          } else {
            _prefs.unscoped_hops[type] = max;
            save(fs);
            strcpy(reply, "> Filter: OK");
          }
        } else {
          strcpy(reply, FILTER_HOPS_UNSCOPED_ERR);
        }
      } else
#endif
      if (n == 4) {
        long type = cliNumber(parts[2]);
        long count = cliNumber(parts[3]);

        if (type < 0 || type >= PAYLOAD_TYPE_COUNT) {
          strcpy(reply, "> Filter: error <type> range is 0-11");
        } else if (count < 0 || count > 64) {
          strcpy(reply, "> Filter: error <max_hops> range is 0-64");
        } else {
          _prefs.payload_prefs[type].hops_max = (uint8_t)count;
          save(fs);
          strcpy(reply, "> Filter: OK");
        }
      } else {
        strcpy(reply, "> Filter: syntax error 'filter hops <type> <max_hops>'");
      }

    // rate
    } else if (strcmp(parts[1], "rate") == 0) {

      if (n == 5 || n == 6) {
        long type = cliNumber(parts[2]);
        long limit = cliNumber(parts[3]);
        long secs = cliNumber(parts[4], LONG_MIN);           // LONG_MIN: not a number
        long soft = (n == 6) ? cliNumber(parts[5]) : 0;   // omitted -> hard cutoff

        if (type < 0 || type >= PAYLOAD_TYPE_COUNT) {
          strcpy(reply, "> Filter: error <type> range is 0-11");
        } else if (limit < 0 || limit > 65535 || soft < 0 || soft > 65535) {
          strcpy(reply, "> Filter: error <limit> and <soft> range is 0-65535");
        } else if (secs == LONG_MIN) {
          strcpy(reply, "> Filter: syntax error 'filter rate <type> <limit> <secs> [soft]'");
        } else if (secs < 0) {
          strcpy(reply, "> Filter: error <secs> must not be negative");
        } else if (soft != 0 && soft >= limit) {
          strcpy(reply, "> Filter: error <soft> must be less than <limit>");
        } else {
          _prefs.payload_prefs[type].rate_limit = (uint16_t)limit;
          _prefs.payload_prefs[type].rate_secs = (uint32_t)secs;
          _prefs.soft_limit[type] = (uint16_t)soft;
          _limiters[type].init((uint16_t)limit, (uint32_t)secs, (uint16_t)soft);
          save(fs);
          strcpy(reply, "> Filter: OK");
        }
      } else {
        strcpy(reply, "> Filter: syntax error 'filter rate <type> <limit> <secs> [soft]'");
      }

    // channel
    } else if (strcmp(parts[1], "channel") == 0) {

      if (strcmp(parts[2], "list") == 0) {
        listChannelNames(reply, FILTER_REPLY_SIZE);
      } else if (n >= 5 && strcmp(parts[2], "add") == 0 && strcmp(parts[3], "hash") == 0) {
        if (!validChannelName(parts[4])) {
          strcpy(reply, FILTER_CHANNEL_NAME_ERR);
        } else if (addChannel(parts[4], true)) {
          snprintf(reply, FILTER_REPLY_SIZE, "> Filter: channel %s added (hash only)", parts[4]);
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else if (n >= 4 && strcmp(parts[2], "add") == 0) {
        if (!validChannelName(parts[3])) {
          strcpy(reply, FILTER_CHANNEL_NAME_ERR);   // also catches "add hash" without a name
        } else if (addChannel(parts[3])) {
          sprintf(reply, "> Filter: channel %s added", parts[3]);
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else if (n >= 4 && strcmp(parts[2], "remove") == 0) {
        if (removeChannel(parts[3])) {
          sprintf(reply, "> Filter: channel %s removed", parts[3]);
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else {
        strcpy(reply, "> Filter: syntax error 'filter channel [list | add [hash] | remove] <#name | Public>'");
      }

#ifndef DMC_NO_FILTER_WHITELIST
    // whitelist
    } else if (strcmp(parts[1], "whitelist") == 0) {
      if (strcmp(parts[2], "on") == 0) {
        _prefs.whitelist_enabled = true;
        strcpy(reply, whitelistCount() > 0 ? "> Filter: whitelist on" : "> Filter: whitelist on (empty, no effect)");
        save(fs);
      } else if (strcmp(parts[2], "off") == 0) {
        _prefs.whitelist_enabled = false;
        strcpy(reply, "> Filter: whitelist off");
        save(fs);
      } else if (strcmp(parts[2], "list") == 0) {
        listWhitelist(reply, FILTER_REPLY_SIZE);
      } else if (strcmp(parts[2], "limit") == 0) {
        whitelistLimitCommand(fs, parts, n, reply);
      } else if (strcmp(parts[2], "add") == 0 && n >= 4) {
        bool hash_only = n >= 5 && strcmp(parts[3], "hash") == 0;
        const char* name = hash_only ? parts[4] : parts[3];
        uint8_t byte = 0;
        if (!validChannelName(name) && !parseHashByte(name, &byte)) {
          strcpy(reply, FILTER_WHITELIST_NAME_ERR);   // also catches "add hash" without a name
        } else if (addWhitelist(name, hash_only)) {
          char shown[4];
          if (!validChannelName(name)) snprintf(shown, sizeof(shown), "%02X", (unsigned)byte);
          snprintf(reply, FILTER_REPLY_SIZE, "> Filter: whitelist %s added%s", validChannelName(name) ? name : shown,
                   hash_only || !validChannelName(name) ? " (hash only)" : "");
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else if (strcmp(parts[2], "remove") == 0 && n >= 4) {
        uint8_t byte = 0;
        char shown[4];
        const char* name = parts[3];
        if (!validChannelName(name) && parseHashByte(name, &byte)) {
          snprintf(shown, sizeof(shown), "%02X", (unsigned)byte);
          name = shown;
        }
        if (removeWhitelist(name)) {
          snprintf(reply, FILTER_REPLY_SIZE, "> Filter: whitelist %s removed", name);
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else {
        strcpy(reply, FILTER_WHITELIST_HELP);
      }
#endif

    // hash
    } else if (strcmp(parts[1], "hash") == 0) {
      long count = cliNumber(parts[2]);
      if (count < 1 || count > 3) {
          strcpy(reply, "> Filter: error hash bytes range is 1-3");
      } else {
        _prefs.minimal_hash_bytes = (uint8_t)count;
        save(fs);
        strcpy(reply, "> Filter: OK");
      }

    // malformed
    } else if (strcmp(parts[1], "malformed") == 0) {
      if (strcmp(parts[2], "on") == 0) {
        _prefs.filter_malformed = true;
        strcpy(reply, "> Filter: malformed scan on");
        save(fs);
      } else if (strcmp(parts[2], "off") == 0) {
        _prefs.filter_malformed = false;
        strcpy(reply, "> Filter: malformed scan off");
        save(fs);
      } else {
        strcpy(reply, "> Filter: syntax error 'filter malformed <on | off>'");
      }

    // dryrun
    } else if (strcmp(parts[1], "dryrun") == 0) {
      if (strcmp(parts[2], "on") == 0) {
        _prefs.dryrun = true;
        strcpy(reply, "> Filter: dry-run on");
        save(fs);
      } else if (strcmp(parts[2], "off") == 0) {
        _prefs.dryrun = false;
        strcpy(reply, "> Filter: dry-run off");
        save(fs);
      } else {
        strcpy(reply, "> Filter: syntax error 'filter dryrun <on | off>'");
      }

    // loop
    } else if (strcmp(parts[1], "loop") == 0) {
      if (strcmp(parts[2], "on") == 0 || strcmp(parts[2], "off") == 0) {
        _prefs.loop_check = strcmp(parts[2], "on") == 0;
        sprintf(reply, "> Filter: loop check %s", _prefs.loop_check ? "on" : "off");
        save(fs);
      } else {
        strcpy(reply, "> Filter: syntax error 'filter loop <on | off>'");
      }

#ifndef DMC_NO_FILTER_MULTIPART
    // multipart
    } else if (strcmp(parts[1], "multipart") == 0) {
      if (strcmp(parts[2], "on") == 0 || strcmp(parts[2], "off") == 0) {
        _prefs.multipart_check = strcmp(parts[2], "on") == 0;
        sprintf(reply, "> Filter: multipart check %s", _prefs.multipart_check ? "on" : "off");
        save(fs);
      } else {
        strcpy(reply, "> Filter: syntax error 'filter multipart <on | off>'");
      }
#endif

    // advert
    } else if (strcmp(parts[1], "advert") == 0) {
      if (strcmp(parts[2], "clear") == 0) {
        _advert.clear();
#ifndef DMC_NO_FILTER_ADVERT_TIME
        _advtime.clear();
#endif
        strcpy(reply, "> Filter: advert cache cleared");
#ifndef DMC_NO_FILTER_ADVERT_TIME
      } else if (strcmp(parts[2], "time") == 0) {
        uint16_t skew;
        if (n == 3) {
          sprintf(reply, "> Filter: advert time %s, skew %um (cache %d/%d)", _prefs.advert_time ? "on" : "off",
                  (unsigned)_prefs.advert_skew_mins, _advtime.getCount(), _advtime.getCapacity());
        } else if (strcmp(parts[3], "on") == 0 || strcmp(parts[3], "off") == 0) {
          _prefs.advert_time = strcmp(parts[3], "on") == 0;
          sprintf(reply, "> Filter: advert time %s", _prefs.advert_time ? "on" : "off");
          save(fs);
        } else if (AdvertTime::parseSkew(parts[3], &skew)) {
          _prefs.advert_skew_mins = skew;
          save(fs);
          strcpy(reply, "> Filter: OK");
        } else {
          strcpy(reply, "> Filter: error 'filter advert time <on | off | skew minutes 1-10080>'");
        }
#endif
      } else {
        // "off" like `filter age` and `filter snr`; atol() happened to read it as 0
        long hours = strcmp(parts[2], "off") == 0 ? 0 : cliNumber(parts[2]);
        if (hours < 0 || hours > ADVERT_MAX_HOURS) {
          strcpy(reply, "> Filter: error <hours> range is 0-720");
        } else {
          _prefs.advert_hours = (uint16_t)hours;
          _advert.setWindowHours(_prefs.advert_hours);
          save(fs);
          strcpy(reply, "> Filter: OK");
        }
      }

    // minimum SNR
    } else if (strcmp(parts[1], "snr") == 0) {
      int8_t q;
      if (!SnrGate::parse(parts[2], &q)) {
        strcpy(reply, "> Filter: error <dB> range is -30 to 20, or off");
      } else {
        _prefs.snr_min = q;
        save(fs);
        strcpy(reply, "> Filter: OK");
      }

#ifndef DMC_NO_FILTER_AGE
    // message age
    } else if (strcmp(parts[1], "age") == 0) {
      uint16_t mins;
      if (!MessageAge::parseMins(parts[2], &mins)) {
        strcpy(reply, "> Filter: error <minutes> range is 1-10080, or off");
      } else {
        _prefs.age_mins = mins;
        save(fs);
        strcpy(reply, "> Filter: OK");
      }
#endif

    // path
    } else if (strcmp(parts[1], "path") == 0) {
      char hex[2 * FILTER_PATH_MAX_LEN + 1];
      if (strcmp(parts[2], "list") == 0) {
        FilterStat::formatPathList(reply, FILTER_REPLY_SIZE, _paths, nullptr, FILTER_PATH_REPEATER);
#ifndef DMC_NO_FILTER_PATH_FIRST
      } else if (strcmp(parts[2], "first") == 0) {
        long first = n < 4 ? _prefs.path_first : strcmp(parts[3], "off") == 0 ? 0 : cliNumber(parts[3]);
        if (first < 0 || first > FILTER_PATH_FIRST_MAX) {
          strcpy(reply, "> Filter: error path first is 1-3 or off");
        } else {
          if (n >= 4) {
            _prefs.path_first = (uint8_t)first;
            save(fs);
          }
          formatPathFirst(reply);
        }
#endif
      } else if (n >= 4 && strcmp(parts[2], "add") == 0) {
        if (addPath(parts[3], hex)) {
          sprintf(reply, "> Filter: path %s added", hex);
          save(fs);
        } else if (hex[0] == '\0') {
          strcpy(reply, "> Filter: error path prefix is 2-8 hex digits");
        } else {
          strcpy(reply, "Failed");
        }
      } else if (n >= 4 && strcmp(parts[2], "remove") == 0) {
        if (removePath(parts[3], hex)) {
          sprintf(reply, "> Filter: path %s removed", hex);
          save(fs);
        } else if (hex[0] == '\0') {
          strcpy(reply, "> Filter: error path prefix is 2-8 hex digits");
        } else {
          strcpy(reply, "Failed");
        }
      } else {
        strcpy(reply, FILTER_PATH_HELP);
      }

    // sender / text rules: list | add <pattern> [secs] [prob] | remove <pattern>
    } else if (strcmp(parts[1], "sender") == 0 || strcmp(parts[1], "text") == 0) {
      handleRuleCommand(fs, parts, n, reply);

#ifndef DMC_NO_FILTER_WATCH
    // watch list: channels decrypted for the sender/text rules
    } else if (strcmp(parts[1], "watch") == 0) {
      if (strcmp(parts[2], "list") == 0) {
        listWatchNames(reply, FILTER_REPLY_SIZE);
      } else if (n >= 5 && strcmp(parts[2], "add") == 0) {
        // private channel: the key is stored, never echoed back
        uint8_t key[PUB_KEY_SIZE];
        int key_len = ChannelKey::parseHex(parts[4], key);
        if (key_len == 0) {
          strcpy(reply, "> Filter: error <hex key> is 32 or 64 hex digits");
        } else if (addWatch(parts[3], key, key_len)) {
          snprintf(reply, FILTER_REPLY_SIZE, "> Filter: watch %s added (private key)", parts[3]);
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
        memset(key, 0, sizeof(key));
      } else if (n >= 4 && strcmp(parts[2], "add") == 0) {
        if (!ChannelKey::isHashtagName(parts[3])) {
          strcpy(reply, FILTER_WATCH_NAME_ERR);   // without a key only a #name has one
        } else if (addWatch(parts[3])) {
          snprintf(reply, FILTER_REPLY_SIZE, "> Filter: watch %s added", parts[3]);
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else if (n >= 4 && strcmp(parts[2], "remove") == 0) {
        if (removeWatch(parts[3])) {
          sprintf(reply, "> Filter: watch %s removed", parts[3]);
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else {
        strcpy(reply, FILTER_WATCH_HELP);
      }
#endif

#ifndef DMC_NO_FILTER_ALLOW
    // allow exceptions: senders the sender/text rules let through
    } else if (strcmp(parts[1], "allow") == 0) {
      const char* chan = n >= 5 ? parts[4] : nullptr;
      if (strcmp(parts[2], "list") == 0) {
        listAllow(reply, FILTER_REPLY_SIZE, false);
      } else if (n >= 4 && strcmp(parts[2], "add") == 0) {
        if (strlen(parts[3]) > FILTER_ALLOW_LEN - 1) {
          sprintf(reply, "> Filter: error <sender> max %u chars", (unsigned)(FILTER_ALLOW_LEN - 1));
        } else if (!FilterRules::validPattern(parts[3])) {
          strcpy(reply, FILTER_PATTERN_ERR);
        } else if (addAllow(parts[3], chan)) {
          snprintf(reply, FILTER_REPLY_SIZE, "> Filter: allow %s on %s added", parts[3], chan ? chan : "any");
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else if (n >= 4 && strcmp(parts[2], "remove") == 0) {
        if (removeAllow(parts[3], chan)) {
          snprintf(reply, FILTER_REPLY_SIZE, "> Filter: allow %s on %s removed", parts[3], chan ? chan : "any");
          save(fs);
        } else {
          strcpy(reply, "Failed");
        }
      } else {
        strcpy(reply, FILTER_ALLOW_HELP);
      }
#endif
    } else {
      strcpy(reply, "> Filter: command error");
    }
  }
}

// ---- sender / text rules -------------------------------------------------------

bool Filter::addSenderRule(const char* name, uint16_t secs, uint8_t prob) {
  return FilterRules::addRule(senders(), FILTER_SENDER_RULES, name, secs, prob);
}

bool Filter::removeSenderRule(const char* name) {
  int i = FilterRules::removeRule(senders(), FILTER_SENDER_RULES, name);
  if (i < 0) return false;
  _sender_last[i] = 0;
  FilterStat::forgetEmptyRules(senders(), FILTER_SENDER_RULES, _cnt.sender_slot, _cnt.sender_pass);
  return true;
}

bool Filter::addTextRule(const char* text, uint16_t secs, uint8_t prob) {
  return FilterRules::addRule(texts(), FILTER_TEXT_RULES, text, secs, prob);
}

bool Filter::removeTextRule(const char* text) {
  int i = FilterRules::removeRule(texts(), FILTER_TEXT_RULES, text);
  if (i < 0) return false;
  _text_last[i] = 0;
  FilterStat::forgetEmptyRules(texts(), FILTER_TEXT_RULES, _cnt.text_slot, _cnt.text_pass);
  return true;
}

void Filter::clearRules(bool sender) {
  if (sender) {
    memset(senders(), 0, FILTER_SENDER_RULES * sizeof(SenderRule));
    memset(_sender_last, 0, sizeof(_sender_last));
  } else {
    memset(texts(), 0, FILTER_TEXT_RULES * sizeof(TextRule));
    memset(_text_last, 0, sizeof(_text_last));
  }
}

// `filter sender|text ...` with at least one argument (n >= 3).
void Filter::handleRuleCommand(FILESYSTEM* fs, const char** parts, int n, char* reply) {
  const bool is_sender = strcmp(parts[1], "sender") == 0;
  if (strcmp(parts[2], "list") == 0) {
#ifndef DMC_NO_FILTER_BIG_RULES
    if (n >= 4) {   // a page; without a number the reply is the one from before there were pages
      long from = cliNumber(parts[3], 1);
      if (is_sender) FilterStat::formatRulePage(reply, FILTER_REPLY_SIZE, senders(), FILTER_SENDER_RULES, nullptr, nullptr, from);
      else FilterStat::formatRulePage(reply, FILTER_REPLY_SIZE, texts(), FILTER_TEXT_RULES, nullptr, nullptr, from);
      return;
    }
#endif
    if (is_sender) FilterStat::formatRuleList(reply, FILTER_REPLY_SIZE, senders(), FILTER_SENDER_RULES, nullptr, nullptr);
    else FilterStat::formatRuleList(reply, FILTER_REPLY_SIZE, texts(), FILTER_TEXT_RULES, nullptr, nullptr);
#ifndef DMC_NO_FILTER_BIG_RULES
  } else if (strcmp(parts[2], "clear") == 0) {
    clearRules(is_sender);
    if (is_sender) FilterStat::forgetEmptyRules(senders(), FILTER_SENDER_RULES, _cnt.sender_slot, _cnt.sender_pass);
    else FilterStat::forgetEmptyRules(texts(), FILTER_TEXT_RULES, _cnt.text_slot, _cnt.text_pass);
    if (saveRules(fs, is_sender)) sprintf(reply, "> Filter: %s rules cleared", parts[1]);
    else strcpy(reply, FILTER_RULES_SAVE_ERR);
#endif
  } else if (n >= 4 && strcmp(parts[2], "add") == 0) {
    uint16_t secs;
    uint8_t prob;
    size_t max_len = is_sender ? FILTER_SENDER_LEN - 1 : FILTER_TEXT_LEN - 1;
    if (strlen(parts[3]) > max_len) {
      sprintf(reply, "> Filter: error <pattern> max %u chars", (unsigned)max_len);
    } else if (!FilterRules::validPattern(parts[3])) {
      strcpy(reply, FILTER_PATTERN_ERR);
    } else if (!FilterRules::parseArgs(n >= 5 ? parts[4] : nullptr, n >= 6 ? parts[5] : nullptr, &secs, &prob)) {
      strcpy(reply, FILTER_RULE_ARGS_ERR);
    } else if (!(is_sender ? addSenderRule(parts[3], secs, prob) : addTextRule(parts[3], secs, prob))) {
      strcpy(reply, "Failed");
    } else if (!saveRules(fs, is_sender)) {
      // a rule that is gone after a reboot is worse than none: take it back
      if (is_sender) removeSenderRule(parts[3]); else removeTextRule(parts[3]);
      strcpy(reply, FILTER_RULES_SAVE_ERR);
    } else {
      sprintf(reply, "> Filter: %s %s added", parts[1], parts[3]);
    }
  } else if (n >= 4 && strcmp(parts[2], "remove") == 0) {
    if (!(is_sender ? removeSenderRule(parts[3]) : removeTextRule(parts[3]))) {
      strcpy(reply, "Failed");
    } else if (!saveRules(fs, is_sender)) {
      strcpy(reply, FILTER_RULES_SAVE_ERR);
    } else {
      sprintf(reply, "> Filter: %s %s removed", parts[1], parts[3]);
    }
  } else {
    strcpy(reply, FILTER_RULE_HELP);
  }
}

bool Filter::hasContentRules(void) const {
  return FilterRules::anyRule(getSenderRules(), FILTER_SENDER_RULES) ||
         FilterRules::anyRule(getTextRules(), FILTER_TEXT_RULES);
}

// Decrypts a group text with the first watched channel that has its hash byte
// and whose MAC checks out. Every match is tried: two watched channels may
// share a hash byte, and one may share Public's. Returns the plaintext length,
// 0 when no watched key opens it.
int Filter::decryptWatched(const mesh::Packet* packet, uint8_t channel_hash, uint8_t* data) const {
  for (int i = 0; i < FILTER_WATCH_COUNT; i++) {
    const FilterChannel& ch = _prefs.watch_channels[i];
    if (ch.name[0] == '\0' || ch.channel.hash[0] != channel_hash) continue;
    int len = mesh::Utils::MACThenDecrypt(ch.channel.secret, data, &packet->payload[PATH_HASH_SIZE],
                                          packet->payload_len - PATH_HASH_SIZE);
    if (len > 0) return len;
  }
  return 0;
}

// Without a key the channel is a #name one whose key is derived from the name;
// with one (16 or 32 bytes) it is a private channel known only by its PSK, and
// `name` is just its label.
bool Filter::addWatch(const char* name, const uint8_t* key, int key_len) {
  if (name == nullptr || name[0] == '\0' || strlen(name) >= sizeof(FilterChannel::name)) return false;
  if (strcmp(name, "Public") == 0) return false;   // always watched
  if (key != nullptr && key_len != 16 && key_len != 32) return false;

  int free_slot = -1;
  for (int i = 0; i < FILTER_WATCH_COUNT; i++) {
    FilterChannel& ch = _prefs.watch_channels[i];
    if (ch.name[0] == '\0') {
      if (free_slot < 0) free_slot = i;
    } else if (strcmp(ch.name, name) == 0) {
      return false;
    }
  }
  if (free_slot < 0) return false;

  FilterChannel& ch = _prefs.watch_channels[free_slot];
  ch = FilterChannel();
  strncpy(ch.name, name, sizeof(ch.name) - 1);
  ch.name[sizeof(ch.name) - 1] = '\0';
  if (key != nullptr) {
    memcpy(ch.channel.secret, key, key_len);
    mesh::Utils::sha256(ch.channel.hash, sizeof(ch.channel.hash), ch.channel.secret, key_len);
    _prefs.watch_keylen[free_slot] = (uint8_t)key_len;
  } else {
    getChannelHash(name, &ch.channel);
    _prefs.watch_keylen[free_slot] = 0;
  }
  return true;
}

bool Filter::removeWatch(const char* name) {
  if (name == nullptr || name[0] == '\0') return false;
  for (int i = 0; i < FILTER_WATCH_COUNT; i++) {
    FilterChannel& ch = _prefs.watch_channels[i];
    if (strcmp(ch.name, name) == 0) {
      ch = FilterChannel();   // wipes a private key too, so the next save drops it
      _prefs.watch_keylen[i] = 0;
      return true;
    }
  }
  return false;
}

void Filter::listWatchNames(char* out_buf, size_t out_size) {
  if (out_buf == nullptr || out_size == 0) return;

  FilterStat::Buf b(out_buf, out_size);
  char channel_hex[4];

  b.add("Public (11)");
  for (int i = 0; i < FILTER_WATCH_COUNT; i++) {
    const FilterChannel& ch = _prefs.watch_channels[i];
    if (ch.name[0] == '\0') continue;
    mesh::Utils::toHex(channel_hex, ch.channel.hash, 1);
    b.add(",%s (%s%s)", ch.name, channel_hex, _prefs.watch_keylen[i] ? " key" : "");   // never the key itself
  }
  b.markTruncated("..");
}

// ---- allow exceptions ----------------------------------------------------------

// The hash byte of a channel named on the CLI: Public, a watch list entry
// (which covers private channels by their label), or any #name.
bool Filter::resolveChannel(const char* name, uint8_t* hash) const {
  if (name == nullptr || name[0] == '\0') return false;
  if (strcmp(name, "Public") == 0) {
    *hash = PUBLIC_CHANNEL_HASH;
    return true;
  }
  for (int i = 0; i < FILTER_WATCH_COUNT; i++) {
    const FilterChannel& ch = _prefs.watch_channels[i];
    if (ch.name[0] != '\0' && strcmp(ch.name, name) == 0) {
      *hash = ch.channel.hash[0];
      return true;
    }
  }
  if (name[0] == '#') {
    mesh::GroupChannel gc;
    getChannelHash(name, &gc);
    *hash = gc.hash[0];
    return true;
  }
  return false;
}

// `channel` nullptr or "any": every channel the rules read.
bool Filter::addAllow(const char* sender, const char* channel) {
  bool any = channel == nullptr || strcmp(channel, "any") == 0;
  uint8_t hash = 0;
  if (!any && !resolveChannel(channel, &hash)) return false;
  return FilterRules::addAllow(_prefs.allow_rules, FILTER_ALLOW_COUNT, sender, hash, any);
}

bool Filter::removeAllow(const char* sender, const char* channel) {
  bool any = channel == nullptr || strcmp(channel, "any") == 0;
  uint8_t hash = 0;
  if (!any && !resolveChannel(channel, &hash)) return false;
  int i = FilterRules::removeAllow(_prefs.allow_rules, FILTER_ALLOW_COUNT, sender, hash, any);
  if (i < 0) return false;
  _cnt.allow_slot[i] = 0;
  return true;
}

// `filter allow list`: "Alice@Public,Bob*@any"; `filter stats allow` adds how
// often each exception let a message past the rules. A channel no longer on
// the watch list shows as its hash byte.
void Filter::listAllow(char* out_buf, size_t out_size, bool with_counts) {
  if (out_buf == nullptr || out_size == 0) return;

  FilterStat::Buf b(out_buf, out_size);
  int listed = 0;

  for (int i = 0; i < FILTER_ALLOW_COUNT; i++) {
    const AllowRule& r = _prefs.allow_rules[i];
    if (r.name[0] == '\0') continue;

    char chan_buf[8];
    const char* chan = "any";
    if (!r.any) {
      if (r.channel == PUBLIC_CHANNEL_HASH) {
        chan = "Public";
      } else {
        snprintf(chan_buf, sizeof(chan_buf), "(%02X)", (unsigned)r.channel);
        chan = chan_buf;
        for (int w = 0; w < FILTER_WATCH_COUNT; w++) {
          const FilterChannel& ch = _prefs.watch_channels[w];
          if (ch.name[0] != '\0' && ch.channel.hash[0] == r.channel) {
            chan = ch.name;
            break;
          }
        }
      }
    }

    if (listed > 0) b.add(with_counts ? ", " : ",");
    if (with_counts) {
      b.add("%s@%s: %lu", r.name, chan, (unsigned long)_cnt.allow_slot[i]);
    } else {
      b.add("%s@%s", r.name, chan);
    }
    listed++;
  }

  if (listed == 0) {
    b.add("None");
    return;
  }
  b.markTruncated("..");
}

void Filter::formatResponse(char *reply, ResponseType rtype) {
  FilterStat::Buf b(reply, FILTER_REPLY_SIZE);

  b.add(rtype == ResponseType::HOPS ? "[TYPE: MAX_HOPS]" : "[TYPE: LIMIT,SECS,SOFT]");

  for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; ++i) {
    if (rtype == ResponseType::HOPS) {
      b.add("\n%02u: %u", (unsigned)i, (unsigned)_prefs.payload_prefs[i].hops_max);
    } else {
      b.add("\n%02u: %u,%lu,%u",
            (unsigned)i,
            (unsigned)_prefs.payload_prefs[i].rate_limit,
            (unsigned long)_prefs.payload_prefs[i].rate_secs,
            (unsigned)_prefs.soft_limit[i]);
    }
  }
  b.markTruncated("..");
}

// Adding a channel that is already on the list switches its match mode. A name
// that does not fit the slot is refused: load() derives the key from the stored
// name, so a cut-off name would block another channel after a reboot.
bool Filter::addChannel(const char* name, bool hash_only) {
  if (!validChannelName(name) || strlen(name) >= sizeof(FilterChannel::name)) return false;

  int free_slot = -1;
  for (int i=0; i<FILTER_CHANNEL_COUNT; i++) {
    FilterChannel &ch = _prefs.filter_channels[i];
    if (ch.name[0] == '\0') {
      if (free_slot < 0) free_slot = i;
    } else if (strncmp(ch.name, name, sizeof(ch.name)-1) == 0) {
      _prefs.channel_hash_only[i] = hash_only;
      return true;
    }
  }
  if (free_slot < 0) return false;

  FilterChannel &ch = _prefs.filter_channels[free_slot];
  strncpy(ch.name, name, sizeof(ch.name)-1);
  getChannelHash(name, &ch.channel);
  _prefs.channel_hash_only[free_slot] = hash_only;
  return true;
}

bool Filter::removeChannel(const char* name) {
  if (name == nullptr || name[0] == '\0') return false;

  for (int i=0; i<FILTER_CHANNEL_COUNT; i++) {
    FilterChannel &ch = _prefs.filter_channels[i];
    if (strcmp(ch.name, name) == 0) {
      ch.name[0] = '\0';
      _prefs.channel_hash_only[i] = 0;
      _cnt.channel_slot[i] = 0;   // the next channel added here starts from zero
      return true;
    }
  }
  return false;
}

// `formatted` receives the canonical upper-case prefix, or "" when `hex` did
// not parse, so the caller can tell a bad prefix from a full or missing slot.
void Filter::formatPathFirst(char* reply) const {
  if (_prefs.path_first == 0) {
    strcpy(reply, "> Filter: path match any hop");
  } else {
    sprintf(reply, "> Filter: path match first %u hop%s", (unsigned)_prefs.path_first, _prefs.path_first == 1 ? "" : "s");
  }
}

bool Filter::addPath(const char* hex, char* formatted) {
  if (!FilterPath::add(_paths, FILTER_PATH_REPEATER, hex, formatted)) return false;
  storePaths();
  return true;
}

bool Filter::removePath(const char* hex, char* formatted) {
  if (!FilterPath::remove(_paths, FILTER_PATH_REPEATER, hex, formatted)) return false;
  storePaths();
  FilterStat::forgetEmptyPaths(_cnt, _paths, FILTER_PATH_REPEATER);
  return true;
}

// Public, or a hashtag channel: any other name derives a key no app uses.
bool Filter::validChannelName(const char* name) {
  return name != nullptr && (strcmp(name, "Public") == 0 || ChannelKey::isHashtagName(name));
}

bool Filter::getChannelHash(const char* name, mesh::GroupChannel* gc) {
  if (name == nullptr || name[0] == '\0' || gc == nullptr) return false;

  // get channel secret
  memset(gc->secret, 0, PUB_KEY_SIZE);
  if (strcmp(name, "Public") == 0) {
    memcpy(gc->secret, PUBLIC_CHANNEL_SECRET, PUB_KEY_SIZE);
  } else {
    mesh::Utils::sha256(gc->secret, 16, (const uint8_t*)name, strlen(name));
  }

  // get channel hash
  mesh::Utils::sha256(gc->hash, sizeof(gc->hash), gc->secret, 16);
  return true;
}

// "Public (11),#name (AB hash)", shared by the block list and the whitelist.
// `counts` nullptr: no per-entry counts.
static void listChannels(char *out_buf, size_t out_size, const FilterChannel *channels,
                         const uint8_t *hash_only, int count, const uint32_t *counts) {
    if (out_buf == nullptr || out_size == 0) return;

    FilterStat::Buf b(out_buf, out_size);
    char channel_hex[4];
    int listed = 0;

    for (int i=0; i<count; i++) {
        const char *name = channels[i].name;
        if (name[0] == '\0') continue;

        mesh::Utils::toHex(channel_hex, channels[i].channel.hash, 1);
        const char *mode = hash_only[i] ? " hash" : "";
        if (counts != nullptr) {
          b.add(listed > 0 ? ", %s (%s%s): %lu" : "%s (%s%s): %lu",
                name, channel_hex, mode, (unsigned long)counts[i]);
        } else {
          b.add(listed > 0 ? ",%s (%s%s)" : "%s (%s%s)", name, channel_hex, mode);
        }
        listed++;
    }

    // no channels
    if (listed == 0) {
      b.add("None");
      return;
    }
    b.markTruncated("..");
}

void Filter::listChannelNames(char *out_buf, size_t out_size, bool with_counts) {
  listChannels(out_buf, out_size, _prefs.filter_channels, _prefs.channel_hash_only, FILTER_CHANNEL_COUNT,
               with_counts ? _cnt.channel_slot : nullptr);
}

// ---- channel whitelist ---------------------------------------------------------

// Two hex digits, either case, with or without a 0x prefix: a channel listed
// by its hash byte alone.
bool Filter::parseHashByte(const char* text, uint8_t* hash) {
  if (text == nullptr) return false;
  if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text += 2;
  if (strlen(text) != 2) return false;
  uint8_t v = 0;
  for (int i = 0; i < 2; i++) {
    char c = text[i];
    uint8_t d;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
    else return false;
    v = (uint8_t)((v << 4) | d);
  }
  *hash = v;
  return true;
}

// Sets up a whitelist slot from its name: the key of a #name or Public, or just
// the hash byte of a bare hex entry (which can only match on the byte). False
// for a name that is neither.
static bool whitelistEntry(const char* name, FilterChannel* ch, uint8_t* hash_only) {
  uint8_t byte;
  if (Filter::validChannelName(name)) {
    Filter::getChannelHash(name, &ch->channel);
    return true;
  }
  if (!Filter::parseHashByte(name, &byte)) return false;
  memset(ch->channel.secret, 0, sizeof(ch->channel.secret));
  memset(ch->channel.hash, 0, sizeof(ch->channel.hash));
  ch->channel.hash[0] = byte;
  snprintf(ch->name, sizeof(ch->name), "%02X", (unsigned)byte);   // canonical, so remove finds it
  *hash_only = 1;
  return true;
}

// Adding an entry that is already listed switches its match mode, as with the
// block list. A name that does not fit the slot is refused (load() derives the
// key from the stored name).
bool Filter::addWhitelist(const char* name, bool hash_only) {
  if (name == nullptr || strlen(name) >= sizeof(FilterChannel::name)) return false;

  FilterChannel entry;
  uint8_t mode = hash_only ? 1 : 0;
  strncpy(entry.name, name, sizeof(entry.name) - 1);
  if (!whitelistEntry(name, &entry, &mode)) return false;

  int free_slot = -1;
  for (int i = 0; i < FILTER_WHITELIST_COUNT; i++) {
    FilterChannel& ch = _prefs.whitelist_channels[i];
    if (ch.name[0] == '\0') {
      if (free_slot < 0) free_slot = i;
    } else if (strcmp(ch.name, entry.name) == 0) {
      _prefs.whitelist_hash_only[i] = mode;
      return true;
    }
  }
  if (free_slot < 0) return false;

  _prefs.whitelist_channels[free_slot] = entry;
  _prefs.whitelist_hash_only[free_slot] = mode;
  return true;
}

bool Filter::removeWhitelist(const char* name) {
  if (name == nullptr || name[0] == '\0') return false;
  for (int i = 0; i < FILTER_WHITELIST_COUNT; i++) {
    FilterChannel& ch = _prefs.whitelist_channels[i];
    if (strcmp(ch.name, name) == 0) {
      ch = FilterChannel();
      _prefs.whitelist_hash_only[i] = 0;
      return true;
    }
  }
  return false;
}

void Filter::listWhitelist(char* out_buf, size_t out_size) {
  listChannels(out_buf, out_size, _prefs.whitelist_channels, _prefs.whitelist_hash_only, FILTER_WHITELIST_COUNT,
               nullptr);
}

int Filter::whitelistCount(void) const {
  int n = 0;
  for (int i = 0; i < FILTER_WHITELIST_COUNT; i++) {
    if (_prefs.whitelist_channels[i].name[0] != '\0') n++;
  }
  return n;
}

#ifndef DMC_NO_FILTER_WHITELIST
// `filter whitelist limit [<n> | off | hour <h> | list | reset]`.
void Filter::whitelistLimitCommand(FILESYSTEM* fs, const char* const* parts, int n, char* reply) {
  const char* arg = n >= 4 ? parts[3] : nullptr;
  if (arg == nullptr) {
    formatWhitelistLimit(reply);
  } else if (strcmp(arg, "off") == 0) {
    _prefs.whitelist_limit = 0;
    _budget.start(millis(), _rtc->getCurrentTime());   // nothing carried over to a later `limit <n>`
    strcpy(reply, "> Filter: whitelist limit off");
    save(fs);
  } else if (strcmp(arg, "hour") == 0) {
    long hour = n >= 5 ? cliNumber(parts[4]) : -1;
    if (hour < 0 || hour > 23) {
      strcpy(reply, "> Filter: error <hour> range is 0-23 (UTC)");
    } else {
      _prefs.whitelist_limit_hour = (uint8_t)hour;
      sprintf(reply, "> Filter: whitelist limit check %02u UTC", (unsigned)hour);
      save(fs);
    }
  } else if (strcmp(arg, "list") == 0) {
    if (_prefs.whitelist_limit == 0) {
      strcpy(reply, "> Filter: whitelist limit off");
    } else {
      _budget.tick(millis(), _rtc->getCurrentTime(), _prefs.whitelist_limit_hour, _prefs.whitelist_limit);
      _budget.formatList(reply, FILTER_REPLY_SIZE, _prefs.whitelist_limit);
    }
  } else if (strcmp(arg, "reset") == 0) {
    _budget.clearCounts();
    strcpy(reply, "> Filter: whitelist limit counts reset");
  } else {
    long limit = cliNumber(arg);
    if (limit < 1 || limit > BUDGET_LIMIT_MAX) {
      strcpy(reply, FILTER_WHITELIST_LIMIT_HELP);
    } else {
      if (_prefs.whitelist_limit == 0) _budget.start(millis(), _rtc->getCurrentTime());
      _prefs.whitelist_limit = (uint16_t)limit;
      formatWhitelistLimit(reply);
      save(fs);
    }
  }
}

// "> Filter: whitelist limit 20/day, check 00 UTC in 5h12m, blocked 2". The limit
// only acts while the whitelist itself does.
void Filter::formatWhitelistLimit(char* reply) {
  uint16_t limit = _prefs.whitelist_limit;
  if (limit == 0) {
    strcpy(reply, "> Filter: whitelist limit off");
    return;
  }
  uint32_t now = _rtc->getCurrentTime();
  _budget.tick(millis(), now, _prefs.whitelist_limit_hour, limit);
  uint32_t secs = _budget.secsToNextCheck(millis(), now, _prefs.whitelist_limit_hour);
  char when[24];
  if (ChannelBudget::clockSet(now)) {
    snprintf(when, sizeof(when), "check %02u UTC", (unsigned)_prefs.whitelist_limit_hour);
  } else {
    snprintf(when, sizeof(when), "check by uptime");
  }
  snprintf(reply, FILTER_REPLY_SIZE, "> Filter: whitelist limit %u/day, %s in %luh%02lum, blocked %d%s", (unsigned)limit,
           when, (unsigned long)(secs / 3600UL), (unsigned long)((secs / 60UL) % 60UL), _budget.blockedCount(limit),
           whitelistActive() ? "" : " (whitelist inactive)");
}
#endif  // DMC_NO_FILTER_WHITELIST

// Same matching as the block list: the hash byte, then the MAC under the
// entry's key unless it matches on the byte alone. The MAC is computed only on
// a hash match, and every entry with the byte is tried.
bool Filter::onWhitelist(const mesh::Packet* packet, uint8_t channel_hash) const {
  for (int i = 0; i < FILTER_WHITELIST_COUNT; i++) {
    const FilterChannel& ch = _prefs.whitelist_channels[i];
    if (ch.name[0] == '\0' || ch.channel.hash[0] != channel_hash) continue;
    if (_prefs.whitelist_hash_only[i] || channelKeyMatch(packet, ch.channel.secret)) return true;
  }
  return false;
}

bool Filter::validMessageContent(const uint8_t* data, uint8_t len, uint8_t* reason) {
  return MessageContent::validate(data, len, _rtc->getCurrentTime(), reason);
}

bool Filter::isValidUTF8(const uint8_t* data, uint8_t len) {
  return MessageContent::isValidUTF8(data, len);
}

bool Filter::load(FILESYSTEM* fs) {
#if defined(ESP32_PLATFORM)
  sentinelLogFS = fs;
#endif
  // mix the clock into the PRNG so devices don't drop the same packets in lockstep
  _rng_state ^= (_rtc->getCurrentTime() << 1) | 1u;
  // per-boot salt for the advert limiter's probes (it forgets every origin)
  _advert.setSalt(_rng_state ^ ((uint32_t)nextRandom() << 24) ^ ((uint32_t)nextRandom() << 8));
#ifndef DMC_NO_FILTER_ADVERT_TIME
  _advtime.setSalt(_rng_state ^ ((uint32_t)nextRandom() << 16) ^ nextRandom());
#endif
#ifndef DMC_NO_FILTER_FLOW
  // and for the flow keys, so nobody can aim one flow's key at another's
  _flow.setSalt(_rng_state ^ ((uint32_t)nextRandom() << 16) ^ nextRandom());
#endif
#ifndef DMC_NO_FILTER_WHITELIST
  // whitelist limit: counts and blocks are not persisted, a boot starts afresh
  _budget.start(millis(), _rtc->getCurrentTime());
#endif
#ifndef DMC_NO_FILTER_FLOW
  _guard.setSalt(_rng_state ^ ((uint32_t)nextRandom() << 8) ^ ((uint32_t)nextRandom() << 24));
#endif

  if (fs == nullptr) return true;
  if (!fs->exists(FILTER_PREFS_FILE)) {
#if defined(ESP32_PLATFORM) || defined(NRF52_PLATFORM)
    // Fresh install only. Never override a saved master switch or dry-run.
    _prefs.filter_enabled = true;
#endif
    return true;
  }

#if defined(RP2040_PLATFORM)
  File file = fs->open(FILTER_PREFS_FILE, "r");
#else
  File file = fs->open(FILTER_PREFS_FILE);
#endif

  if (!file) return false;

  size_t got = file.read(reinterpret_cast<uint8_t*>(&_prefs), sizeof(_prefs));

  // Files written by older firmware are shorter: each field appended since is
  // defaulted when the read did not cover it, so a newer field never inherits
  // whatever landed there.
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, soft_limit), sizeof(_prefs.soft_limit))) {
    memset(_prefs.soft_limit, 0, sizeof(_prefs.soft_limit));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, advert_hours), sizeof(_prefs.advert_hours))) {
    _prefs.advert_hours = 0;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, dryrun), sizeof(_prefs.dryrun))) {
    _prefs.dryrun = false;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, path_block), sizeof(_prefs.path_block))) {
    memset(_prefs.path_block, 0, sizeof(_prefs.path_block));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, sender_rules), sizeof(_prefs.sender_rules))) {
    memset(_prefs.sender_rules, 0, sizeof(_prefs.sender_rules));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, text_rules), sizeof(_prefs.text_rules))) {
    memset(_prefs.text_rules, 0, sizeof(_prefs.text_rules));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, watch_channels), sizeof(_prefs.watch_channels))) {
    for (int i = 0; i < FILTER_WATCH_COUNT; i++) _prefs.watch_channels[i] = FilterChannel();
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, age_mins), sizeof(_prefs.age_mins))) {
    _prefs.age_mins = 0;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, channel_hash_only), sizeof(_prefs.channel_hash_only))) {
    memset(_prefs.channel_hash_only, 0, sizeof(_prefs.channel_hash_only));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, watch_keylen), sizeof(_prefs.watch_keylen))) {
    memset(_prefs.watch_keylen, 0, sizeof(_prefs.watch_keylen));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, allow_rules), sizeof(_prefs.allow_rules))) {
    memset(_prefs.allow_rules, 0, sizeof(_prefs.allow_rules));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, snr_min), sizeof(_prefs.snr_min))) {
    _prefs.snr_min = FILTER_SNR_OFF;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, loop_check), sizeof(_prefs.loop_check))) {
    _prefs.loop_check = false;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, whitelist_enabled), sizeof(_prefs.whitelist_enabled))) {
    _prefs.whitelist_enabled = false;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, whitelist_channels), sizeof(_prefs.whitelist_channels))) {
    for (int i = 0; i < FILTER_WHITELIST_COUNT; i++) _prefs.whitelist_channels[i] = FilterChannel();
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, whitelist_hash_only), sizeof(_prefs.whitelist_hash_only))) {
    memset(_prefs.whitelist_hash_only, 0, sizeof(_prefs.whitelist_hash_only));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, multipart_check), sizeof(_prefs.multipart_check))) {
    _prefs.multipart_check = false;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, unscoped_hops), sizeof(_prefs.unscoped_hops))) {
    memset(_prefs.unscoped_hops, FILTER_HOPS_OFF, sizeof(_prefs.unscoped_hops));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, advert_time), sizeof(_prefs.advert_time))) {
    _prefs.advert_time = false;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, advert_skew_mins), sizeof(_prefs.advert_skew_mins))) {
    _prefs.advert_skew_mins = ADVTIME_SKEW_DEFAULT;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, flow), sizeof(_prefs.flow))) {
    _prefs.flow = FlowPrefs();
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, whitelist_limit), sizeof(_prefs.whitelist_limit))) {
    _prefs.whitelist_limit = 0;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, whitelist_limit_hour), sizeof(_prefs.whitelist_limit_hour))) {
    _prefs.whitelist_limit_hour = 0;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, path_more), sizeof(_prefs.path_more))) {
    memset(_prefs.path_more, 0, sizeof(_prefs.path_more));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, path_first), sizeof(_prefs.path_first))) {
    _prefs.path_first = 0;
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, key_rules), sizeof(_prefs.key_rules))) {
    memset(_prefs.key_rules, 0, sizeof(_prefs.key_rules));
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, guard), sizeof(_prefs.guard))) {
    _prefs.guard = FlowGuardPrefs();
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, forged), sizeof(_prefs.forged))) {
    FilterForged::reset(_prefs.forged);
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, air), sizeof(_prefs.air))) {
    _prefs.air = AirPrefs();
  }
  if (!FilterStat::fieldLoaded(got, offsetof(FilterPrefs, forged_dm), sizeof(_prefs.forged_dm))) {
    _prefs.forged_dm = false;
  }
#ifndef DMC_NO_FILTER_BIG_RULES
  const bool older = !FilterStat::fieldLoaded(got, offsetof(FilterPrefs, rule_files), sizeof(_prefs.rule_files));
  if (older) _prefs.rule_files = 0;
#else
  _prefs.rule_files = 0;   // this build has no other rules than those in the prefs
#endif

  _prefs.filter_enabled = constrain(_prefs.filter_enabled, 0, 1);

  for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; ++i) {
    _prefs.payload_prefs[i].hops_max = constrain(_prefs.payload_prefs[i].hops_max, 0, 64);
    // a soft cutoff at/above the hard limit leaves no ramp room -> treat as off
    if (_prefs.soft_limit[i] >= _prefs.payload_prefs[i].rate_limit) _prefs.soft_limit[i] = 0;
  }
  initLimiters();
  _prefs.minimal_hash_bytes = constrain(_prefs.minimal_hash_bytes, 1, 3);
  _prefs.filter_malformed = constrain(_prefs.filter_malformed, 0, 1);
  _prefs.dryrun = constrain(_prefs.dryrun, 0, 1);
  _prefs.loop_check = constrain(_prefs.loop_check, 0, 1);
  _prefs.advert_hours = constrain(_prefs.advert_hours, 0, ADVERT_MAX_HOURS);
  _prefs.age_mins = constrain(_prefs.age_mins, 0, FILTER_AGE_MAX_MINS);
  _advert.setWindowHours(_prefs.advert_hours);
  for (int i = 0; i < FILTER_PATH_COUNT; i++) {
    if (_prefs.path_block[i].len > FILTER_PATH_MAX_LEN) memset(&_prefs.path_block[i], 0, sizeof(PathPrefix));
  }
  for (int i = 0; i < FILTER_PATH_MORE; i++) {
    if (_prefs.path_more[i].len > FILTER_PATH_MAX_LEN) memset(&_prefs.path_more[i], 0, sizeof(PathPrefix));
  }
  if (_prefs.path_first > FILTER_PATH_FIRST_MAX) _prefs.path_first = 0;
  loadPaths();
  FilterRules::sanitizeRules(_prefs.sender_rules, FILTER_OLD_RULES);
  FilterRules::sanitizeRules(_prefs.text_rules, FILTER_OLD_RULES);
  for (int i = 0; i < FILTER_CHANNEL_COUNT; i++) {
    FilterChannel& ch = _prefs.filter_channels[i];
    ch.name[sizeof(ch.name) - 1] = '\0';
    if (ch.name[0] != '\0') getChannelHash(ch.name, &ch.channel);   // the MAC check needs the right key
    _prefs.channel_hash_only[i] = constrain(_prefs.channel_hash_only[i], 0, 1);
  }
#ifndef DMC_NO_FILTER_WATCH
  for (int i = 0; i < FILTER_WATCH_COUNT; i++) {
    FilterChannel& ch = _prefs.watch_channels[i];
    ch.name[sizeof(ch.name) - 1] = '\0';
    uint8_t& key_len = _prefs.watch_keylen[i];
    if (ch.name[0] == '\0') {
      ch = FilterChannel();
      key_len = 0;
    } else if (key_len == 16 || key_len == 32) {
      // private channel: the stored PSK is the key; the hash always follows from it
      memset(ch.channel.secret + key_len, 0, PUB_KEY_SIZE - key_len);
      mesh::Utils::sha256(ch.channel.hash, sizeof(ch.channel.hash), ch.channel.secret, key_len);
    } else {
      key_len = 0;
      getChannelHash(ch.name, &ch.channel);   // #name: never trust a stored key
    }
  }
#endif
  for (int i = 0; i < FILTER_ALLOW_COUNT; i++) {
    AllowRule& r = _prefs.allow_rules[i];
    r.name[FILTER_ALLOW_LEN - 1] = '\0';
    r.any = constrain(r.any, 0, 1);
  }
  if (_prefs.snr_min != FILTER_SNR_OFF) _prefs.snr_min = constrain(_prefs.snr_min, FILTER_SNR_MIN, FILTER_SNR_MAX);
#ifndef DMC_NO_FILTER_WHITELIST
  _prefs.whitelist_enabled = constrain(_prefs.whitelist_enabled, 0, 1);
  for (int i = 0; i < FILTER_WHITELIST_COUNT; i++) {
    FilterChannel& ch = _prefs.whitelist_channels[i];
    uint8_t& mode = _prefs.whitelist_hash_only[i];
    ch.name[sizeof(ch.name) - 1] = '\0';
    mode = constrain(mode, 0, 1);
    // never trust a stored key or hash: both follow from the name
    if (ch.name[0] == '\0' || !whitelistEntry(ch.name, &ch, &mode)) {
      ch = FilterChannel();
      mode = 0;
    }
  }
#endif
  _prefs.multipart_check = constrain(_prefs.multipart_check, 0, 1);
  for (uint8_t i = 0; i < PAYLOAD_TYPE_COUNT; ++i) {
    if (_prefs.unscoped_hops[i] != FILTER_HOPS_OFF && _prefs.unscoped_hops[i] > FILTER_HOPS_MAX) {
      _prefs.unscoped_hops[i] = FILTER_HOPS_OFF;
    }
  }
  _prefs.advert_time = constrain(_prefs.advert_time, 0, 1);
  if (_prefs.advert_skew_mins < 1 || _prefs.advert_skew_mins > ADVTIME_SKEW_MAX) _prefs.advert_skew_mins = ADVTIME_SKEW_DEFAULT;
#ifndef DMC_NO_FILTER_FLOW
  _prefs.flow.enabled = constrain(_prefs.flow.enabled, 0, 1);
  _prefs.flow.direct = constrain(_prefs.flow.direct, 0, 1);
  _prefs.flow.acl_mult = constrain(_prefs.flow.acl_mult, 1, FLOW_ACL_MAX);
  for (int i = 0; i < FLOW_CLASS_COUNT; i++) {
    _prefs.flow.rules[i].secs = constrain(_prefs.flow.rules[i].secs, 1, FLOW_SECS_MAX);
  }
  _flow.configure(_prefs.flow.rules);
#endif
#ifndef DMC_NO_FILTER_WHITELIST
  if (_prefs.whitelist_limit > BUDGET_LIMIT_MAX) _prefs.whitelist_limit = 0;
  if (_prefs.whitelist_limit_hour > 23) _prefs.whitelist_limit_hour = 0;
#endif
#ifndef DMC_NO_FILTER_KEY
  FilterKeys::sanitize(_prefs.key_rules, FILTER_KEY_COUNT);
  _keys.clear();
#endif
#ifndef DMC_NO_FILTER_FORGED
  FilterForged::sanitize(_prefs.forged);
  if (_prefs.forged_dm > 1) _prefs.forged_dm = false;
#endif
#ifndef DMC_NO_FILTER_AIR
  if (_prefs.air.gate > 1) _prefs.air.gate = 0;
  if (_prefs.air.limit > AIR_LIMIT_MAX) _prefs.air.limit = AIR_LIMIT_AUTO;
#endif
#ifndef DMC_NO_FILTER_FLOW
  FlowGuardPrefs& g = _prefs.guard;
  if (g.sweep_targets > SWEEP_TARGETS_MAX) g.sweep_targets = 0;
  if (g.dead_requests > DEAD_REQUESTS_MAX) g.dead_requests = 0;
  g.sweep_mins = constrain(g.sweep_mins, 1, SWEEP_MINS_MAX);
  g.dead_mins = constrain(g.dead_mins, 1, DEAD_MINS_MAX);
  _guard.clear();
#endif

  file.close();
#ifndef DMC_NO_FILTER_BIG_RULES
  loadList(fs, _senders, FILTER_SENDER_RULES, _prefs.sender_rules, SENDER_LIST, FILTER_SENDERS_FILE, older);
  loadList(fs, _texts, FILTER_TEXT_RULES, _prefs.text_rules, TEXT_LIST, FILTER_TEXTS_FILE, older);
#endif
  return true;
}

static File openForWrite(FILESYSTEM* fs, const char* path) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  fs->remove(path);
  return fs->open(path, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return fs->open(path, "w");
#else
  return fs->open(path, "w", true);
#endif
}

static File openForRead(FILESYSTEM* fs, const char* path) {
#if defined(RP2040_PLATFORM)
  return fs->open(path, "r");
#else
  return fs->open(path);
#endif
}

bool Filter::savePrefs(FILESYSTEM* fs) const {
  if (fs == nullptr) return false;
  File file = openForWrite(fs, FILTER_PREFS_FILE);
  if (!file) return false;

  bool written = file.write(reinterpret_cast<const uint8_t*>(&_prefs), sizeof(_prefs)) == sizeof(_prefs);
  file.close();
  return written;
}

#ifdef DMC_NO_FILTER_BIG_RULES
bool Filter::save(FILESYSTEM* fs) {
  return savePrefs(fs);
}

bool Filter::saveRules(FILESYSTEM* fs, bool) {
  savePrefs(fs);
  return true;
}
#else
bool Filter::save(FILESYSTEM* fs) {
  return _rules_dirty != 0 ? saveLists(fs, _rules_dirty) : savePrefs(fs);
}

bool Filter::saveRules(FILESYSTEM* fs, bool sender) {
  return saveLists(fs, (sender ? SENDER_LIST : TEXT_LIST) | _rules_dirty);
}

static void newFileName(char* out, size_t cap, const char* path) {
  snprintf(out, cap, "%s.new", path);
}

// Writes the list's own file when it needs one, and puts its first rules in the
// prefs. `changed`: /filter_prefs must be written too.
template <typename Rule, typename Old>
bool Filter::writeList(FILESYSTEM* fs, const Rule* rules, int count, Old* old, RuleList list, const char* path, bool* changed) {
  Old first[FILTER_OLD_RULES];
  const uint32_t own_file = RuleStore::toOld(rules, count, first) ? 0 : list;

  if (own_file) {
    char fresh[24];
    newFileName(fresh, sizeof(fresh), path);
    File file = openForWrite(fs, fresh);
    if (!file) return false;
    bool written = RuleStore::write(file, rules, count);
    file.close();
    if (written) {   // a full flash is not always reported on writing
      file = openForRead(fs, fresh);
      written = file && RuleStore::isWhole(file);
      if (file) file.close();
    }
    if (!written) {
      fs->remove(fresh);
      return false;
    }
    fs->remove(path);
    if (!fs->rename(fresh, path)) return false;
  }

  if (own_file != (_prefs.rule_files & list) || memcmp(old, first, sizeof(first)) != 0) {
    memcpy(old, first, sizeof(first));
    _prefs.rule_files = (_prefs.rule_files & ~(uint32_t)list) | own_file;
    *changed = true;
  }
  return true;
}

// Whatever moment the power fails: rule_files in /filter_prefs says which lists
// have a file, and one whole version of each such file is on flash. So the files
// come first, then the prefs, and a file that is no longer needed goes last.
bool Filter::saveLists(FILESYSTEM* fs, uint8_t lists) {
  if (fs == nullptr) return false;
  bool changed = _rules_dirty != 0;
  _rules_dirty |= lists;   // until all of it is on flash
  if ((lists & SENDER_LIST) && !writeList(fs, _senders, FILTER_SENDER_RULES, _prefs.sender_rules, SENDER_LIST,
                                          FILTER_SENDERS_FILE, &changed)) return false;
  if ((lists & TEXT_LIST) && !writeList(fs, _texts, FILTER_TEXT_RULES, _prefs.text_rules, TEXT_LIST,
                                        FILTER_TEXTS_FILE, &changed)) return false;
  if (changed) {
    if (!savePrefs(fs)) return false;
    if (!(_prefs.rule_files & SENDER_LIST) && fs->exists(FILTER_SENDERS_FILE)) fs->remove(FILTER_SENDERS_FILE);
    if (!(_prefs.rule_files & TEXT_LIST) && fs->exists(FILTER_TEXTS_FILE)) fs->remove(FILTER_TEXTS_FILE);
  }
  _rules_dirty = 0;
  return true;
}

// `older`: /filter_prefs was saved by firmware that does not know the list files.
template <typename Rule, typename Old>
void Filter::loadList(FILESYSTEM* fs, Rule* rules, int count, const Old* old, RuleList list, const char* path, bool older) {
  bool whole = false;
  if (older || (_prefs.rule_files & list) != 0) {
    char fresh[24];
    newFileName(fresh, sizeof(fresh), path);
    // the new file only counts when the power failed after the old one was removed
    const char* const names[] = { path, fresh };
    for (const char* p : names) {
      if (whole || !fs->exists(p)) continue;
      File file = openForRead(fs, p);
      if (!file) continue;
      whole = RuleStore::read(file, rules, count);
      file.close();
    }
    if (whole ? older : !older) _rules_dirty |= list;   // the next save puts both files right
  }
  if (!whole) RuleStore::fromOld(rules, count, old);
  else if (older) RuleStore::mergeOld(rules, count, old);
  FilterRules::sanitizeRules(rules, count);
}
#endif
