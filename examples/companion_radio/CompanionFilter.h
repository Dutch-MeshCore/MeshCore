#pragma once

#include <stdint.h>
#include <string.h>

#include <Packet.h>
#include <helpers/ConfigSerializer.h>

// Rule engine, list editing, malformed scan and reply formatting are shared
// with the repeater packet filter. All of these are header-only and free of
// radio, filesystem and clock, so this filter runs on `native` too.
#include "../simple_repeater/FilterStats.h"
#include "../simple_repeater/ForgedHops.h"
#include "../simple_repeater/KeyRules.h"
#include "../simple_repeater/MessageAge.h"
#include "../simple_repeater/MessageContent.h"
#include "../simple_repeater/PathBlock.h"
#include "../simple_repeater/SenderRules.h"
#include "EchoMemory.h"
#include "SignatureRules.h"

// DMC receive-side filter for the companion firmware. A companion does not
// normally repeat, so this exists to keep junk and unwanted channel traffic
// away from the user. Two verdicts besides PASS:
//
//   DROP  junk (malformed text, too old, via a blocked repeater, made-up hops):
//         not shown, and not repeated either when the companion has repeat enabled.
//   HIDE  personal taste (sender / text rules, signatures, echoes, adverts of one node): not shown,
//         but still repeated, so one user's mute list never censors the mesh for
//         others.
//
// Settings persist as JSON in CFILTER_PREFS_FILE and are edited with the
// `filter ...` CLI, reachable over the companion protocol (CMD_RUN_CLI_COMMAND).

#define CFILTER_PREFS_FILE "/cfilter.json"
#define CFILTER_NEW_FILE   "/cfilter.new"

// The tightest reply buffer is remote CLI over the mesh: the reply sits at
// offset 5 of a 166-byte buffer (161 bytes), after an optional 3-byte "xx|"
// prefix echoed from the command. 158 fits every caller.
#define CFILTER_REPLY_SIZE 158

// Recently judged packets remembered, so the copies every nearby repeater
// relays are not judged and counted again.
#define CFILTER_JUDGED_COUNT 16

// Nodes whose adverts are hidden; as many as the other lists of this filter.
#define CFILTER_KEY_COUNT 8

enum class CFilterVerdict : uint8_t { PASS, HIDE, DROP };

class CompanionFilterPrefs : public ConfigSerializer {
public:
  bool enabled = false;
  bool malformed = false;
  uint16_t age_mins = 0;                                // 0 = off
  PathPrefix path_block[FILTER_PATH_COUNT] = {};
  SenderRule sender_rules[FILTER_SENDER_RULES] = {};
  TextRule text_rules[FILTER_TEXT_RULES] = {};
  uint8_t path_first = 0;                               // path_block looks at this many hops, 0 = all
  AllowRule allow_rules[FILTER_ALLOW_COUNT] = {};       // always `any`: for every channel
  KeyRule key_rules[CFILTER_KEY_COUNT] = {};
  ForgedPrefs forged;
  Signature signatures[SIGNATURE_COUNT] = {};
  bool dryrun = false;                                  // count what the rules match, hide nothing
  uint16_t echo_mins = 0;                               // 0 = off

  CompanionFilterPrefs() : _sender(sender_rules, FILTER_SENDER_RULES), _text(text_rules, FILTER_TEXT_RULES),
#ifndef DMC_NO_FILTER_BIG_RULES
      _sender2(sender_rules, FILTER_SENDER_RULES, true), _text2(text_rules, FILTER_TEXT_RULES, true),
#endif
      _allow(allow_rules), _key(key_rules), _forged(forged), _sig(signatures) { }
  // Is the saved file all there? A full flash is not always reported on writing.
  static bool isWhole(Stream& s);

  CompanionFilterPrefs(const CompanionFilterPrefs&) = delete;   // the list serializers point into this object
  CompanionFilterPrefs& operator=(const CompanionFilterPrefs&) = delete;

  void reset();
  void sanitize();   // after a load: clamp anything a hand-edited file got wrong

private:
  // One rule as {"p":"pattern","secs":N,"prob":N}.
  template <typename Rule>
  class RuleSer : public ConfigSerializer {
  public:
    Rule* rule = nullptr;
  protected:
    void structure() override {
      def("p", FilterRules::patternBuf(*rule), FilterRules::patternMax(*rule) + 1);
      def("secs", rule->secs);
      def("prob", rule->prob);
    }
  };

  // A rule list as {"0":{...},"3":{...}}, keyed by slot; empty slots are not written.
  // Rules that older firmware cannot hold (`more`: a slot past its 8, or a longer
  // pattern) go in a second object it skips: it would clip such a pattern, and half
  // a pattern hides far more than the whole one.
  template <typename Rule>
  class RuleListSer : public ConfigSerializer {
    Rule* _rules;
    int _count;
    bool _more;
    RuleSer<Rule> _item;
    bool mine(int slot) const {
      const char* pattern = FilterRules::patternOf(_rules[slot]);
      return pattern[0] != '\0' && _more == (slot >= FILTER_OLD_RULES || strlen(pattern) >= oldLen(_rules[slot]));
    }
    static size_t oldLen(const SenderRule&) { return FILTER_OLD_SENDER_LEN; }
    static size_t oldLen(const TextRule&) { return FILTER_OLD_TEXT_LEN; }
  public:
    RuleListSer(Rule* rules, int count, bool more = false) : _rules(rules), _count(count), _more(more) { }
    bool any() const {
      for (int i = 0; i < _count; i++) {
        if (mine(i)) return true;
      }
      return false;
    }
  protected:
    void structure() override {
      char key[4];
      for (int i = 0; i < _count; i++) {
        if (_context->op() == OP::WRITE && !mine(i)) continue;
        snprintf(key, sizeof(key), "%u", (unsigned)(uint8_t)i);
        _item.rule = &_rules[i];
        def(key, _item);
      }
    }
  };

  // The exceptions as {"0":"pattern"}, keyed by slot like the rules.
  class AllowSer : public ConfigSerializer {
    AllowRule* _rules;
  public:
    explicit AllowSer(AllowRule* rules) : _rules(rules) { }
  protected:
    void structure() override;
  };

  // The key rules as {"0":"<KeyRule in hex>"}.
  class KeySer : public ConfigSerializer {
    KeyRule* _rules;
  public:
    explicit KeySer(KeyRule* rules) : _rules(rules) { }
  protected:
    void structure() override;
  };

  // The made-up hops. A value holds at most 127 characters, so the list is cut in pieces.
  class ForgedSer : public ConfigSerializer {
    ForgedPrefs& _p;
  public:
    explicit ForgedSer(ForgedPrefs& p) : _p(p) { }
  protected:
    void structure() override;
  };

  // The signatures as {"0":{"s":"sender","t":"text","p":"<PathPrefix in hex>","h":1,"a":0,"b":3}}.
  class SigSer : public ConfigSerializer {
    class One : public ConfigSerializer {
    public:
      Signature* sig = nullptr;
    protected:
      void structure() override;
    };
    One _items[SIGNATURE_COUNT];
  public:
    explicit SigSer(Signature* list) {
      for (int i = 0; i < SIGNATURE_COUNT; i++) _items[i].sig = &list[i];
    }
  protected:
    void structure() override;
  };

  RuleListSer<SenderRule> _sender;
  RuleListSer<TextRule> _text;
#ifndef DMC_NO_FILTER_BIG_RULES
  RuleListSer<SenderRule> _sender2;
  RuleListSer<TextRule> _text2;
#endif
  AllowSer _allow;
  KeySer _key;
  ForgedSer _forged;
  SigSer _sig;

  bool anyKey() const;

protected:
  void structure() override {
    def("on", enabled);
    def("malformed", malformed);
    def("age", age_mins);
    def("path", (void*)path_block, sizeof(path_block));
    def("sender", _sender);
    def("text", _text);
    // Written only when set: a file without them is the one older versions wrote.
    bool write = _context->op() == OP::WRITE;
#ifndef DMC_NO_FILTER_BIG_RULES
    if (!write || _sender2.any()) def("sender2", _sender2);
    if (!write || _text2.any()) def("text2", _text2);
#endif
    if (!write || path_first != 0) def("first", path_first);
    if (!write || FilterRules::anyAllow(allow_rules, FILTER_ALLOW_COUNT)) def("allow", _allow);
    if (!write || anyKey()) def("key", _key);
    if (!write || FilterForged::count(forged) > 0 || forged.run != FILTER_FORGED_RUN_DEFAULT) def("forged", _forged);
    if (!write || Signatures::any(signatures)) def("sig", _sig);
    if (!write || dryrun) def("dryrun", dryrun);
    if (!write || echo_mins != 0) def("echo", echo_mins);
  }
};

class CompanionFilter {
  CompanionFilterPrefs _prefs;
  Counters _cnt;
  uint32_t _sender_last[FILTER_SENDER_RULES];   // throttle state per sender rule (millis, 0 = never)
  uint32_t _text_last[FILTER_TEXT_RULES];     // throttle state per text rule
  KeyRuleState _keys;                         // throttle state and counts per key rule
  uint32_t _sig_hits[SIGNATURE_COUNT] = {};   // messages each signature matched
  EchoMemory _echoes;
  uint8_t _judged[CFILTER_JUDGED_COUNT][MAX_HASH_SIZE];
  uint8_t _judged_count = 0;
  uint8_t _judged_next = 0;

public:
  CompanionFilter() { clearThrottles(); }

  CompanionFilterPrefs& prefs() { return _prefs; }
  const Counters& counters() const { return _cnt; }
  bool isEnabled() const { return _prefs.enabled; }

  // Whether checkGroupText() can say anything, i.e. whether decrypting a
  // flood group text up front is worth it.
  bool wantsGroupText() const;

  // Flood ADVERT / GRP_TXT / GRP_DATA whose path holds a blocked repeater
  // prefix, or GRP_TXT / GRP_DATA that starts with made-up hops: DROP. Traffic
  // addressed to this node is never judged by its path.
  CFilterVerdict checkPath(const mesh::Packet* packet);

  // True when a flooded advert of this node must not be shown. Ask it only once
  // the signature has been checked: a rule can let one advert per period through,
  // and one in another node's name must not use that up.
  bool hidesAdvert(const mesh::Packet* packet, const uint8_t* pub_key, uint32_t now_ms);
  uint32_t keyDrops() const { return _keys.total(); }

  // What to do with a verdict of the two checks: nothing during a dry run.
  CFilterVerdict enforced(CFilterVerdict verdict) const { return _prefs.dryrun ? CFilterVerdict::PASS : verdict; }

  // `data` is a decrypted GRP_TXT plaintext (timestamp, flags, "Sender: text").
  // `roll` is a random 0..99 for the rules' probability. `packet` is the one it came in, for a signature
  // that looks at the route. `channel` tells channels apart for `filter echo`: the start of the key, since
  // channels can share a hash byte.
  CFilterVerdict checkGroupText(const uint8_t* data, int len, uint32_t now_secs, uint32_t now_ms, uint8_t roll,
                                const mesh::Packet* packet = nullptr, uint32_t channel = 0);

  // True when this packet hash was judged recently; otherwise records it.
  // The caller lets such a copy through to the mesh's own duplicate check.
  bool alreadyJudged(const uint8_t hash[MAX_HASH_SIZE]);

  // True when Mesh::onRecvPacket() would itself ask its duplicate table about
  // this flood: an ADVERT, GRP_TXT or GRP_DATA long enough to parse, and not
  // our own advert. Only then may the hook ask in its place (wasSeen() counts
  // a duplicate, and the mesh then never asks), so the count stays the same.
  static bool meshChecksSeen(const mesh::Packet* packet, const uint8_t* self_pub_key);

  static bool isCommand(const char* command);

  // `filter ...`. `reply` must hold CFILTER_REPLY_SIZE bytes. Returns true when
  // the preferences changed and should be saved.
  bool handleCommand(const char* command, char* reply, uint32_t now_secs);

  void clearThrottles() {
    _keys.clear();
    memset(_sender_last, 0, sizeof(_sender_last));
    memset(_text_last, 0, sizeof(_text_last));
  }
};

// Firmware-side persistence (CompanionFilterHook.cpp); not built on `native`.
class DataStore;
bool loadCompanionFilter(CompanionFilter& filter, DataStore& store);
bool saveCompanionFilter(CompanionFilter& filter, DataStore& store);
