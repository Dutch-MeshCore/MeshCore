#pragma once
#include "Sentinel.h"

namespace SentinelLog {
// Fixed-size uppercase MeshCore packet hash; no sender names or plaintext.
inline const char* decision(unsigned flags, Sentinel::Mode mode, bool dryrun) {
  if (Sentinel::score(flags)<Sentinel::threshold) return "candidate";
  return mode == Sentinel::Protect && !dryrun ? "blocked" : "would_block";
}

inline int format(char* out, size_t cap, uint32_t when, const uint8_t hash[8],
                  unsigned flags, Sentinel::Mode mode, bool dryrun) {
  char hex[17];
  static const char digits[] = "0123456789ABCDEF";
  for (unsigned i=0; i<8; ++i) {
    hex[2*i] = digits[hash[i] >> 4];
    hex[2*i+1] = digits[hash[i] & 15];
  }
  hex[16] = 0;
  return snprintf(out, cap, "SENTINEL,%lu,%s,%s,%s%s%s%s%s%s%s%s%s%s%s%s%s%s%s%s%s%s%s%sscore=%u\n",
                  (unsigned long)when, hex, decision(flags, mode, dryrun),
                  flags & Sentinel::Candidate ? "name|" : "",
                  flags & Sentinel::Campaign ? "campaign|" : "",
                  flags & Sentinel::EchoCopy ? "echo|" : "",
                  flags & Sentinel::DynamicEcho ? "dynamic|" : "",
                  flags & Sentinel::TextEcho ? "text_only|" : "",
                  flags & Sentinel::Exact ? "exact|" : "",
                  flags & Sentinel::Chain ? "chain|" : "",
                  flags & Sentinel::Role ? "role|" : "",
                  flags & Sentinel::TemplateMatch ? "template|" : "",
                  flags & Sentinel::Learned ? "learned|" : "",
                  flags & Sentinel::Timer ? "timer|" : "",
                  flags & Sentinel::Reviewed ? "reviewed|" : "",
                  flags & Sentinel::Burst ? "burst|" : "",
                  flags & Sentinel::Phrase ? "phrase|" : "",
                  flags & Sentinel::Dialogue ? "dialogue|" : "",
                  flags & Sentinel::Returning ? "repeat7d|" : "",
                  flags & Sentinel::Linked ? "link|" : "",
                  flags & Sentinel::Restart ? "resume|" : "",
                  flags & Sentinel::Reuse ? "reuse|" : "",
                  flags & Sentinel::NameReview ? "names|" : "",
                  Sentinel::score(flags));
}
}
