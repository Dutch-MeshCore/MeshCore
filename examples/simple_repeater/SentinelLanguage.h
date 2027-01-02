#pragma once
#include "SentinelPatterns.h"
#include <string.h>

// Six-token fragments, one channel per instance. No plaintext retained.
class SentinelLanguage {
#if defined(ESP32_PLATFORM)
  static const unsigned slots=511;
#else
  static const unsigned slots=255;
#endif
  struct Entry { uint32_t phrase, stem, when; } ring[slots]={};
  unsigned next=0, used=0;
  static uint32_t digest(const char* p,size_t n) {
    uint32_t h=2166136261u;
    for(size_t i=0;i<n;++i) h=(h^uint8_t(SentinelPatterns::fold(p[i])))*16777619u;
    return h;
  }
  static unsigned category(const char* p,size_t n) {
    static const char* const vocab[]={
      "goedemorgen middag goedenmiddag goedemiddag goedenavond goedendag hallo hoi dag goedenacht beste",
      "node antenne batterij accu repeater companion heltec t114 signaal ontvangst bereik firmware meshcore lora zolder",
      "ontvangt horen gehoord testen test testbericht ziet verstuurd verzonden ontvangen werkt komt tips iemand",
      "groeten groet groetjes slaap prettige fijne fijn bedankt dank succes 73 later",
      "amsterdam rotterdam utrecht breda eindhoven leeuwarden groningen haarlem zwolle tilburg amersfoort maastricht leiden nijmegen purmerend roosendaal arnhem delft enschede alkmaar apeldoorn denbosch vlissingen",
    };
    if(n>16) return 0;
    for(unsigned i=0;i<5;++i) {
      const char* a=vocab[i];
      while(*a) {
        const char* end=strchr(a,' ');
        size_t len=end?size_t(end-a):strlen(a);
        if(len==n) {
          size_t j=0;
          while(j<n && SentinelPatterns::fold(p[j])==a[j]) ++j;
          if(j==n) return 1u<<i;
        }
        if(!end) break;
        a=end+1;
      }
    }
    return 0;
  }
  bool observe(uint32_t phrase,uint32_t stem,uint32_t now) {
    bool found=false,hit=false;
    uint32_t first=0;
    for(unsigned i=0;i<used;++i) {
      const Entry& e=ring[i];
      if(e.phrase!=phrase || e.stem==stem || now<e.when || now-e.when>86400u) continue;
      if(found && first!=e.stem) { hit=true; break; }
      first=e.stem;
      found=true;
    }
    ring[next]={phrase,stem,now};
    if(used<slots) ++used;
    if(++next==slots) next=0;
    return hit;
  }
public:
  void clear(){ used=next=0; memset(ring,0,sizeof ring); }
  unsigned inspect(const char* a,size_t x,const char* b,size_t y,uint32_t now,bool learn=true) {
    if(!a || !b || x>255 || y>255) return 0;
    while(x && *a==' ') { ++a; --x; }
    while(x && a[x-1]==' ') --x;
    while(x && SentinelPatterns::digit(a[x-1])) --x;
    while(x && SentinelPatterns::sep(a[x-1])) --x;
    const uint32_t stem=digest(a,x);
    unsigned count=0,categories=0,flags=0;
    uint32_t words[6]={};
    for(size_t i=0;i<y;) {
      if(!SentinelPatterns::word(b[i])) { ++i; continue; }
      size_t start=i;
      while(i<y && SentinelPatterns::word(b[i])) ++i;
      categories|=category(b+start,i-start);
      words[count%6]=digest(b+start,i-start);
      if(++count>=6 && x && learn) {
        uint32_t h=2166136261u;
        for(unsigned j=0;j<6;++j) h=(h^words[(count+j)%6])*16777619u;
        if(observe(h,stem,now)) flags|=32768u;
      }
    }
    unsigned distinct=0;
    for(unsigned c=categories;c;c&=c-1) ++distinct;
    if(count>=6 && distinct>=3 && (categories&6)) flags|=65536u;
    return flags;
  }
};
