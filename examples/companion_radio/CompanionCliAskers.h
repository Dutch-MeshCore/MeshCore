#pragma once

#include <stdint.h>
#include <string.h>
#include <helpers/CompanionClientRef.h>
#include "CompanionDropped.h"

// Who asked a repeater's console, so that the answer goes to that connection only. An answer can
// hold a password: if it could belong to more than one door (target), it has no owner. Of the
// connections on one door the latest with a question that fits gets it. A command may start with
// two characters and '|', which the repeater repeats in its answer. What looks like a prefix but was in
// no question is just text.
// `node` is the first 6 bytes of the public key, `now` a millisecond clock.
template <int N = 32>
class CompanionCliAskers {
public:
  // A question older than this no longer counts.
  static const uint32_t COMPANION_CLI_ANSWER_MAX_AGE = 2 * 60 * 1000UL;

  void note(const CompanionClientRef& who, const uint8_t* node, const char* text, uint32_t now) {
    expire(now);
    if (_count == N) drop(victim(who), now);
    while (*text == ' ') text++;   // the node skips these too
    Entry& e = _entries[_count++];
    e.who = who;
    memcpy(e.node, node, sizeof(e.node));
    e.has_prefix = hasPrefix(text);
    e.prefix[0] = e.has_prefix ? text[0] : 0;
    e.prefix[1] = e.has_prefix ? text[1] : 0;
    e.at = now;
  }

  // Does somebody wait for an answer of this node?
  bool isAsked(const uint8_t* node, uint32_t now) {
    expire(now);
    for (int i = 0; i < _count; i++) {
      if (memcmp(_entries[i].node, node, sizeof(_entries[i].node)) == 0) return true;
    }
    return _dropped.isAsked(nodeOf(node), now);
  }

  // Connection 0: nobody. A question that is answered here is gone.
  CompanionClientRef owner(const uint8_t* node, const char* text, uint32_t now) {
    expire(now);
    const CompanionClientRef nobody = { 0, 0 };
    const bool prefixed = hasPrefix(text) && isAskedWith(node, text, now);
    int oldest = -1, latest = -1;   // of the questions that fit
    for (int i = 0; i < _count; i++) {
      const Entry& e = _entries[i];
      if (memcmp(e.node, node, sizeof(e.node)) != 0) continue;
      if (prefixed && !(e.has_prefix && e.prefix[0] == text[0] && e.prefix[1] == text[1])) continue;
      if (latest >= 0 && _entries[latest].who.target != e.who.target) return nobody;
      if (latest >= 0 && !prefixed && e.has_prefix != _entries[latest].has_prefix) {
        if (e.has_prefix) continue;
        oldest = -1;   // an answer without a prefix is for a question without one
      }
      if (oldest < 0) oldest = i;
      latest = i;
    }
    if (latest < 0) return nobody;
    CompanionClientRef who = _entries[latest].who;
    if (_dropped.otherDoor(who, nodeOf(node), keyOf(prefixed, text), prefixed, now)) return nobody;
    // answers come in the order of the questions, so the later ones stay open
    if (!_dropped.ownDoor(who, nodeOf(node))) removeAt(oldest);
    return who;
  }

private:
  struct Entry {
    CompanionClientRef who;
    uint8_t node[6];
    char prefix[2];
    bool has_prefix;
    uint32_t at;
  };
  Entry _entries[N];   // the first _count are in use, oldest first
  int _count = 0;
  CompanionDropped<> _dropped;

  void drop(int i, uint32_t now) {
    const Entry& d = _entries[i];
    _dropped.add(d.who, nodeOf(d.node), keyOf(d.has_prefix, d.prefix), d.at, now);
    removeAt(i);
  }

  bool isAskedWith(const uint8_t* node, const char* prefix, uint32_t now) {
    for (int i = 0; i < _count; i++) {
      const Entry& e = _entries[i];
      if (memcmp(e.node, node, sizeof(e.node)) == 0 && e.has_prefix && e.prefix[0] == prefix[0] && e.prefix[1] == prefix[1]) return true;
    }
    return _dropped.isKey(nodeOf(node), keyOf(true, prefix), now);
  }

  static uint32_t nodeOf(const uint8_t* n) { uint32_t v; memcpy(&v, n, 4); return v; }
  static uint32_t keyOf(bool has, const char* p) { return has ? 0x10000u | (uint8_t)p[0] << 8 | (uint8_t)p[1] : 0; }

  static bool hasPrefix(const char* text) { return text[0] && text[1] && text[2] == '|'; }

  void removeAt(int idx) {
    _count--;
    for (int i = idx; i < _count; i++) _entries[i] = _entries[i + 1];
  }

  void expire(uint32_t now) {
    for (int i = _count - 1; i >= 0; i--) {
      if ((uint32_t)(now - _entries[i].at) > COMPANION_CLI_ANSWER_MAX_AGE) removeAt(i);
    }
  }

  // The oldest question of the door with the most, counting the one that `asker` adds.
  int victim(const CompanionClientRef& asker) const {
    int best = 0, most = 0;
    for (int i = 0; i < _count; i++) {
      int n = _entries[i].who.target == asker.target ? 1 : 0;
      for (int j = 0; j < _count; j++) {
        if (_entries[i].who.target == _entries[j].who.target) n++;
      }
      if (n > most) {
        best = i;
        most = n;
      }
    }
    return best;
  }
};
