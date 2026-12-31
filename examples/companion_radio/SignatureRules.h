#pragma once

#include <stdint.h>
#include <string.h>

#include "../simple_repeater/FilterStats.h"
#include "../simple_repeater/PathBlock.h"
#include "../simple_repeater/SenderRules.h"

// The user's own signatures: one rule with several conditions, which hides a channel
// message only when all of them match. A sender rule hides everything of one name and a
// text rule everything with one text; a signature is for what only the two together say.
// Header-only and free of radio, filesystem and clock, so it runs on `native`.

#define SIGNATURE_COUNT 8
#define SIGNATURE_MAX_HOPS 63

struct Signature {
  // Not the longer patterns of the sender and text rules: with those a whole signature does not fit in a reply.
  char sender[FILTER_OLD_SENDER_LEN];   // pattern as in a sender rule; '' = any
  char text[FILTER_OLD_TEXT_LEN];       // pattern as in a text rule; '' = any
  PathPrefix path;                  // a repeater in the route; len 0 = any
  uint8_t hops;                     // 1 = the number of hops counts too
  uint8_t hops_min, hops_max;

  bool empty() const { return sender[0] == '\0' && text[0] == '\0' && path.len == 0 && !hops; }
};

namespace Signatures {

  static const char HELP[] =
      "> filter sig [ list | get <n> | remove <n> | add ] sender=<p> text=<p> path=<hex> hops=<n or n-m>";

  // The route of a message. Without one, a condition on it does not match.
  struct Route {
    const uint8_t* path;
    uint8_t hash_size;
    uint8_t hops;
  };

  inline bool matches(const Signature& s, const FilterRules::GroupText& gt, const Route* route, uint8_t path_first) {
    if (s.empty()) return false;
    if ((s.hops || s.path.len > 0) && route == nullptr) return false;
    if (s.hops && (route->hops < s.hops_min || route->hops > s.hops_max)) return false;
    if (s.path.len > 0 && FilterPath::findMatchFirst(route->path, route->hash_size, route->hops, path_first, &s.path, 1) < 0) return false;
    if (s.sender[0] != '\0' && !FilterRules::matchName(s.sender, gt.sender, gt.sender_len)) return false;
    return s.text[0] == '\0' || FilterRules::matchText(s.text, gt.text, gt.text_len);
  }

  inline int find(const Signature* list, const FilterRules::GroupText& gt, const Route* route, uint8_t path_first) {
    for (int i = 0; i < SIGNATURE_COUNT; i++) {
      if (matches(list[i], gt, route, path_first)) return i;
    }
    return -1;
  }

  inline bool any(const Signature* list) {
    for (int i = 0; i < SIGNATURE_COUNT; i++) {
      if (!list[i].empty()) return true;
    }
    return false;
  }

  // "5" or "0-3".
  inline bool parseHops(const char* s, Signature* out) {
    char first[4];
    const char* dash = strchr(s, '-');
    size_t n = dash != nullptr ? (size_t)(dash - s) : strlen(s);
    if (n == 0 || n >= sizeof(first)) return false;
    memcpy(first, s, n);
    first[n] = '\0';
    long from, to;
    if (!FilterRules::parseUint(first, SIGNATURE_MAX_HOPS, &from)) return false;
    to = from;
    if (dash != nullptr && !FilterRules::parseUint(dash + 1, SIGNATURE_MAX_HOPS, &to)) return false;
    if (to < from) return false;
    out->hops = 1;
    out->hops_min = (uint8_t)from;
    out->hops_max = (uint8_t)to;
    return true;
  }

  // One "name=value". nullptr when it is right, else what is wrong with it.
  inline const char* parseCondition(const char* word, Signature* out) {
    const char* value = strchr(word, '=');
    if (value == nullptr || value[1] == '\0') return HELP;
    size_t n = (size_t)(value - word);
    value++;
    auto is = [&](const char* name) { return strlen(name) == n && strncmp(word, name, n) == 0; };
    if (is("sender") || is("text")) {
      bool sender = is("sender");
      char* to = sender ? out->sender : out->text;
      size_t cap = sender ? sizeof(out->sender) : sizeof(out->text);
      if (to[0] != '\0') return HELP;   // the same condition twice
      if (strlen(value) >= cap) return sender ? "> Filter: error sender max 15 chars" : "> Filter: error text max 23 chars";
      if (!FilterRules::validPattern(value)) return "> Filter: error bad <pattern> syntax";
      strcpy(to, value);
      return nullptr;
    }
    if (is("path")) {
      if (out->path.len > 0) return HELP;
      return FilterPath::parse(value, &out->path) ? nullptr : "> Filter: error path prefix is 2-8 hex digits";
    }
    if (is("hops")) {
      if (out->hops) return HELP;
      return parseHops(value, out) ? nullptr : "> Filter: error hops is 0-63, or a range such as 0-3";
    }
    return HELP;
  }

  // The conditions as `add` reads them.
  inline bool format(FilterStat::Buf& b, const Signature& s) {
    char one[2 * FILTER_PATH_MAX_LEN + 1];
    const char* gap = "";
    bool ok = true;
    if (s.sender[0] != '\0') { ok = b.add("sender=%s", s.sender); gap = " "; }
    if (s.text[0] != '\0') { ok = b.add("%stext=%s", gap, s.text) && ok; gap = " "; }
    if (s.path.len > 0) {
      FilterPath::format(one, sizeof(one), s.path);
      ok = b.add("%spath=%s", gap, one) && ok;
      gap = " ";
    }
    if (s.hops && s.hops_min == s.hops_max) ok = b.add("%shops=%u", gap, (unsigned)s.hops_min) && ok;
    else if (s.hops) ok = b.add("%shops=%u-%u", gap, (unsigned)s.hops_min, (unsigned)s.hops_max) && ok;
    return ok;
  }

  // After a load: a file edited by hand must not give a rule that reads past its text or matches everything.
  inline void sanitize(Signature* list) {
    for (int i = 0; i < SIGNATURE_COUNT; i++) {
      Signature& s = list[i];
      s.sender[sizeof(s.sender) - 1] = '\0';
      s.text[sizeof(s.text) - 1] = '\0';
      bool bad = s.path.len > FILTER_PATH_MAX_LEN || (s.hops && (s.hops_max > SIGNATURE_MAX_HOPS || s.hops_min > s.hops_max)) ||
                 (s.sender[0] != '\0' && !FilterRules::validPattern(s.sender)) || (s.text[0] != '\0' && !FilterRules::validPattern(s.text));
      if (bad) memset(&s, 0, sizeof(s));
    }
  }

  // `filter sig ...`. `counts` has the number of messages each one matched. Returns true when the list changed.
  inline bool command(Signature* list, uint32_t* counts, const char* line, char* reply, size_t cap) {
    char words[160];
    strncpy(words, line, sizeof(words) - 1);
    words[sizeof(words) - 1] = '\0';
    char* parts[8];
    int n = 0;
    for (char* p = words; *p != '\0' && n < 8; ) {
      while (*p == ' ') *p++ = '\0';
      if (*p == '\0') break;
      parts[n++] = p;
      while (*p != '\0' && *p != ' ') p++;
    }
    FilterStat::Buf b(reply, cap);
    const char* what = n > 2 ? parts[2] : "";
    long slot = 0;
    if (strcmp(what, "list") == 0) {
      // Whole ones only. ",more: 5" says where to go on.
      if (n > 3 && (!FilterRules::parseUint(parts[3], SIGNATURE_COUNT, &slot) || slot == 0)) {
        b.add("> Filter: error <n> range is 1-%d", SIGNATURE_COUNT);
        return false;
      }
      bool listed = false;
      for (int i = slot > 0 ? (int)slot - 1 : 0; i < SIGNATURE_COUNT; i++) {
        if (list[i].empty()) continue;
        char one[96];
        FilterStat::Buf o(one, sizeof(one));
        format(o, list[i]);
        if (listed && strlen(reply) + strlen(one) + sizeof(", 8 , more: 8") > cap) {
          b.add(", more: %d", i + 1);
          return false;
        }
        b.add("%s%d %s", listed ? ", " : "", i + 1, one);
        listed = true;
      }
      if (!listed) b.add("None");
      return false;
    }
    bool get = strcmp(what, "get") == 0;
    if (get || strcmp(what, "remove") == 0) {
      if (n < 4) {
        b.add("%s", HELP);
      } else if (!FilterRules::parseUint(parts[3], SIGNATURE_COUNT, &slot) || slot == 0) {
        b.add("> Filter: error <n> range is 1-%d", SIGNATURE_COUNT);
      } else if (list[slot - 1].empty()) {
        b.add(get ? "> empty" : "Failed");
      } else if (get) {
        b.add("> %lu ", (unsigned long)counts[slot - 1]);
        format(b, list[slot - 1]);
      } else {
        memset(&list[slot - 1], 0, sizeof(Signature));
        counts[slot - 1] = 0;
        b.add("> Filter: signature %ld removed", slot);
        return true;
      }
      return false;
    }
    if (strcmp(what, "add") != 0 || n < 4) {
      b.add("%s", HELP);
      return false;
    }
    Signature s;
    memset(&s, 0, sizeof(s));   // compared as a whole below
    for (int i = 3; i < n; i++) {
      const char* wrong = parseCondition(parts[i], &s);
      if (wrong != nullptr) {
        b.add("%s", wrong);
        return false;
      }
    }
    int free = -1;
    for (int i = SIGNATURE_COUNT - 1; i >= 0; i--) {
      if (list[i].empty()) free = i;
      else if (memcmp(&list[i], &s, sizeof(s)) == 0) {
        b.add("Failed");   // it is there already
        return false;
      }
    }
    if (free < 0) {
      b.add("Failed");
      return false;
    }
    list[free] = s;
    counts[free] = 0;
    b.add("> Filter: signature %d added", free + 1);
    return true;
  }

  // `filter stats sig`: "1: 12, 3: 0".
  inline void formatStats(const Signature* list, const uint32_t* counts, char* reply, size_t cap) {
    FilterStat::Buf b(reply, cap);
    bool listed = false;
    for (int i = 0; i < SIGNATURE_COUNT; i++) {
      if (list[i].empty()) continue;
      b.add("%s%d: %lu", listed ? ", " : "", i + 1, (unsigned long)counts[i]);
      listed = true;
    }
    if (!listed) b.add("None");
  }

}  // namespace Signatures
