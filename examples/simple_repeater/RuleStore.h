#pragma once

#include "SenderRules.h"

// The sender and text rule lists on flash, for boards that hold more than the 8
// short rules /filter_prefs has room for.
//
//   - A list of at most 8 rules that all fit the old fields stays in
//     /filter_prefs, as it always was. No other file is needed.
//   - A larger list gets a file of its own, /filter_senders or /filter_texts.
//     /filter_prefs then has the first 8 rules that fit, for older firmware and
//     for when the file turns out damaged. A longer pattern is left out there
//     and never clipped: half a pattern matches far more than the whole one.
//   - Such a file is written beside the old one (".new"), which goes only when
//     the new one is complete. Adding rule 40 writes that one list, and neither
//     the other list nor /filter_prefs.
//
// File: "FRL1", the number of rules, then per rule its slot, prob, secs (2 bytes)
// and pattern length, then the pattern. A CRC-32 of all that ends the file.
// Header-only; File and FS are template parameters, so it is tested on `native`.
#ifndef DMC_NO_FILTER_BIG_RULES

namespace RuleStore {

  inline uint32_t crc32(uint32_t crc, const uint8_t* p, size_t n) {
    while (n--) {
      crc ^= *p++;
      for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return crc;
  }

  template <typename Old, typename Rule>
  inline bool fitsOld(const Rule& r) {
    return strlen(FilterRules::patternOf(r)) <= FilterRules::patternMax(Old());
  }

  template <typename To, typename From>
  inline void copyRule(To& to, const From& from) {
    memset(&to, 0, sizeof(to));
    strcpy(FilterRules::patternBuf(to), FilterRules::patternOf(from));
    to.secs = from.secs;
    to.prob = from.prob;
  }

  // The first rules that fit the old fields, in order. Returns true when that is
  // the whole list.
  template <typename Rule, typename Old>
  inline bool toOld(const Rule* rules, int count, Old* old) {
    memset(old, 0, FILTER_OLD_RULES * sizeof(Old));
    int n = 0;
    bool whole = true;
    for (int i = 0; i < count; i++) {
      if (FilterRules::patternOf(rules[i])[0] == '\0') continue;
      if (n < FILTER_OLD_RULES && fitsOld<Old>(rules[i])) copyRule(old[n++], rules[i]);
      else whole = false;
    }
    return whole;
  }

  template <typename Rule, typename Old>
  inline void fromOld(Rule* rules, int count, const Old* old) {
    memset(rules, 0, (size_t)count * sizeof(Rule));
    for (int i = 0; i < FILTER_OLD_RULES && i < count; i++) {
      if (FilterRules::patternOf(old[i])[0] != '\0') copyRule(rules[i], old[i]);
    }
  }

  // Older firmware has saved /filter_prefs since `rules` was written. Of the rules
  // it knew about, its version counts; the others are kept.
  template <typename Rule, typename Old>
  inline void mergeOld(Rule* rules, int count, const Old* old) {
    int known = 0;
    for (int i = 0; i < count && known < FILTER_OLD_RULES; i++) {
      const char* pattern = FilterRules::patternOf(rules[i]);
      if (pattern[0] == '\0' || !fitsOld<Old>(rules[i])) continue;
      known++;
      int at = -1;
      for (int o = 0; o < FILTER_OLD_RULES && at < 0; o++) {
        if (strcmp(FilterRules::patternOf(old[o]), pattern) == 0) at = o;
      }
      if (at < 0) memset(&rules[i], 0, sizeof(Rule));
      else copyRule(rules[i], old[at]);
    }
    for (int o = 0; o < FILTER_OLD_RULES; o++) {   // skips a pattern that is still listed
      FilterRules::addRule(rules, count, FilterRules::patternOf(old[o]), old[o].secs, old[o].prob);
    }
  }

  static const char MAGIC[] = "FRL1";

  template <typename File>
  struct Writer {
    File& file;
    uint32_t crc = 0xFFFFFFFFu;
    bool ok = true;
    explicit Writer(File& f) : file(f) { }
    void put(const void* data, size_t n) {
      const uint8_t* p = (const uint8_t*)data;
      crc = crc32(crc, p, n);
      if (ok && file.write(p, n) != n) ok = false;
    }
  };

  template <typename File, typename Rule>
  inline bool write(File& file, const Rule* rules, int count) {
    Writer<File> w(file);
    w.put(MAGIC, 4);
    uint8_t used = (uint8_t)FilterRules::countRules(rules, count);
    w.put(&used, 1);
    for (int i = 0; i < count; i++) {
      const char* pattern = FilterRules::patternOf(rules[i]);
      uint8_t len = (uint8_t)strlen(pattern);
      if (len == 0) continue;
      uint8_t rec[5 + sizeof(Rule)] = { (uint8_t)i, rules[i].prob, (uint8_t)rules[i].secs, (uint8_t)(rules[i].secs >> 8), len };
      memcpy(rec + 5, pattern, len);
      w.put(rec, 5 + (size_t)len);
    }
    uint32_t crc = w.crc;
    w.put(&crc, 4);
    return w.ok;
  }

  // Is all of it on flash? With its own CRC at the end, the CRC of a whole file is 0.
  template <typename File>
  inline bool isWhole(File& file) {
    uint32_t crc = 0xFFFFFFFFu;
    uint8_t part[32];
    int n;
    bool any = false;
    while ((n = file.read(part, sizeof(part))) > 0) {
      crc = crc32(crc, part, (size_t)n);
      any = true;
    }
    return any && crc == 0;
  }

  template <typename File>
  inline bool get(File& file, uint32_t& crc, void* data, size_t n) {
    if ((size_t)file.read((uint8_t*)data, n) != n) return false;
    crc = crc32(crc, (const uint8_t*)data, n);
    return true;
  }

  // False when the file is not whole; `rules` is then empty.
  template <typename File, typename Rule>
  inline bool read(File& file, Rule* rules, int count) {
    memset(rules, 0, (size_t)count * sizeof(Rule));
    uint32_t crc = 0xFFFFFFFFu;
    char magic[4];
    uint8_t used = 0;
    bool ok = get(file, crc, magic, 4) && memcmp(magic, MAGIC, 4) == 0 && get(file, crc, &used, 1);
    for (int r = 0; ok && r < used; r++) {
      uint8_t head[5];
      ok = get(file, crc, head, 5) && head[0] < count && head[4] > 0 && head[4] <= FilterRules::patternMax(rules[0]);
      if (!ok) break;
      Rule& rule = rules[head[0]];
      ok = get(file, crc, FilterRules::patternBuf(rule), head[4]);
      rule.prob = head[1];
      rule.secs = (uint16_t)(head[2] | (head[3] << 8));
    }
    uint32_t want = crc, have = 0, unused = 0;
    uint8_t extra;
    ok = ok && get(file, unused, &have, 4) && have == want && file.read(&extra, 1) != 1;
    if (!ok) memset(rules, 0, (size_t)count * sizeof(Rule));
    return ok;
  }
}
#endif
