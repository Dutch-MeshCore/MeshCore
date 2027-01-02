#pragma once
#include "SentinelPatterns.h"
#include <string.h>

// One bounded history per channel, oldest pair first. No plaintext retained.
// Name stems are heuristics. Neither fingerprint is an authenticated identity.
class SentinelDynamic {
  static const unsigned slots=128;
  struct Entry {
    uint64_t text;
    uint32_t stem, when;
  } entries[slots] = {};
  unsigned used=0;

  // Count emitted UTF-8 bytes under SentinelPatterns::fingerprint normalization.
  static bool longEnough(const char* b,size_t y) {
    while(y && SentinelPatterns::space(b[y-1])) --y;
    while(y && (b[y-1]=='.' || b[y-1]=='!' || b[y-1]=='?')) --y;
    unsigned n=0;
    for(size_t i=0;i<y;++i) {
      if(SentinelPatterns::space(b[i]) && (!i || SentinelPatterns::space(b[i-1]))) continue;
      if(++n>=24) return true;
    }
    return false;
  }
public:
  void clear() {
    memset(entries,0,sizeof entries);
    used=0;
  }
  bool inspect(const char* a,size_t x,const char* b,size_t y,uint32_t now) {
    if(!a || !b || !x || x>255 || y<24 || y>255) return false;
    while(x && *a==' ') { ++a; --x; }
    while(x && a[x-1]==' ') --x;
    while(x && SentinelPatterns::digit(a[x-1])) --x;
    while(x && SentinelPatterns::sep(a[x-1])) --x;
    if(!x || !longEnough(b,y)) return false;
    uint32_t stem=2166136261u;
    for(size_t i=0;i<x;++i)
      stem=(stem^uint8_t(SentinelPatterns::fold(a[i])))*16777619u;
    const uint64_t text=SentinelPatterns::fingerprint(b,y);
    unsigned others=0, removeAt=used;
    for(unsigned i=0;i<used;++i) {
      const Entry& e=entries[i];
      if(e.text!=text) continue;
      if(e.stem==stem) removeAt=i;
      else if(now>=e.when && now-e.when<=86400u) ++others;
    }
    // Refresh the existing pair or evict the least recently seen pair.
    if(removeAt==slots) removeAt=0;
    if(removeAt<used) {
      --used;
      if(removeAt<used)
        memmove(entries+removeAt,entries+removeAt+1,(used-removeAt)*sizeof(Entry));
    }
    entries[used++]={text,stem,now};
    return others>=2;
  }
};
