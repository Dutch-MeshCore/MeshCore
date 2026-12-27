#pragma once

#include <stdint.h>
#include <string.h>
#include <helpers/CompanionClientRef.h>

// Who asked a repeater's console, so that the answer goes to that connection only. An answer can
// hold a password: if it could belong to more than one, it has no owner. A command may start with
// two characters and '|', which the repeater repeats in its answer.
// `node` is the first 6 bytes of the public key, `now` a millisecond clock.
template <int N = 16>
class CompanionCliAskers {
public:
  // A question older than this no longer counts.
  static const uint32_t COMPANION_CLI_ANSWER_MAX_AGE = 2 * 60 * 1000UL;

  void note(const CompanionClientRef& who, const uint8_t* node, const char* text, uint32_t now) {
    expire(now);
    if (_count == N) removeAt(victim(who));
    Entry& e = _entries[_count++];
    e.who = who;
    memcpy(e.node, node, sizeof(e.node));
    e.has_prefix = hasPrefix(text);
    e.prefix[0] = e.has_prefix ? text[0] : 0;
    e.prefix[1] = e.has_prefix ? text[1] : 0;
    e.at = now;
  }

  // Connection 0: nobody. A question that is answered here is gone.
  CompanionClientRef owner(const uint8_t* node, const char* text, uint32_t now) {
    expire(now);
    const CompanionClientRef nobody = { 0, 0 };
    bool prefixed = hasPrefix(text);
    int found = -1;
    for (int i = 0; i < _count; i++) {
      const Entry& e = _entries[i];
      if (memcmp(e.node, node, sizeof(e.node)) != 0) continue;
      if (prefixed && !(e.has_prefix && e.prefix[0] == text[0] && e.prefix[1] == text[1])) continue;
      if (found < 0) {
        found = i;
      } else if (!sameClient(_entries[found].who, e.who)) {
        return nobody;
      } else if (!prefixed && _entries[found].has_prefix && !e.has_prefix) {
        found = i;   // an answer without a prefix is for a question without one
      }
    }
    if (found < 0) return nobody;
    CompanionClientRef who = _entries[found].who;
    removeAt(found);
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

  // The oldest question of the connection with the most, counting the one that `asker` adds.
  int victim(const CompanionClientRef& asker) const {
    int best = 0, most = 0;
    for (int i = 0; i < _count; i++) {
      int n = sameClient(_entries[i].who, asker) ? 1 : 0;
      for (int j = 0; j < _count; j++) {
        if (sameClient(_entries[i].who, _entries[j].who)) n++;
      }
      if (n > most) {
        best = i;
        most = n;
      }
    }
    return best;
  }
};
