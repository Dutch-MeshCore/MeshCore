#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "FilterFeatures.h"

// Sender and text rules for decrypted group text: block, throttle (one match
// per N seconds slips past, the excess is dropped) and probabilistic dosing
// (the rule decides only that share of its matches). Rules are evaluated top
// to bottom; a rule that steps aside (failed roll, or a within-budget throttle
// pass) leaves the decision to the next rule, and the first rule that decides
// drops the packet. Header-only and dependency-free so it runs on `native`.

// The rule lists as every firmware stores them in /filter_prefs. This layout is
// fixed. A board with room for more keeps its lists in RuleStore.h's files, and
// here only the first rules that fit, for older firmware.
#define FILTER_OLD_RULES      8
#define FILTER_OLD_SENDER_LEN 16   // incl. NUL, like every length here
#define FILTER_OLD_TEXT_LEN   24

#define FILTER_WATCH_COUNT 4    // extra channels decrypted for the rules (Public is always)
#define FILTER_ALLOW_COUNT 8    // sender exceptions that skip the sender/text rules
#define FILTER_ALLOW_LEN   16   // their pattern; stored in /filter_prefs too

struct OldSenderRule {
  char name[FILTER_OLD_SENDER_LEN];   // exact name, or prefix when it ends in '*'; '' = empty slot
  uint16_t secs;                      // 0 = block, else throttle: one pass per secs
  uint8_t prob;                       // 1..100: share of matches the rule decides
  uint8_t reserved;
};

struct OldTextRule {
  char text[FILTER_OLD_TEXT_LEN];     // substring, or prefix when it starts with '^'; '' = empty slot
  uint16_t secs;
  uint8_t prob;
  uint8_t reserved;
};

#ifdef DMC_NO_FILTER_BIG_RULES
  #define FILTER_SENDER_RULES FILTER_OLD_RULES
  #define FILTER_TEXT_RULES   FILTER_OLD_RULES
  #define FILTER_SENDER_LEN   FILTER_OLD_SENDER_LEN
  #define FILTER_TEXT_LEN     FILTER_OLD_TEXT_LEN
  typedef OldSenderRule SenderRule;
  typedef OldTextRule TextRule;
#else
  #define FILTER_SENDER_LEN   49
  #define FILTER_TEXT_LEN     65
  // The settings of an nRF52 share 28 KB of flash, and a list is written beside
  // the old one. Text rules are the ones that run out, so those get the room. A
  // companion (it sets MAX_CONTACTS) also has its contacts and channels to keep.
  #if defined(NRF52_PLATFORM) && defined(MAX_CONTACTS)
    #define FILTER_SENDER_RULES 16
    #define FILTER_TEXT_RULES   32
  #elif defined(NRF52_PLATFORM)
    #define FILTER_SENDER_RULES 32
    #define FILTER_TEXT_RULES   64
  #else
    #define FILTER_SENDER_RULES 64
    #define FILTER_TEXT_RULES   64
  #endif

struct SenderRule {
  char name[FILTER_SENDER_LEN];
  uint8_t prob;
  uint16_t secs;
};

struct TextRule {
  char text[FILTER_TEXT_LEN];
  uint8_t prob;
  uint16_t secs;
};
#endif

// A sender let through on a channel even when a sender or text rule would
// drop its message. `name` takes the same patterns as a sender rule.
struct AllowRule {
  char name[FILTER_ALLOW_LEN];    // sender pattern; '' = empty slot
  uint8_t channel;                // channel hash byte the exception applies to
  uint8_t any;                    // 1 = every watched channel (channel unused)
};

namespace FilterRules {

  inline const char* patternOf(const SenderRule& r) { return r.name; }
  inline const char* patternOf(const TextRule& r) { return r.text; }
#ifndef DMC_NO_FILTER_BIG_RULES
  inline const char* patternOf(const OldSenderRule& r) { return r.name; }
  inline const char* patternOf(const OldTextRule& r) { return r.text; }
#endif

  struct GroupText {
    const char* sender;
    size_t sender_len;
    const char* text;
    size_t text_len;
  };

  // Splits a decrypted GRP_TXT plaintext (4-byte timestamp, flags byte, then
  // "Sender: text") into its sender and text. Only plain text (txt_type 0)
  // carries that shape; anything else is rejected. Neither slice is
  // NUL-terminated.
  inline bool parseGroupText(const uint8_t* data, int len, GroupText* out) {
    if (data == nullptr || out == nullptr || len < 6) return false;
    if ((data[4] >> 2) != 0) return false;   // TXT_TYPE_PLAIN only

    const char* body = (const char*)data + 5;
    size_t n = (size_t)len - 5;
    size_t end = 0;
    while (end < n && body[end] != '\0') end++;
    n = end;

    for (size_t i = 0; i + 1 < n; i++) {
      if (body[i] != ':' || body[i + 1] != ' ') continue;
      if (i == 0) return false;   // no sender
      out->sender = body;
      out->sender_len = i;
      out->text = body + i + 2;
      out->text_len = n - i - 2;
      return true;
    }
    return false;
  }

  // ---- patterns ------------------------------------------------------------------
  //
  // A pattern is one or more alternatives separated by '|'; it matches when any
  // alternative does. Within an alternative:
  //   [abc] [a-z] [^0-9]   one byte from (or, with '^', not from) the class
  //   x{n} x{n,} x{n,m}    the previous item n times, at least n, n to m times
  //   .{n,m}               any byte, counted ('.' is literal unless '{' follows)
  //   \s                   one whitespace byte (space, tab, LF, VT, FF, CR), also
  //                        inside a class; the CLI splits commands on spaces, so
  //                        this is the only way to match a space
  //   \c                   c literally (\| \[ \{ \$ \* \\ ...); a trailing \ is literal
  // and, as before: a sender alternative is matched whole unless it ends in
  // '*' (prefix), a text alternative is a substring unless it starts with '^'
  // (prefix); a text alternative ending in '$' must end the text. Everything
  // else is literal, so a pattern without these characters keeps the exact
  // meaning it always had, and takes the old byte-compare path. Matching is
  // byte-wise and case-sensitive. A hard step budget bounds the backtracking:
  // a pattern that runs out of it counts as no match (the packet is forwarded).
  // All patterns tried on one message share a second budget, see Budget.

  static const int MATCH_STEPS = 4096;       // one pattern
  // All patterns on one message. An nRF52 does this many in about 35 ms at worst
  // (counted instructions, 64 MHz), an ESP32 in less.
#if defined(DMC_NO_FILTER_BIG_RULES)
  static const int MESSAGE_STEPS = (3 * FILTER_OLD_RULES) * MATCH_STEPS;   // 8 rules each: no shared limit
#elif defined(NRF52_PLATFORM)
  static const int MESSAGE_STEPS = 4 * MATCH_STEPS;
#else
  static const int MESSAGE_STEPS = 8 * MATCH_STEPS;
#endif
  static const int COUNT_MAX = 64;

  // What is left for this message. A radio must not miss packets because someone
  // sends a text that its patterns are slow on, so once this is used up the rest
  // of the extended patterns do not match. Plain patterns cost next to nothing
  // and are always tried.
  struct Budget {
    int left = MESSAGE_STEPS;
    bool cut = false;   // a pattern ran out of steps, its own or the shared ones
  };

  // True when the pattern uses any of the extended syntax above.
  inline bool isExtended(const char* p) {
    if (p == nullptr) return false;
    for (; *p; p++) {
      char c = *p;
      if (c == '[' || c == '{' || c == '|' || c == '\\' || c == '$') return true;
    }
    return false;
  }

  struct Atom {
    const char* cls;     // class body (after '[' and any '^'), or nullptr
    const char* cls_end;
    bool neg;
    bool any;
    bool ws;             // \s: any whitespace byte
    uint8_t lit;
    uint8_t min, max;
  };

  // Reads a count "{n}", "{n,}" or "{n,m}" at p. Returns the byte after it,
  // or nullptr when malformed.
  inline const char* parseCount(const char* p, const char* end, uint8_t* min, uint8_t* max) {
    if (p >= end || *p != '{') return nullptr;
    p++;
    int a = 0, b = -1, digits = 0;
    while (p < end && *p >= '0' && *p <= '9') { a = a * 10 + (*p++ - '0'); if (++digits > 2) return nullptr; }
    if (digits == 0) return nullptr;
    if (p < end && *p == ',') {
      p++;
      digits = 0;
      int v = 0;
      while (p < end && *p >= '0' && *p <= '9') { v = v * 10 + (*p++ - '0'); if (++digits > 2) return nullptr; }
      b = digits ? v : COUNT_MAX;
    } else {
      b = a;
    }
    if (p >= end || *p != '}') return nullptr;
    if (a > COUNT_MAX || b > COUNT_MAX || b < a || b == 0) return nullptr;
    *min = (uint8_t)a;
    *max = (uint8_t)b;
    return p + 1;
  }

  // Reads one item (with its optional count) at p. Returns the byte after it,
  // or nullptr when the syntax is broken.
  inline const char* parseAtom(const char* p, const char* end, Atom* a) {
    if (p >= end) return nullptr;
    a->cls = nullptr;
    a->cls_end = nullptr;
    a->neg = false;
    a->any = false;
    a->ws = false;
    a->lit = 0;
    a->min = a->max = 1;

    if (*p == '[') {
      p++;
      if (p < end && *p == '^') { a->neg = true; p++; }
      a->cls = p;
      bool first = true;
      while (p < end && (*p != ']' || first)) {   // a ']' right after '[' is a member
        if (*p == '\\') { p++; if (p >= end) return nullptr; }
        p++;
        first = false;
      }
      if (p >= end) return nullptr;   // unclosed class
      a->cls_end = p;
      if (a->cls == a->cls_end) return nullptr;
      p++;
    } else if (*p == '\\') {
      if (p + 1 >= end) {   // a trailing '\' has nothing to escape: it is literal
        a->lit = '\\';
        p++;
      } else if (p[1] == 's') {
        a->ws = true;
        p += 2;
      } else {
        a->lit = (uint8_t)p[1];
        p += 2;
      }
    } else if (*p == '.' && p + 1 < end && p[1] == '{') {
      a->any = true;
      p++;
    } else if (*p == '{') {
      return nullptr;   // a count with nothing to count
    } else {
      a->lit = (uint8_t)*p++;
    }

    if (p < end && *p == '{') return parseCount(p, end, &a->min, &a->max);
    return p;
  }

  inline bool isSpace(uint8_t c) {
    return c == ' ' || (c >= '\t' && c <= '\r');   // tab, LF, VT, FF, CR
  }

  inline bool classHas(const Atom& a, uint8_t c) {
    bool in = false;
    const char* p = a.cls;
    while (p < a.cls_end && !in) {
      if (p[0] == '\\' && p + 1 < a.cls_end && p[1] == 's') {   // \s member; it never starts a range
        p += 2;
        if (isSpace(c)) in = true;
        continue;
      }
      uint8_t lo;
      if (*p == '\\' && p + 1 < a.cls_end) { lo = (uint8_t)p[1]; p += 2; }
      else lo = (uint8_t)*p++;
      uint8_t hi = lo;
      if (p + 1 < a.cls_end && *p == '-') {   // range, unless the '-' ends the class
        p++;
        if (*p == '\\' && p + 1 < a.cls_end) { hi = (uint8_t)p[1]; p += 2; }
        else hi = (uint8_t)*p++;
      }
      if (c >= lo && c <= hi) in = true;
    }
    return in != a.neg;
  }

  inline bool atomHas(const Atom& a, uint8_t c) {
    if (a.any) return true;
    if (a.ws) return isSpace(c);
    if (a.cls != nullptr) return classHas(a, c);
    return c == a.lit;
  }

  // The nRF52 boards build for speed, and the compiler then puts a copy of the matcher in every
  // caller, 6 KB each. One copy is fast enough for a name and a line of text.
#define FILTER_ONE_COPY __attribute__((noinline, noclone))

  // An item that may still give back bytes: `next` is what follows it, `at` where
  // it started, `k` the count to try next.
  struct Choice {
    const char* next;
    int16_t at, k, min;
  };
  // Only an item with a count range makes a choice, and the shortest is "a{1,}".
  static const int MAX_CHOICES = 80 / 5;
  static_assert(FILTER_TEXT_LEN <= 80 && FILTER_SENDER_LEN <= 80, "MAX_CHOICES is too small for a longer pattern");

  // Does the item sequence [p, end) match s from i, ending at n when anchored?
  // A loop and not a recursion per item: the nRF52 loop task has 4 KB of stack.
  FILTER_ONE_COPY inline bool matchSeq(const char* p, const char* end, const char* s, size_t n, size_t i,
                       bool anchor_end, int* steps) {
    Choice open[MAX_CHOICES];
    int depth = 0;
    for (;;) {
      if (--(*steps) < 0) return false;
      bool fits;
      if (p >= end) {
        if (!anchor_end || i == n) return true;
        fits = false;
      } else {
        Atom a;
        const char* next = parseAtom(p, end, &a);
        if (next == nullptr) return false;

        // greedy: take as many as allowed, then give back one at a time
        size_t k = 0;
        while (k < a.max && i + k < n) {
          if (--(*steps) < 0) return false;
          if (!atomHas(a, (uint8_t)s[i + k])) break;
          k++;
        }
        fits = k >= a.min;
        if (fits) {
          if (k > a.min) {
            if (depth == MAX_CHOICES) return false;
            open[depth].next = next;
            open[depth].at = (int16_t)i;
            open[depth].k = (int16_t)(k - 1);
            open[depth].min = a.min;
            depth++;
          }
          i += k;
          p = next;
        }
      }
      if (fits) continue;
      if (depth == 0) return false;
      Choice& c = open[depth - 1];
      i = (size_t)(c.at + c.k);
      p = c.next;
      if (c.k-- == c.min) depth--;
    }
  }

  // Number of backslashes right before `at`: odd means `at` is escaped.
  inline bool escaped(const char* begin, const char* at) {
    int bs = 0;
    while (at > begin && at[-1] == '\\') { at--; bs++; }
    return (bs & 1) != 0;
  }

  // One alternative [p, end). `name`: sender semantics, else text semantics.
  inline bool matchAlt(const char* p, const char* end, const char* s, size_t n, bool name, int* steps) {
    bool anchor_start = name;
    bool anchor_end = name;
    if (name) {
      if (end > p && end[-1] == '*' && !escaped(p, end - 1)) { end--; anchor_end = false; }
      else if (end > p && end[-1] == '$' && !escaped(p, end - 1)) end--;
      if (p == end) return !anchor_end;   // a lone '*' matches every sender
    } else {
      if (p < end && *p == '^') { p++; anchor_start = true; }
      if (end > p && end[-1] == '$' && !escaped(p, end - 1)) { end--; anchor_end = true; }
      if (p == end) return false;
    }
    if (anchor_start) return matchSeq(p, end, s, n, 0, anchor_end, steps);

    // Most positions fail on the first item. Pass over those here: it is a
    // fraction of the work, so a step counts for eight of them.
    Atom first;
    if (parseAtom(p, end, &first) == nullptr) return false;
    bool skip = first.min > 0;
    if (skip && (*steps -= (int)(n / 8) + 1) < 0) return false;
    for (size_t i = 0; i < n; i++) {
      if (skip && !atomHas(first, (uint8_t)s[i])) continue;
      if (matchSeq(p, end, s, n, i, anchor_end, steps)) return true;
      if (*steps < 0) return false;
    }
    return false;
  }

  // Finds the end of the alternative starting at p ('|' outside a class).
  inline const char* altEnd(const char* p) {
    bool in_class = false;
    const char* cls_start = nullptr;
    while (*p) {
      if (*p == '\\' && p[1]) { p += 2; continue; }
      if (in_class) {
        if (*p == ']' && p != cls_start) in_class = false;
      } else if (*p == '[') {
        in_class = true;
        cls_start = p[1] == '^' ? p + 2 : p + 1;
      } else if (*p == '|') {
        break;
      }
      p++;
    }
    return p;
  }

  FILTER_ONE_COPY inline bool matchPattern(const char* pattern, const char* s, size_t n, bool name, Budget* budget) {
    int start = budget != nullptr && budget->left < MATCH_STEPS ? budget->left : MATCH_STEPS;
    int steps = start;
    bool hit = false;
    const char* p = pattern;
    while (steps > 0) {
      const char* e = altEnd(p);
      hit = matchAlt(p, e, s, n, name, &steps);
      if (hit || steps < 0 || *e != '|') break;
      p = e + 1;
    }
    if (budget != nullptr) {
      if (!hit && steps <= 0) budget->cut = true;
      budget->left -= start - (steps > 0 ? steps : 0);
    }
    return hit;
  }

  // Syntax check for the CLI: every alternative non-empty and well-formed.
  inline bool validPattern(const char* pattern) {
    if (pattern == nullptr || pattern[0] == '\0') return false;
    if (!isExtended(pattern)) return true;
    const char* p = pattern;
    for (;;) {
      const char* e = altEnd(p);
      if (e == p) return false;   // empty alternative
      const char* q = p;
      if (*q == '^') q++;
      const char* stop = e;
      if (stop > q && (stop[-1] == '$' || stop[-1] == '*') && !escaped(q, stop - 1)) stop--;
      while (q < stop) {
        Atom a;
        q = parseAtom(q, stop, &a);
        if (q == nullptr) return false;
      }
      if (*e != '|') return true;
      p = e + 1;
    }
  }

  // Exact match, or prefix match when the pattern ends in '*' (a lone '*'
  // matches every sender), plus the extended syntax above. Case-sensitive.
  inline bool matchName(const char* pattern, const char* s, size_t n, Budget* budget = nullptr) {
    if (pattern == nullptr || pattern[0] == '\0' || s == nullptr) return false;
    if (isExtended(pattern)) return matchPattern(pattern, s, n, true, budget);
    size_t plen = strlen(pattern);
    if (pattern[plen - 1] == '*') {
      plen--;
      return n >= plen && memcmp(s, pattern, plen) == 0;
    }
    return n == plen && memcmp(s, pattern, plen) == 0;
  }

  // Substring match, or prefix match when the pattern starts with '^', plus
  // the extended syntax above. Case-sensitive; `s` need not be NUL-terminated.
  inline bool matchText(const char* pattern, const char* s, size_t n, Budget* budget = nullptr) {
    if (pattern == nullptr || pattern[0] == '\0' || s == nullptr) return false;
    if (isExtended(pattern)) return matchPattern(pattern, s, n, false, budget);
    if (pattern[0] == '^') {
      const char* p = pattern + 1;
      size_t plen = strlen(p);
      if (plen == 0) return false;
      return n >= plen && memcmp(s, p, plen) == 0;
    }
    size_t plen = strlen(pattern);
    if (plen > n) return false;
    for (size_t i = 0; i + plen <= n; i++) {
      if (s[i] == pattern[0] && memcmp(s + i, pattern, plen) == 0) return true;
    }
    return false;
  }

  // Ordered first-match evaluation. Returns the slot of the rule that decided
  // to drop, or -1 when every rule stepped aside or none matched. `rnd100` is
  // a roll in 0..99; `last_pass` (millis, 0 = never) and `passes` are per-slot
  // throttle state the caller owns. Unsigned subtraction keeps the window
  // correct across the millis wrap.
  template <typename Rule, typename Match>
  inline int evaluate(const Rule* rules, int count, uint32_t now_ms, uint8_t rnd100,
                      uint32_t* last_pass, uint32_t* passes, Match match) {
    if (rules == nullptr || last_pass == nullptr) return -1;
    for (int i = 0; i < count; i++) {
      const Rule& r = rules[i];
      if (patternOf(r)[0] == '\0') continue;
      if (!match(r)) continue;
      if (r.prob < 100 && rnd100 >= r.prob) continue;   // failed roll: step aside
      if (r.secs > 0) {
        uint32_t window = (uint32_t)r.secs * 1000UL;
        if (last_pass[i] == 0 || now_ms - last_pass[i] >= window) {
          last_pass[i] = now_ms != 0 ? now_ms : 1;   // within budget: pass, start a new window
          if (passes != nullptr) passes[i]++;
          continue;
        }
      }
      return i;
    }
    return -1;
  }

  // ---- list editing (CLI add / remove) ----------------------------------------

  inline char* patternBuf(SenderRule& r) { return r.name; }
  inline char* patternBuf(TextRule& r) { return r.text; }
  inline size_t patternMax(const SenderRule&) { return FILTER_SENDER_LEN - 1; }
  inline size_t patternMax(const TextRule&) { return FILTER_TEXT_LEN - 1; }
#ifndef DMC_NO_FILTER_BIG_RULES
  inline char* patternBuf(OldSenderRule& r) { return r.name; }
  inline char* patternBuf(OldTextRule& r) { return r.text; }
  inline size_t patternMax(const OldSenderRule&) { return FILTER_OLD_SENDER_LEN - 1; }
  inline size_t patternMax(const OldTextRule&) { return FILTER_OLD_TEXT_LEN - 1; }
#endif

  // Stores a rule in the first free slot. Fails on an empty or over-long
  // pattern, a pattern already present, or a full list.
  template <typename Rule>
  inline bool addRule(Rule* rules, int count, const char* pattern, uint16_t secs, uint8_t prob) {
    if (rules == nullptr || count <= 0) return false;
    size_t max_len = patternMax(rules[0]);
    if (pattern == nullptr || pattern[0] == '\0' || strlen(pattern) > max_len) return false;
    if (!validPattern(pattern)) return false;

    int free_slot = -1;
    for (int i = 0; i < count; i++) {
      char* pat = patternBuf(rules[i]);
      if (pat[0] == '\0') {
        if (free_slot < 0) free_slot = i;
      } else if (strcmp(pat, pattern) == 0) {
        return false;   // already present
      }
    }
    if (free_slot < 0) return false;

    Rule& r = rules[free_slot];
    memset(&r, 0, sizeof(r));
    strncpy(patternBuf(r), pattern, max_len);
    r.secs = secs;
    r.prob = prob;
    return true;
  }

  // Clears the rule with exactly this pattern. Returns its slot, so the caller
  // can reset per-slot state, or -1 when there is none.
  template <typename Rule>
  inline int removeRule(Rule* rules, int count, const char* pattern) {
    if (rules == nullptr || pattern == nullptr || pattern[0] == '\0') return -1;
    for (int i = 0; i < count; i++) {
      if (strcmp(patternBuf(rules[i]), pattern) == 0) {
        memset(&rules[i], 0, sizeof(Rule));
        return i;
      }
    }
    return -1;
  }

  template <typename Rule>
  inline bool anyRule(const Rule* rules, int count) {
    if (rules == nullptr) return false;
    for (int i = 0; i < count; i++) {
      if (patternOf(rules[i])[0] != '\0') return true;
    }
    return false;
  }

  template <typename Rule>
  inline int countRules(const Rule* rules, int count) {
    int used = 0;
    for (int i = 0; i < count; i++) used += patternOf(rules[i])[0] != '\0';
    return used;
  }

  // After a load: whatever the file held, a pattern ends and a share is 1-100.
  template <typename Rule>
  inline void sanitizeRules(Rule* rules, int count) {
    for (int i = 0; i < count; i++) {
      patternBuf(rules[i])[patternMax(rules[i])] = '\0';
      if (rules[i].prob == 0 || rules[i].prob > 100) rules[i].prob = 100;
    }
  }

  inline bool parseUint(const char* s, long max, long* out) {
    if (s == nullptr || s[0] == '\0') return false;
    for (const char* p = s; *p; p++) {
      if (*p < '0' || *p > '9') return false;
    }
    long v = strtol(s, nullptr, 10);
    if (v < 0 || v > max) return false;
    *out = v;
    return true;
  }

  // A whole CLI number: an optional '-' and digits, nothing else. atol() reads
  // "GRP_TXT" or "3x" as 0 or 3, so a typo silently set something else. Like
  // atol() on a 32-bit long, a longer number saturates at +-2147483647, so a
  // value accepted before is still accepted the same way.
  inline bool parseLong(const char* s, long* out) {
    if (s == nullptr || out == nullptr) return false;
    bool neg = *s == '-';
    if (neg) s++;
    if (*s == '\0') return false;
    int64_t v = 0;
    for (; *s; s++) {
      if (*s < '0' || *s > '9') return false;
      v = v * 10 + (*s - '0');
      if (v > 2147483647) v = 2147483647;
    }
    *out = (long)(neg ? -v : v);
    return true;
  }

  // Optional CLI arguments of a rule: `[secs] [prob]`. Missing = block, 100%.
  // 0% is rejected: a rule that never decides is a disabled rule, remove it.
  inline bool parseArgs(const char* secs_str, const char* prob_str, uint16_t* secs, uint8_t* prob) {
    long s = 0, p = 100;
    if (secs_str != nullptr && !parseUint(secs_str, 65535, &s)) return false;
    if (prob_str != nullptr && (!parseUint(prob_str, 100, &p) || p == 0)) return false;
    *secs = (uint16_t)s;
    *prob = (uint8_t)p;
    return true;
  }

  // ---- allow exceptions --------------------------------------------------------

  inline bool sameScope(const AllowRule& r, uint8_t channel, bool any) {
    return any ? r.any != 0 : (r.any == 0 && r.channel == channel);
  }

  // Stores an exception in the first free slot. Fails on a bad pattern, the
  // same pattern already present for the same channel scope, or a full list.
  inline bool addAllow(AllowRule* rules, int count, const char* pattern, uint8_t channel, bool any) {
    if (rules == nullptr || pattern == nullptr || !validPattern(pattern) || strlen(pattern) > FILTER_ALLOW_LEN - 1) return false;
    int free_slot = -1;
    for (int i = 0; i < count; i++) {
      if (rules[i].name[0] == '\0') {
        if (free_slot < 0) free_slot = i;
      } else if (strcmp(rules[i].name, pattern) == 0 && sameScope(rules[i], channel, any)) {
        return false;
      }
    }
    if (free_slot < 0) return false;
    AllowRule& r = rules[free_slot];
    memset(&r, 0, sizeof(r));
    strncpy(r.name, pattern, FILTER_ALLOW_LEN - 1);
    r.channel = any ? 0 : channel;
    r.any = any ? 1 : 0;
    return true;
  }

  // Clears the exception with exactly this pattern and scope; its slot, or -1.
  inline int removeAllow(AllowRule* rules, int count, const char* pattern, uint8_t channel, bool any) {
    if (rules == nullptr || pattern == nullptr || pattern[0] == '\0') return -1;
    for (int i = 0; i < count; i++) {
      if (rules[i].name[0] != '\0' && strcmp(rules[i].name, pattern) == 0 && sameScope(rules[i], channel, any)) {
        memset(&rules[i], 0, sizeof(AllowRule));
        return i;
      }
    }
    return -1;
  }

  inline bool anyAllow(const AllowRule* rules, int count) {
    for (int i = 0; i < count; i++) {
      if (rules[i].name[0] != '\0') return true;
    }
    return false;
  }

  // Slot of the first exception covering this sender on this channel, or -1.
  inline int findAllow(const AllowRule* rules, int count, uint8_t channel, const char* sender, size_t len,
                       Budget* budget = nullptr) {
    if (rules == nullptr) return -1;
    for (int i = 0; i < count; i++) {
      const AllowRule& r = rules[i];
      if (r.name[0] == '\0') continue;
      if (!r.any && r.channel != channel) continue;
      if (matchName(r.name, sender, len, budget)) return i;
    }
    return -1;
  }
}
