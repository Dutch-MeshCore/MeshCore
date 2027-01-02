#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include "SentinelDynamic.h"
#include "SentinelNames.h"
#include "SentinelLanguage.h"
#include "SentinelReviewed.h"
// One instance for Public. All times are local receipt seconds.
class Sentinel {
#if defined(ESP32_PLATFORM)
  static const unsigned slots = 256;
#else
  static const unsigned slots = 128;
#endif
  struct Echo {
    uint64_t key;
    uint32_t when;
    uint16_t namePad, textPad;
  } cache[slots] = {};
  struct Profile {
    uint32_t when, number;
    bool valid;
  } recent[5] = {};
  unsigned cursor = 0;
  uint32_t hits = 0, strong = 0, echoes = 0, returning = 0;
  uint32_t dynamicEchoes = 0, textEchoes = 0;
  static char lower(char c) { return c >= 'A' && c <= 'Z' ? c+32 : c; }
  static bool equal(const char* p, size_t n, const char* word) {
    if (strlen(word)!=n) return false;
    for (size_t i=0;i<n;++i) if(lower(p[i])!=word[i]) return false;
    return true;
  }
  static bool context(const char* p, size_t n) {
    static const char* const words[]={"japie","baas","groenestad","adriaan","bassie","pikkeboeven","boeven","baron"};
    size_t start=0;
    for(size_t i=0;i<=n;++i) {
      if(i<n && lower(p[i])>='a' && lower(p[i])<='z') continue;
      if(i>start) for(auto w:words) if(equal(p+start,i-start,w)) return true;
      start=i+1;
    }
    return false;
  }
  static uint64_t mix(uint64_t h,const char* p,size_t n) {
    for(size_t i=0;i<n;++i) h=(h^uint8_t(p[i]))*1099511628211ULL;
    return h;
  }
public:
  enum Mode { Disabled, Monitor, Protect };
  Mode mode = Protect;
  enum Signal { Candidate=1, Campaign=2, EchoCopy=4, Returning=8,
                DynamicEcho=16, TextEcho=32, Exact=64, Chain=128,
                Role=256, TemplateMatch=512, Learned=1024, High=2048, Timer=4096, Reviewed=8192, Burst=16384,
                Phrase=32768, Dialogue=65536, Linked=131072, Restart=262144, Reuse=524288, NameReview=1048576, All=NameReview|Reuse|Linked|Restart|2047|Timer|Reviewed|Burst|Phrase|Dialogue };
private:
  SentinelDynamic learned;
  SentinelLanguage language;
  struct History { uint32_t total, last, runs, inRun; } profiles[20]={};
  SentinelWindow reuse;
  SentinelNames nameReview;
  static unsigned ruleBit(unsigned i) { return 1u<<(i+(i>=11)); }
  uint32_t learnedHits=0, highHits=0;
  unsigned active=All;
  uint32_t timerHits=0;
  uint32_t exact=0,chain=0,role=0,templates=0;
  struct Arrival { uint32_t stem, when; } arrivals[8]={};
  unsigned nextArrival=0;
  uint32_t reviewedHits=0, burstHits=0;
  // Only compare recent echo candidates. This never contributes blocking points.
  bool burst(const char* a,size_t x,uint32_t now) {
    while(x && *a==' ') { ++a; --x; }
    while(x && SentinelPatterns::digit(a[x-1])) --x;
    while(x && SentinelPatterns::sep(a[x-1])) --x;
    if(!x) return false;
    uint32_t stem=2166136261u;
    for(size_t i=0;i<x;++i)
      stem=(stem^uint8_t(SentinelPatterns::fold(a[i])))*16777619u;
    if(!stem) stem=1;
    uint32_t other=0;
    bool match=false;
    for(const auto& item:arrivals) {
      if(!item.stem || item.stem==stem || now<item.when || now-item.when>180) continue;
      if(other && other!=item.stem) { match=true; break; }
      other=item.stem;
    }
    arrivals[nextArrival]={stem,now};
    nextArrival=(nextArrival+1)%8;
    return match;
  }
  uint32_t lastSeen[3]={}, resumed[3]={};
  void resetPhases() {
    memset(lastSeen,0,sizeof lastSeen);
    memset(resumed,0,sizeof resumed);
  }
  // Observations only. Silence at this receiver may also indicate an outage.
  unsigned research(unsigned f,uint32_t now) {
    const unsigned groups[]={Phrase|Dialogue|Learned|TemplateMatch|Reviewed,
                             EchoCopy|TextEcho,Role|Campaign};
    if((active&Linked) && (f&groups[0]) && (f&groups[1]) && (f&(Chain|Burst|Timer))) f|=Linked;
    if(active&Restart) for(unsigned i=0;i<3;++i) if(f&groups[i]) {
      if(now<lastSeen[i]) resumed[i]=0;
      if(lastSeen[i] && now>=lastSeen[i] && now-lastSeen[i]>=3600) {
        f|=Restart;
        resumed[i]=now;
      }
      lastSeen[i]=now;
    }
    return f;
  }
#ifdef TEST_SWITCHES
public:
  unsigned testResearch(unsigned f,uint32_t now) { return research(f&active,now); }
private:
#endif
  unsigned record(unsigned f,uint32_t now) {
    f = research(f&active,now);
    for(unsigned i=0;i<20;++i) if(f&ruleBit(i)) {
      History& h=profiles[i];
      if(!h.total || now<h.last || now-h.last>1800) {
        ++h.runs;
        h.inRun=0;
      }
      ++h.inRun;
      ++h.total;
      h.last=now;
    }
    hits+=bool(f&Candidate); strong+=bool(f&Campaign);
    echoes+=bool(f&EchoCopy); returning+=bool(f&Returning);
    dynamicEchoes+=bool(f&DynamicEcho); textEchoes+=bool(f&TextEcho);
    exact+=bool(f&Exact); chain+=bool(f&Chain);
    role+=bool(f&Role); templates+=bool(f&TemplateMatch);
    reviewedHits+=bool(f&Reviewed); burstHits+=bool(f&Burst);
    timerHits+=bool(f&Timer);
    learnedHits+=bool(f&Learned);
    if(score(f)>=threshold) { f|=High; ++highHits; }
    return f;
  }
public:
  enum { threshold=70 };
  // Correlated variants within a family contribute only the strongest weight.
  static unsigned score(unsigned f) {
    unsigned identity=(f&Campaign)?70:(f&Role)?60:(f&Returning)?30:(f&Candidate)?10:0;
    unsigned copies=(f&Chain)?65:(f&DynamicEcho)?55:(f&TextEcho)?45:(f&EchoCopy)?15:(f&Exact)?10:0;
    unsigned phrases=(f&(TemplateMatch|Reviewed))?45:(f&Learned)?35:0;
    unsigned sum=identity+copies+phrases;
    return sum>100 ? 100 : sum;
  }
  void toggle(const char* rule,const char* value,char* out,size_t cap) {
    static const char* const names[]={"name","campaign","echo","repeat7d","dynamic",
                                     "text_only","exact","chain","role","template","learned","timer","reviewed","burst","phrase","dialogue","linked","restart","reuse","names"};
    for(unsigned i=0;i<20;++i) if(!strcmp(rule,names[i])) {
      const unsigned bit=ruleBit(i);
      if(!strcmp(value,"profile")) {
        const History& h=profiles[i];
        snprintf(out,cap,"> %s enabled=%u hits=%lu last=%lu runs=%lu latest=%lu",
          names[i],unsigned(bool(active&bit)),(unsigned long)h.total,(unsigned long)h.last,
          (unsigned long)h.runs,(unsigned long)h.inRun);
        return;
      }
      unsigned before=active;
      if(!strcmp(value,"on")) active|=bit;
      else if(!strcmp(value,"off")) active&=~bit;
      else break;
      if(before!=active && (bit&(Restart|Phrase|Dialogue|Learned|TemplateMatch|Reviewed|EchoCopy|TextEcho|Role|Campaign))) resetPhases();
      if(bit==Burst && !(active&Burst)) {
        memset(arrivals,0,sizeof arrivals);
        nextArrival=0;
      }
      if(bit==Reuse && !(active&Reuse))reuse.clear();
      if(bit==NameReview && !(active&NameReview))nameReview.clear();
      if(bit==Phrase && !(active&Phrase)) language.clear();
      if(i==10 && !(active&Learned)) learned.clear();
      snprintf(out,cap,"> Sentinel %s %s",names[i],value);
      return;
    }
    snprintf(out,cap,"> filter sentinel <rule> on|off|profile");
  }
  unsigned inspect(const char* a,size_t an,const char* b,size_t bn,uint32_t now) {
    if(mode==Disabled || !a || !b || an>255 || bn>255) return 0;
    size_t x=an,y=bn;
    while(x && a[x-1]==' ') --x;
    while(y && b[y-1]==' ') --y;
    if(!x || !y) return 0;
    unsigned flags=(active&(Role|TemplateMatch)) ? SentinelPatterns::inspect(a,x,b,y) : 0;
    if((active&Learned) && learned.inspect(a,x,b,y,now)) flags|=Learned;
    if((active&Reviewed) && SentinelReviewed::matches(b,y,now)) flags|=Reviewed;
    if((active&Reuse)&&reuse.inspect(a,x,b,y,now))flags|=Reuse;
    if((active&NameReview)&&nameReview.inspect(a,x,b,y,now))flags|=NameReview;
    if(active&(Phrase|Dialogue)) flags|=language.inspect(a,x,b,y,now,(active&Phrase)!=0);
    const uint64_t key=mix(mix(14695981039346656037ULL,a,x), "\0",1);
    const uint64_t id=mix(key,b,y);
    unsigned ap=an-x,bp=bn-y;
    // Reuse the legacy history. Count every matching version, including ones
    // with different padding, but only earlier seconds can trigger an echo.
    unsigned prior=0, identical=0;
    bool chained=false;
    uint32_t strictAge=1801;
    bool textOnly=false;
    const Echo* previous=nullptr;
    // Oldest to newest in the ring. On a timestamp tie the last arrival wins.
    for(unsigned i=0;i<slots;++i) {
      const Echo& e=cache[(cursor+i)%slots];
      if(e.key!=id || now<e.when || now-e.when>1800) continue;
      ++prior;
      if(now==e.when) continue;
      if(!previous || e.when>=previous->when) previous=&e;
      if(now-e.when<=600 && ap==e.namePad && bp==e.textPad) ++identical;
      if(bp<=e.textPad) continue;
      if(ap>e.namePad && ap-e.namePad==bp-e.textPad) {
        const bool padded=e.namePad>=2 && e.textPad>=2;
        if(now-e.when<strictAge) {
          strictAge=now-e.when;
          chained=padded;
        } else if(now-e.when==strictAge) chained=chained && padded;
      } else if(ap==e.namePad && y>=12) textOnly=true;
    }
    // Score-neutral until the timing tolerance has independent validation.
    if((active&(Timer|Burst)) && previous && bp>previous->textPad) {
      const unsigned steps=bp-previous->textPad;
      if(ap==previous->namePad || ap==previous->namePad+steps) {
        const uint32_t expected=445u*steps-(previous->textPad ? 0u : 356u);
        const uint32_t age=now-previous->when;
        if(age+90u>=expected && age<=expected+90u) flags|=Timer;
      }
    }
    if(identical>=2) flags|=Exact;
    if(chained) flags|=Chain;
    if(strictAge<=1800) {
      flags|=EchoCopy;
      if(strictAge<=(prior==1 ? 1200u : 600u)) {
        flags|=DynamicEcho;
      }
    } else if(textOnly) {
      flags|=TextEcho;
    }
    if((active&Burst) && (flags&(EchoCopy|TextEcho|Timer)) && burst(a,x,now)) flags|=Burst;
    cache[cursor]={id,now,uint16_t(ap),uint16_t(bp)};
    cursor=(cursor+1)%slots;
    size_t stem=x;
    while(stem && a[stem-1]>='0' && a[stem-1]<='9') --stem;
    if(stem==x || x-stem>6) return record(flags,now);
    static const char* const names[]={"debaron","vluggejapie","clownbassie","adriaan","robin"};
    for(unsigned i=0;i<5;++i) if(equal(a,stem,names[i])) {
      flags|=Candidate;
      uint32_t num=0;
      for(size_t j=stem;j<x;++j) num=10*num+(a[j]-'0');
      if(!context(b,y)) break;
      Profile& p=recent[i];
      if(p.valid && now>=p.when && p.number!=num) {
        if(now-p.when<=604800) { flags|=Returning; }
        if(now-p.when<=86400) { flags|=Campaign; }
      }
      p={now,num,true};
      break;
    }
    return record(flags,now);
  }
  bool block(unsigned f) const { return mode==Protect && score(f&active)>=threshold; }
  void command(const char* arg,char* out,size_t cap,bool enabled,bool dry) {
    if(!strcmp(arg,"off")) mode=Disabled;
    else if(!strcmp(arg,"monitor")) mode=Monitor;
    else if(!strcmp(arg,"protect")) mode=Protect;
    else if(!strcmp(arg,"research")) {
      snprintf(out,cap,"> Sentinel 1.0 linked=%u/%lu restart=%u/%lu language=%lu echo=%lu role=%lu reuse=%u/%lu",
        unsigned(bool(active&Linked)),(unsigned long)profiles[16].total,
        unsigned(bool(active&Restart)),(unsigned long)profiles[17].total,
        (unsigned long)resumed[0],(unsigned long)resumed[1],(unsigned long)resumed[2],unsigned(bool(active&Reuse)),(unsigned long)profiles[18].total);
      return;
    }
    else if(!strcmp(arg,"rules")) {
      snprintf(out,cap,"> name=%u campaign=%u echo=%u repeat7d=%u dynamic=%u text_only=%u exact=%u chain=%u role=%u template=%u learned=%u timer=%u reviewed=%u burst=%u phrase=%u dialogue=%u",
        active&1,(active>>1)&1,(active>>2)&1,(active>>3)&1,(active>>4)&1,
        (active>>5)&1,(active>>6)&1,(active>>7)&1,(active>>8)&1,(active>>9)&1,(active>>10)&1,(active>>12)&1,
        (active>>13)&1,(active>>14)&1,(active>>15)&1,(active>>16)&1);
      return;
    } else if(!strcmp(arg,"patterns")) {
      snprintf(out,cap,"> Sentinel 1.0 reviewed=%lu burst=%lu window=180",
        (unsigned long)reviewedHits,(unsigned long)burstHits);
      return;
    } else if(!strcmp(arg,"timer")) {
      snprintf(out,cap,"> Sentinel 1.0 timer=%lu enabled=%u first=89 next=445 tolerance=90",
        (unsigned long)timerHits,(active>>12)&1);
      return;
    } else if(!strcmp(arg,"score")) {
      snprintf(out,cap,"> Sentinel 1.0 learned=%lu threshold=%u high=%lu",
        (unsigned long)learnedHits,unsigned(threshold),(unsigned long)highHits);
      return;
    } else if(!strcmp(arg,"history")) {
      snprintf(out,cap,"> Sentinel 1.0 exact=%lu chain=%lu role=%lu template=%lu",
        (unsigned long)exact,(unsigned long)chain,(unsigned long)role,(unsigned long)templates);
      return;
    } else if(!strcmp(arg,"echoes")) {
      snprintf(out,cap,"> Sentinel 1.0 dynamic=%lu text_only=%lu",
        (unsigned long)dynamicEchoes,(unsigned long)textEchoes);
      return;
    } else if(!strcmp(arg,"clear")) {
      memset(cache,0,sizeof cache);
      memset(recent,0,sizeof recent);
      memset(arrivals,0,sizeof arrivals);
      nextArrival=reviewedHits=burstHits=0;
      memset(profiles,0,sizeof profiles);
      resetPhases();
      reuse.clear();
      nameReview.clear();
      language.clear();
      learned.clear();
      timerHits=learnedHits=highHits=0;
      exact=chain=role=templates=0;
      cursor=hits=strong=echoes=returning=dynamicEchoes=textEchoes=0;
    } else if(strcmp(arg,"stats")) {
      snprintf(out,cap,"> filter sentinel [stats|echoes|history|score|timer|patterns|research|rules|<rule> on/off/profile|monitor|protect|off|clear]");
      return;
    }
    snprintf(out,cap,"> Sentinel %s filter=%s dry=%u names=%lu campaign=%lu echo=%lu repeat7d=%lu",
      mode==Monitor?"monitor":mode==Protect?"protect":"off",enabled?"on":"off",unsigned(dry),
      (unsigned long)hits,(unsigned long)strong,(unsigned long)echoes,(unsigned long)returning);
  }
};
