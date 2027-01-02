#include "CompanionFilter.h"

#include <Utils.h>

// Copied into the reply verbatim; guard them at compile time so a future
// subcommand cannot overflow the reply buffer silently.
static const char CFILTER_HELP[] =
    "> filter [ help | on | off | reset | stats | malformed | age | path | sender | text ]";
static const char CFILTER_STATS_HELP[] =
    "> filter stats [ malformed | age | path | sender | text ]";
static const char CFILTER_PATH_HELP[] =
    "> filter path [ list | add | remove ] <hex prefix, 2-8 digits>";
#ifndef DMC_NO_FILTER_BIG_RULES
  #define CFH_RULES "|rules"
static const char CFILTER_RULE_HELP[] =
    "> filter sender|text [ list [from] | get <n> | clear | add <pattern> [secs] [prob] | remove <pattern> ]";
#else
  #define CFH_RULES ""
static const char CFILTER_RULE_HELP[] =
    "> filter sender|text [ list | add <pattern> [secs] [prob] | remove <pattern> ]";
#endif
static const char CFILTER_ALLOW_HELP[] =
    "> filter allow [ list | add <sender> | remove <sender> ]";
static const char CFILTER_TOO_LONG[] =
    "> Filter: error command too long";
// `filter help` itself is read by tools and does not change. The groups are those
// of the repeater, with the rules a companion has.
static const char CFILTER_HELP_LIMITS[] =
    "> filter [age|echo]\n> filter stats [age|echo]";
static const char CFILTER_HELP_ROUTE[] =
    "> filter [path|key|forged]\n> filter stats [path|key|forged]";
static const char CFILTER_HELP_CONTENT[] =
    "> filter [sender|text" CFH_RULES "|sig|allow|malformed]\n> filter stats [sender|text|sig|allow|malformed]";
static const char CFILTER_RULE_ARGS_ERR[] =
    "> Filter: error <secs> range is 0-65535, <prob> range is 1-100";
static const char CFILTER_PATTERN_ERR[] =
    "> Filter: error bad <pattern> syntax";

static_assert(sizeof(CFILTER_HELP) <= CFILTER_REPLY_SIZE, "filter help text no longer fits the reply buffer");
static_assert(sizeof(CFILTER_STATS_HELP) <= CFILTER_REPLY_SIZE, "filter stats help text no longer fits the reply buffer");
static_assert(sizeof(CFILTER_PATH_HELP) <= CFILTER_REPLY_SIZE, "filter path help text no longer fits the reply buffer");
static_assert(sizeof(CFILTER_RULE_HELP) <= CFILTER_REPLY_SIZE, "filter rule help text no longer fits the reply buffer");
static_assert(sizeof(CFILTER_HELP_CONTENT) <= CFILTER_REPLY_SIZE, "filter help content no longer fits the reply buffer");
static_assert(sizeof(FilterKeys::HELP) <= CFILTER_REPLY_SIZE, "filter key help text no longer fits the reply buffer");
static_assert(sizeof(Signatures::HELP) <= CFILTER_REPLY_SIZE, "filter sig help text no longer fits the reply buffer");
static_assert(sizeof(FilterForged::HELP) <= CFILTER_REPLY_SIZE, "filter forged help text no longer fits the reply buffer");

// ---- preferences ---------------------------------------------------------------

void CompanionFilterPrefs::reset() {
  enabled = false;
  malformed = false;
  age_mins = 0;
  memset(path_block, 0, sizeof(path_block));
  memset(sender_rules, 0, sizeof(sender_rules));
  memset(text_rules, 0, sizeof(text_rules));
  path_first = 0;
  memset(allow_rules, 0, sizeof(allow_rules));
  memset(key_rules, 0, sizeof(key_rules));
  FilterForged::reset(forged);
  memset(signatures, 0, sizeof(signatures));
  dryrun = false;
  echo_mins = 0;
}

bool CompanionFilterPrefs::isWhole(Stream& s) {
  int first = s.read(), last = -1;
  for (int c = first; c >= 0; c = s.read()) last = c;
  return first == '{' && last == '}';
}

void CompanionFilterPrefs::sanitize() {
  if (age_mins > FILTER_AGE_MAX_MINS) age_mins = FILTER_AGE_MAX_MINS;
  if (echo_mins > FILTER_ECHO_MAX_MINS) echo_mins = FILTER_ECHO_MAX_MINS;
  for (int i = 0; i < FILTER_PATH_COUNT; i++) {
    if (path_block[i].len > FILTER_PATH_MAX_LEN) memset(&path_block[i], 0, sizeof(PathPrefix));
  }
  FilterRules::sanitizeRules(sender_rules, FILTER_SENDER_RULES);
  FilterRules::sanitizeRules(text_rules, FILTER_TEXT_RULES);
  if (path_first > FILTER_PATH_FIRST_MAX) path_first = 0;
  for (int i = 0; i < FILTER_ALLOW_COUNT; i++) {
    AllowRule& r = allow_rules[i];
    r.name[FILTER_ALLOW_LEN - 1] = '\0';
    r.channel = 0;
    r.any = r.name[0] != '\0';   // the file only has the pattern
  }
  FilterKeys::sanitize(key_rules, CFILTER_KEY_COUNT);
  FilterForged::sanitize(forged);
  Signatures::sanitize(signatures);
}

bool CompanionFilterPrefs::anyKey() const {
  for (int i = 0; i < CFILTER_KEY_COUNT; i++) {
    if (key_rules[i].len != 0) return true;
  }
  return false;
}

static const char* const SLOT_KEYS[] = { "0", "1", "2", "3", "4", "5", "6", "7" };
static_assert(FILTER_ALLOW_COUNT <= 8 && CFILTER_KEY_COUNT <= 8 && SIGNATURE_COUNT <= 8, "add keys for the extra slots");

void CompanionFilterPrefs::AllowSer::structure() {
  for (int i = 0; i < FILTER_ALLOW_COUNT; i++) {
    if (_context->op() == OP::WRITE && _rules[i].name[0] == '\0') continue;
    def(SLOT_KEYS[i], _rules[i].name, sizeof(_rules[i].name));
  }
}

void CompanionFilterPrefs::KeySer::structure() {
  for (int i = 0; i < CFILTER_KEY_COUNT; i++) {
    if (_context->op() == OP::WRITE && _rules[i].len == 0) continue;
    def(SLOT_KEYS[i], (void*)&_rules[i], sizeof(KeyRule));
  }
}

void CompanionFilterPrefs::SigSer::One::structure() {
  bool write = _context->op() == OP::WRITE;
  if (!write || sig->sender[0] != '\0') def("s", sig->sender, sizeof(sig->sender));
  if (!write || sig->text[0] != '\0') def("t", sig->text, sizeof(sig->text));
  if (!write || sig->path.len > 0) def("p", (void*)&sig->path, sizeof(sig->path));
  if (write && !sig->hops) return;
  def("h", sig->hops);
  def("a", sig->hops_min);
  def("b", sig->hops_max);
}

void CompanionFilterPrefs::SigSer::structure() {
  for (int i = 0; i < SIGNATURE_COUNT; i++) {
    if (_context->op() == OP::WRITE && _items[i].sig->empty()) continue;
    def(SLOT_KEYS[i], _items[i]);
  }
}

void CompanionFilterPrefs::ForgedSer::structure() {
  static const int PER_PIECE = 20;   // 120 hex characters
  static_assert((FILTER_FORGED_COUNT + PER_PIECE - 1) / PER_PIECE <= 8, "add keys for the extra pieces");
  static_assert(PER_PIECE * FILTER_FORGED_MAX_LEN * 2 < CONFIG_MAX_TOKEN_LEN, "a piece no longer fits a value");
  def("run", _p.run);
  def("two", _p.count2);     // how many of them are 2 bytes long,
  def("three", _p.count3);   // and how many 3
  for (int i = 0, from = 0; from < FILTER_FORGED_COUNT; i++, from += PER_PIECE) {
    if (_context->op() == OP::WRITE && from >= FilterForged::count(_p)) break;
    int n = FILTER_FORGED_COUNT - from < PER_PIECE ? FILTER_FORGED_COUNT - from : PER_PIECE;
    def(SLOT_KEYS[i], (void*)_p.hash[from], (size_t)n * FILTER_FORGED_MAX_LEN);
  }
}

// ---- verdicts ------------------------------------------------------------------

bool CompanionFilter::wantsGroupText() const {
  if (!_prefs.enabled) return false;
  return _prefs.malformed || _prefs.age_mins > 0 || _prefs.echo_mins > 0 ||
         FilterRules::anyRule(_prefs.sender_rules, FILTER_SENDER_RULES) ||
         FilterRules::anyRule(_prefs.text_rules, FILTER_TEXT_RULES) || Signatures::any(_prefs.signatures);
}

CFilterVerdict CompanionFilter::checkPath(const mesh::Packet* packet) {
  if (!_prefs.enabled || packet == nullptr || !packet->isRouteFlood()) return CFilterVerdict::PASS;

  uint8_t type = packet->getPayloadType();
  if (type != PAYLOAD_TYPE_ADVERT && type != PAYLOAD_TYPE_GRP_TXT && type != PAYLOAD_TYPE_GRP_DATA) {
    return CFilterVerdict::PASS;
  }

  int slot = FilterPath::findMatchFirst(packet->path, packet->getPathHashSize(), packet->getPathHashCount(),
                                        _prefs.path_first, _prefs.path_block, FILTER_PATH_COUNT);
  if (slot >= 0) {
    FilterStat::recordPath(_cnt, slot);
    return CFilterVerdict::DROP;
  }

  // channel traffic only, as on the repeater: an advert over a real route of listed repeaters is left alone
  if (type != PAYLOAD_TYPE_ADVERT &&
      FilterForged::matches(_prefs.forged, packet->path, packet->getPathHashSize(), packet->getPathHashCount())) {
    FilterStat::bump(_cnt.forged);
    return CFilterVerdict::DROP;
  }
  return CFilterVerdict::PASS;
}

bool CompanionFilter::hidesAdvert(const mesh::Packet* packet, const uint8_t* pub_key, uint32_t now_ms) {
  if (!_prefs.enabled || packet == nullptr || !packet->isRouteFlood()) return false;
  int slot = FilterKeys::findMatch(_prefs.key_rules, CFILTER_KEY_COUNT, pub_key);
  return slot >= 0 && !_keys.allow(_prefs.key_rules, slot, now_ms) && !_prefs.dryrun;
}

CFilterVerdict CompanionFilter::checkGroupText(const uint8_t* data, int len, uint32_t now_secs, uint32_t now_ms, uint8_t roll,
                                               const mesh::Packet* packet, uint32_t channel) {
  if (!_prefs.enabled || data == nullptr || len <= 0) return CFilterVerdict::PASS;
  if (len > 255) len = 255;   // a LoRa payload never is; keeps the uint8_t length below honest

  // junk first: it is dropped outright, not merely hidden
  if (_prefs.malformed) {
    uint8_t reason;
    if (!MessageContent::validate(data, (uint8_t)len, now_secs, &reason)) {
      FilterStat::recordMalformed(_cnt, reason);
      return CFilterVerdict::DROP;
    }
  }

  if (_prefs.age_mins > 0 && len >= 4) {
    uint32_t ts;
    memcpy(&ts, data, 4);
    if (MessageAge::outsideLimit(ts, now_secs, _prefs.age_mins)) {
      FilterStat::recordAge(_cnt);
      return CFilterVerdict::DROP;
    }
  }

  // then the user's own rules
  FilterRules::GroupText gt;
  if (!FilterRules::parseGroupText(data, len, &gt)) return CFilterVerdict::PASS;

  // Before the rules, so an echo does not use up what a throttle lets through. It
  // carries the name of a real sender, so `filter allow` does not except it either.
  uint32_t echo_key = 0;
  if (_prefs.echo_mins > 0) {
    echo_key = EchoMemory::keyOf(channel, gt);
    if (_echoes.wasShown(echo_key, now_ms, _prefs.echo_mins)) {
      FilterStat::bump(_cnt.echo);
      return CFilterVerdict::HIDE;
    }
  }

  FilterRules::Budget budget;   // shared by all patterns on this message
  int slot = FilterRules::findAllow(_prefs.allow_rules, FILTER_ALLOW_COUNT, 0, gt.sender, gt.sender_len, &budget);
  if (slot >= 0) {
    FilterStat::recordAllow(_cnt, slot);
    if (echo_key != 0) _echoes.remember(echo_key, now_ms);
    return CFilterVerdict::PASS;
  }

  slot = FilterRules::evaluate(_prefs.sender_rules, FILTER_SENDER_RULES, now_ms, roll, _sender_last, _cnt.sender_pass,
                                   [&](const SenderRule& r) { return FilterRules::matchName(r.name, gt.sender, gt.sender_len, &budget); });
  if (slot >= 0) {
    FilterStat::recordSender(_cnt, slot);
    return CFilterVerdict::HIDE;
  }
  slot = FilterRules::evaluate(_prefs.text_rules, FILTER_TEXT_RULES, now_ms, roll, _text_last, _cnt.text_pass,
                               [&](const TextRule& r) { return FilterRules::matchText(r.text, gt.text, gt.text_len, &budget); });
  if (slot >= 0) {
    FilterStat::recordText(_cnt, slot);
    return CFilterVerdict::HIDE;
  }

  Signatures::Route route = {};
  if (packet != nullptr) route = { packet->path, packet->getPathHashSize(), packet->getPathHashCount() };
  slot = Signatures::find(_prefs.signatures, gt, packet != nullptr ? &route : nullptr, _prefs.path_first);
  if (slot >= 0) {
    _sig_hits[slot]++;
    return CFilterVerdict::HIDE;
  }
#ifndef DMC_NO_FILTER_BIG_RULES
  if (budget.cut) FilterStat::bump(_cnt.rules_cut);   // perhaps a match not found
#endif
  // only what is shown: an echo that a rule hid must not hide the real message
  if (echo_key != 0) _echoes.remember(echo_key, now_ms);
  return CFilterVerdict::PASS;
}

bool CompanionFilter::alreadyJudged(const uint8_t hash[MAX_HASH_SIZE]) {
  for (int i = 0; i < _judged_count; i++) {
    if (memcmp(_judged[i], hash, MAX_HASH_SIZE) == 0) return true;
  }
  memcpy(_judged[_judged_next], hash, MAX_HASH_SIZE);
  _judged_next = (uint8_t)((_judged_next + 1) % CFILTER_JUDGED_COUNT);
  if (_judged_count < CFILTER_JUDGED_COUNT) _judged_count++;
  return false;
}

// ---- CLI -----------------------------------------------------------------------

// Mirrors the checks Mesh::onRecvPacket() makes before it calls wasSeen().
bool CompanionFilter::meshChecksSeen(const mesh::Packet* packet, const uint8_t* self_pub_key) {
  if (packet == nullptr) return false;
  switch (packet->getPayloadType()) {
    case PAYLOAD_TYPE_GRP_TXT:
    case PAYLOAD_TYPE_GRP_DATA:
      return packet->payload_len > PATH_HASH_SIZE + 2;   // "incomplete data packet" otherwise
    case PAYLOAD_TYPE_ADVERT:
      if (packet->payload_len < PUB_KEY_SIZE + 4 + SIGNATURE_SIZE) return false;   // incomplete advert
      return self_pub_key == nullptr || memcmp(packet->payload, self_pub_key, PUB_KEY_SIZE) != 0;   // own advert
    default:
      return false;
  }
}

bool CompanionFilter::isCommand(const char* command) {
  return command != nullptr && strncmp(command, "filter", 6) == 0 && (command[6] == '\0' || command[6] == ' ');
}

static void formatSummary(char* out, const Counters& c, bool enabled, bool dryrun) {
  FilterStat::Buf b(out, CFILTER_REPLY_SIZE);
  b.add("> Filter %s: Hidden [ Malformed: %lu | Age: %lu | Path: %lu | Sender: %lu | Text: %lu ]",
        enabled ? "on" : "off",
        (unsigned long)c.malformed, (unsigned long)c.age, (unsigned long)c.path,
        (unsigned long)c.sender, (unsigned long)c.text);
  if (dryrun) b.add(" (dry-run)");   // after the bracket, as on the repeater
  b.markTruncated("..");
}

static void formatEcho(char* out, uint16_t mins, uint32_t hidden) {
  FilterStat::Buf b(out, CFILTER_REPLY_SIZE);
  if (mins == 0) {
    b.add("> Filter: echo off");
  } else {
    b.add("> Echo: max %um, hidden %lu", (unsigned)mins, (unsigned long)hidden);
  }
}

// One rule per reply. The pattern comes last, so nothing that is in it can be read as something else.
template <typename Rule>
static void formatRule(char* out, const char* number, const Rule* rules, int count, const uint32_t* drops, const uint32_t* passes) {
  FilterStat::Buf b(out, CFILTER_REPLY_SIZE);
  long n;
  if (!FilterRules::parseUint(number, count, &n) || n == 0) {
    b.add("> Filter: error <rule> range is 1-%d", count);
    return;
  }
  const Rule& rule = rules[n - 1];
  const char* pattern = FilterRules::patternOf(rule);
  if (pattern[0] == '\0') {
    b.add("> empty");
  } else {
    b.add("> %u %u %lu %lu %s", (unsigned)rule.secs, (unsigned)rule.prob,
          (unsigned long)drops[n - 1], (unsigned long)passes[n - 1], pattern);
  }
}

// `filter allow list`, and `filter stats allow` with `drops`: in the shape of the repeater, where
// an exception can be for one channel. Here each one is for any.
static void formatAllowList(char* out, const AllowRule* rules, const uint32_t* counts) {
  FilterStat::Buf b(out, CFILTER_REPLY_SIZE);
  int listed = 0;
  for (int i = 0; i < FILTER_ALLOW_COUNT; i++) {
    if (rules[i].name[0] == '\0') continue;
    if (listed++ > 0) b.add(counts != nullptr ? ", " : ",");
    b.add("%s@any", rules[i].name);
    if (counts != nullptr) b.add(": %lu", (unsigned long)counts[i]);
  }
  if (listed == 0) b.add("None");
  b.markTruncated("..");
}

// `filter path first [1-3 | off]`. Returns true when it changed.
static bool pathFirst(uint8_t& first, const char* arg, char* reply) {
  long num = first;
  if (arg != nullptr) {
    if (strcmp(arg, "off") == 0) {
      num = 0;
    } else if (!FilterRules::parseUint(arg, FILTER_PATH_FIRST_MAX, &num)) {
      strcpy(reply, "> Filter: error path first is 1-3 or off");
      return false;
    }
    first = (uint8_t)num;
  }
  if (num == 0) {
    strcpy(reply, "> Filter: path match any hop");
  } else {
    sprintf(reply, "> Filter: path match first %u hop%s", (unsigned)num, num == 1 ? "" : "s");
  }
  return arg != nullptr;
}

// `filter allow <what> ...`, with <what> in parts[2]. Returns true when the list changed.
static bool allowCommand(AllowRule* rules, Counters& cnt, const char* const* parts, int n, char* reply) {
  const char* arg = parts[2];
  if (strcmp(arg, "list") == 0) {
    formatAllowList(reply, rules, nullptr);
    return false;
  }
  if (n >= 4 && strcmp(arg, "get") == 0) {   // one exception in full: its count and the pattern
    FilterStat::Buf b(reply, CFILTER_REPLY_SIZE);
    long i;
    if (!FilterRules::parseUint(parts[3], FILTER_ALLOW_COUNT, &i) || i == 0) {
      b.add("> Filter: error <rule> range is 1-%d", FILTER_ALLOW_COUNT);
    } else if (rules[i - 1].name[0] == '\0') {
      b.add("> empty");
    } else {
      b.add("> %lu %s", (unsigned long)cnt.allow_slot[i - 1], rules[i - 1].name);
    }
    return false;
  }
  bool is_add = strcmp(arg, "add") == 0;
  if ((!is_add && strcmp(arg, "remove") != 0) || n < 4 || (n >= 5 && strcmp(parts[4], "any") != 0)) {
    strcpy(reply, CFILTER_ALLOW_HELP);
    return false;
  }
  if (is_add && strlen(parts[3]) > FILTER_ALLOW_LEN - 1) {
    sprintf(reply, "> Filter: error <sender> max %u chars", (unsigned)(FILTER_ALLOW_LEN - 1));
    return false;
  }
  if (is_add && !FilterRules::validPattern(parts[3])) {
    strcpy(reply, CFILTER_PATTERN_ERR);
    return false;
  }
  bool ok;
  if (is_add) {
    ok = FilterRules::addAllow(rules, FILTER_ALLOW_COUNT, parts[3], 0, true);
  } else {
    int slot = FilterRules::removeAllow(rules, FILTER_ALLOW_COUNT, parts[3], 0, true);
    ok = slot >= 0;
    if (ok) cnt.allow_slot[slot] = 0;   // the next one in this slot starts from zero
  }
  if (ok) {
    snprintf(reply, CFILTER_REPLY_SIZE, "> Filter: allow %s on any %s", parts[3], is_add ? "added" : "removed");
  } else {
    strcpy(reply, "Failed");
  }
  return ok;
}

#ifndef DMC_NO_FILTER_BIG_RULES
static long pageFrom(const char* number) {
  long from;
  return FilterRules::parseLong(number, &from) ? from : 1;
}
#endif

bool CompanionFilter::handleCommand(const char* command, char* reply, uint32_t now_secs) {
  char buf[CFILTER_REPLY_SIZE];
  strncpy(buf, command, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';

  const char* parts[6];
  int n = mesh::Utils::parseTextParts(buf, parts, 6, ' ');
  bool changed = false;

  if (n <= 1) {
    formatSummary(reply, _cnt, _prefs.enabled, _prefs.dryrun);
    return false;
  }

  const char* sub = parts[1];

  if (strcmp(sub, "sig") == 0) {   // splits its own words, there can be more of them
    if (strlen(command) >= sizeof(buf)) {
      strcpy(reply, CFILTER_TOO_LONG);
      return false;
    }
    return Signatures::command(_prefs.signatures, _sig_hits, command, reply, CFILTER_REPLY_SIZE);
  }

  if (n == 2) {
    if (strcmp(sub, "help") == 0) {
      strcpy(reply, CFILTER_HELP);
    } else if (strcmp(sub, "on") == 0 || strcmp(sub, "off") == 0) {
      _prefs.enabled = strcmp(sub, "on") == 0;
      strcpy(reply, _prefs.enabled ? "> Filter: on" : "> Filter: off");
      changed = true;
    } else if (strcmp(sub, "reset") == 0) {
      _prefs.reset();
      clearThrottles();
      _keys.resetStats();
      memset(_sig_hits, 0, sizeof(_sig_hits));
      _echoes.clear();
      memset(_cnt.allow_slot, 0, sizeof(_cnt.allow_slot));
      strcpy(reply, "> Filter: preferences reset");
      changed = true;
    } else if (strcmp(sub, "stats") == 0) {
      strcpy(reply, CFILTER_STATS_HELP);
    } else if (strcmp(sub, "dryrun") == 0) {
      strcpy(reply, _prefs.dryrun ? "> Filter: dry-run on" : "> Filter: dry-run off");
    } else if (strcmp(sub, "malformed") == 0) {
      sprintf(reply, "> Filter: malformed text scan %s", _prefs.malformed ? "on" : "off");
    } else if (strcmp(sub, "age") == 0) {
      FilterStat::formatStatsAge(reply, CFILTER_REPLY_SIZE, _cnt, _prefs.age_mins, MessageAge::clockSet(now_secs));
    } else if (strcmp(sub, "echo") == 0) {
      formatEcho(reply, _prefs.echo_mins, _cnt.echo);
    } else if (strcmp(sub, "path") == 0) {
      strcpy(reply, CFILTER_PATH_HELP);
    } else if (strcmp(sub, "sender") == 0 || strcmp(sub, "text") == 0) {
      strcpy(reply, CFILTER_RULE_HELP);
#ifndef DMC_NO_FILTER_BIG_RULES
    } else if (strcmp(sub, "rules") == 0) {
      FilterStat::formatRules(reply, CFILTER_REPLY_SIZE, _prefs.sender_rules, _prefs.text_rules, _cnt);
#endif
    } else if (strcmp(sub, "forged") == 0) {
      strcpy(reply, FilterForged::HELP);
    } else if (strcmp(sub, "key") == 0) {
      strcpy(reply, FilterKeys::HELP);
    } else if (strcmp(sub, "allow") == 0) {
      strcpy(reply, CFILTER_ALLOW_HELP);
    } else {
      strcpy(reply, "> Filter: command error");
    }
    return changed;
  }

  const char* arg = parts[2];

  if (strcmp(sub, "stats") == 0) {
    if (strcmp(arg, "malformed") == 0) {
      FilterStat::formatStatsMalformed(reply, CFILTER_REPLY_SIZE, _cnt);
    } else if (strcmp(arg, "age") == 0) {
      FilterStat::formatStatsAge(reply, CFILTER_REPLY_SIZE, _cnt, _prefs.age_mins, MessageAge::clockSet(now_secs));
    } else if (strcmp(arg, "echo") == 0) {
      formatEcho(reply, _prefs.echo_mins, _cnt.echo);
    } else if (strcmp(arg, "path") == 0) {
      FilterStat::formatPathList(reply, CFILTER_REPLY_SIZE, _prefs.path_block, &_cnt);
#ifndef DMC_NO_FILTER_BIG_RULES
    } else if (n >= 4 && strcmp(arg, "sender") == 0) {
      FilterStat::formatRulePage(reply, CFILTER_REPLY_SIZE, _prefs.sender_rules, FILTER_SENDER_RULES, _cnt.sender_slot,
                                 _cnt.sender_pass, pageFrom(parts[3]));
    } else if (n >= 4 && strcmp(arg, "text") == 0) {
      FilterStat::formatRulePage(reply, CFILTER_REPLY_SIZE, _prefs.text_rules, FILTER_TEXT_RULES, _cnt.text_slot,
                                 _cnt.text_pass, pageFrom(parts[3]));
#endif
    } else if (strcmp(arg, "sender") == 0) {
      FilterStat::formatRuleList(reply, CFILTER_REPLY_SIZE, _prefs.sender_rules, FILTER_SENDER_RULES, _cnt.sender_slot, _cnt.sender_pass);
    } else if (strcmp(arg, "text") == 0) {
      FilterStat::formatRuleList(reply, CFILTER_REPLY_SIZE, _prefs.text_rules, FILTER_TEXT_RULES, _cnt.text_slot, _cnt.text_pass);
    } else if (strcmp(arg, "forged") == 0) {
      FilterForged::formatStats(reply, CFILTER_REPLY_SIZE, _prefs.forged, _cnt.forged);
    } else if (strcmp(arg, "key") == 0) {
      long from = 1;
      if (n >= 4 && !FilterRules::parseUint(parts[3], CFILTER_KEY_COUNT, &from)) from = 1;
      FilterKeys::formatList(reply, CFILTER_REPLY_SIZE, _prefs.key_rules, CFILTER_KEY_COUNT, &_keys, from);
    } else if (strcmp(arg, "allow") == 0) {
      formatAllowList(reply, _prefs.allow_rules, _cnt.allow_slot);
    } else if (strcmp(arg, "sig") == 0) {
      Signatures::formatStats(_prefs.signatures, _sig_hits, reply, CFILTER_REPLY_SIZE);
    } else {
      strcpy(reply, CFILTER_STATS_HELP);
    }

  } else if (strcmp(sub, "help") == 0 && strcmp(arg, "limits") == 0) {
    strcpy(reply, CFILTER_HELP_LIMITS);
  } else if (strcmp(sub, "help") == 0 && strcmp(arg, "route") == 0) {
    strcpy(reply, CFILTER_HELP_ROUTE);
  } else if (strcmp(sub, "help") == 0 && strcmp(arg, "content") == 0) {
    strcpy(reply, CFILTER_HELP_CONTENT);

  } else if (strcmp(sub, "forged") == 0) {
    // a list of hashes is the one argument that can be cut without anyone noticing
    if (strlen(command) >= sizeof(buf)) {
      strcpy(reply, CFILTER_TOO_LONG);
    } else {
      changed = FilterForged::command(_prefs.forged, parts, n, reply, CFILTER_REPLY_SIZE);
    }
  } else if (strcmp(sub, "key") == 0) {
    changed = FilterKeys::command(_prefs.key_rules, CFILTER_KEY_COUNT, _keys, parts, n, reply, CFILTER_REPLY_SIZE);
  } else if (strcmp(sub, "allow") == 0) {
    changed = allowCommand(_prefs.allow_rules, _cnt, parts, n, reply);

  } else if (strcmp(sub, "dryrun") == 0) {
    if (strcmp(arg, "on") == 0 || strcmp(arg, "off") == 0) {
      _prefs.dryrun = strcmp(arg, "on") == 0;
      strcpy(reply, _prefs.dryrun ? "> Filter: dry-run on" : "> Filter: dry-run off");
      changed = true;
    } else {
      strcpy(reply, "> Filter: syntax error 'filter dryrun <on | off>'");
    }

  } else if (strcmp(sub, "malformed") == 0) {
    if (strcmp(arg, "on") == 0 || strcmp(arg, "off") == 0) {
      _prefs.malformed = strcmp(arg, "on") == 0;
      strcpy(reply, _prefs.malformed ? "> Filter: malformed scan on" : "> Filter: malformed scan off");
      changed = true;
    } else {
      strcpy(reply, "> Filter: syntax error 'filter malformed <on | off>'");
    }

  } else if (strcmp(sub, "age") == 0) {
    uint16_t mins;
    if (MessageAge::parseMins(arg, &mins)) {
      _prefs.age_mins = mins;
      strcpy(reply, "> Filter: OK");
      changed = true;
    } else {
      strcpy(reply, "> Filter: error <minutes> range is 1-10080, or off");
    }

  } else if (strcmp(sub, "echo") == 0) {
    uint16_t mins;
    if (MessageAge::parseMins(arg, &mins) && mins <= FILTER_ECHO_MAX_MINS) {
      _prefs.echo_mins = mins;
      if (mins == 0) _echoes.clear();
      strcpy(reply, "> Filter: OK");
      changed = true;
    } else {
      strcpy(reply, "> Filter: error <minutes> range is 1-1440, or off");
    }

  } else if (strcmp(sub, "path") == 0) {
    char hex[2 * FILTER_PATH_MAX_LEN + 1];
    bool is_add = strcmp(arg, "add") == 0;
    if (strcmp(arg, "list") == 0) {
      FilterStat::formatPathList(reply, CFILTER_REPLY_SIZE, _prefs.path_block, nullptr);
    } else if (strcmp(arg, "first") == 0) {
      changed = pathFirst(_prefs.path_first, n >= 4 ? parts[3] : nullptr, reply);
    } else if (n >= 4 && (is_add || strcmp(arg, "remove") == 0)) {
      bool ok = is_add ? FilterPath::add(_prefs.path_block, FILTER_PATH_COUNT, parts[3], hex)
                       : FilterPath::remove(_prefs.path_block, FILTER_PATH_COUNT, parts[3], hex);
      if (ok) {
        if (!is_add) FilterStat::forgetEmptyPaths(_cnt, _prefs.path_block);
        sprintf(reply, "> Filter: path %s %s", hex, is_add ? "added" : "removed");
        changed = true;
      } else if (hex[0] == '\0') {
        strcpy(reply, "> Filter: error path prefix is 2-8 hex digits");
      } else {
        strcpy(reply, "Failed");
      }
    } else {
      strcpy(reply, CFILTER_PATH_HELP);
    }

  } else if (strcmp(sub, "sender") == 0 || strcmp(sub, "text") == 0) {
    bool is_sender = strcmp(sub, "sender") == 0;
#ifndef DMC_NO_FILTER_BIG_RULES
    if (n >= 4 && strcmp(arg, "list") == 0) {   // a page; without a number the reply stays as it was
      long from = pageFrom(parts[3]);
      if (is_sender) {
        FilterStat::formatRulePage(reply, CFILTER_REPLY_SIZE, _prefs.sender_rules, FILTER_SENDER_RULES, nullptr, nullptr, from);
      } else {
        FilterStat::formatRulePage(reply, CFILTER_REPLY_SIZE, _prefs.text_rules, FILTER_TEXT_RULES, nullptr, nullptr, from);
      }
    } else if (strcmp(arg, "clear") == 0) {
      if (is_sender) {
        memset(_prefs.sender_rules, 0, sizeof(_prefs.sender_rules));
        memset(_sender_last, 0, sizeof(_sender_last));
        FilterStat::forgetEmptyRules(_prefs.sender_rules, FILTER_SENDER_RULES, _cnt.sender_slot, _cnt.sender_pass);
      } else {
        memset(_prefs.text_rules, 0, sizeof(_prefs.text_rules));
        memset(_text_last, 0, sizeof(_text_last));
        FilterStat::forgetEmptyRules(_prefs.text_rules, FILTER_TEXT_RULES, _cnt.text_slot, _cnt.text_pass);
      }
      snprintf(reply, CFILTER_REPLY_SIZE, "> Filter: %s rules cleared", sub);
      changed = true;
    } else
#endif
    if (strcmp(arg, "list") == 0) {
      if (is_sender) {
        FilterStat::formatRuleList(reply, CFILTER_REPLY_SIZE, _prefs.sender_rules, FILTER_SENDER_RULES, nullptr, nullptr);
      } else {
        FilterStat::formatRuleList(reply, CFILTER_REPLY_SIZE, _prefs.text_rules, FILTER_TEXT_RULES, nullptr, nullptr);
      }
    } else if (n >= 4 && strcmp(arg, "get") == 0) {
      if (is_sender) {
        formatRule(reply, parts[3], _prefs.sender_rules, FILTER_SENDER_RULES, _cnt.sender_slot, _cnt.sender_pass);
      } else {
        formatRule(reply, parts[3], _prefs.text_rules, FILTER_TEXT_RULES, _cnt.text_slot, _cnt.text_pass);
      }
    } else if (n >= 4 && strcmp(arg, "add") == 0) {
      uint16_t secs;
      uint8_t prob;
      size_t max_len = is_sender ? FILTER_SENDER_LEN - 1 : FILTER_TEXT_LEN - 1;
      if (strlen(parts[3]) > max_len) {
        sprintf(reply, "> Filter: error <pattern> max %u chars", (unsigned)max_len);
      } else if (!FilterRules::validPattern(parts[3])) {
        strcpy(reply, CFILTER_PATTERN_ERR);
      } else if (!FilterRules::parseArgs(n >= 5 ? parts[4] : nullptr, n >= 6 ? parts[5] : nullptr, &secs, &prob)) {
        strcpy(reply, CFILTER_RULE_ARGS_ERR);
      } else if (is_sender ? FilterRules::addRule(_prefs.sender_rules, FILTER_SENDER_RULES, parts[3], secs, prob)
                           : FilterRules::addRule(_prefs.text_rules, FILTER_TEXT_RULES, parts[3], secs, prob)) {
        snprintf(reply, CFILTER_REPLY_SIZE, "> Filter: %s %s added", sub, parts[3]);
        changed = true;
      } else {
        strcpy(reply, "Failed");
      }
    } else if (n >= 4 && strcmp(arg, "remove") == 0) {
      int slot = is_sender ? FilterRules::removeRule(_prefs.sender_rules, FILTER_SENDER_RULES, parts[3])
                           : FilterRules::removeRule(_prefs.text_rules, FILTER_TEXT_RULES, parts[3]);
      if (slot >= 0) {
        (is_sender ? _sender_last : _text_last)[slot] = 0;
        // the next rule added in this slot starts from zero
        if (is_sender) {
          FilterStat::forgetEmptyRules(_prefs.sender_rules, FILTER_SENDER_RULES, _cnt.sender_slot, _cnt.sender_pass);
        } else {
          FilterStat::forgetEmptyRules(_prefs.text_rules, FILTER_TEXT_RULES, _cnt.text_slot, _cnt.text_pass);
        }
        snprintf(reply, CFILTER_REPLY_SIZE, "> Filter: %s %s removed", sub, parts[3]);
        changed = true;
      } else {
        strcpy(reply, "Failed");
      }
    } else {
      strcpy(reply, CFILTER_RULE_HELP);
    }

  } else {
    strcpy(reply, "> Filter: command error");
  }
  return changed;
}
