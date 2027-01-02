#pragma once
#include <stddef.h>
#include <stdint.h>

// Historical Public monitor only. No path or sender identity assumptions.
namespace SentinelPatterns {
inline char fold(char c) { return c>='A' && c<='Z' ? c+32 : c; }
inline bool digit(char c) { return c>='0' && c<='9'; }
inline bool sep(char c) { return c==' ' || c=='_' || c=='-'; }
inline bool word(char c) {
  return digit(c) || c=='_' || (fold(c)>='a' && fold(c)<='z') || uint8_t(c)>=128;
}

// Small fixed grammar for historical spellings. A space matches zero or
// more separators. A plus repeats the preceding letter one or more times.
inline size_t match(const char* p,size_t n,const char* pattern) {
  size_t i=0;
  while(*pattern) {
    char c=*pattern++;
    if(c==' ') {
      while(i<n && sep(p[i])) ++i;
    } else {
      if(i==n || fold(p[i])!=c) return 0;
      ++i;
      if(*pattern=='+') {
        ++pattern;
        while(i<n && fold(p[i])==c) ++i;
      }
    }
  }
  return i;
}
inline bool token(const char* p,size_t n,const char* pattern) {
  size_t end=match(p,n,pattern);
  return end && (end==n || !word(p[end]));
}
inline bool dialogue(const char* p,size_t n,bool japie) {
  size_t after=0;
  for(size_t i=0;i<n;++i) {
    if(p[i]=='\n') after=0;
    if((i && word(p[i-1])) || !word(p[i])) continue;
    const char* s=p+i;
    size_t len=n-i;
    if(token(s,len,"japie") || token(s,len,"bassie") || token(s,len,"adria+n")
       || token(s,len,"pikkeboeven") || token(s,len,"groenestad")
       || (japie && token(s,len,"baas"))
       || (len>=10 && token(s,len,"wat") && s[3]==' ' && token(s+4,len-4,"zeggie"))) return true;
    if(after && i>=after && i-after<=42 && (token(s,len,"868") || token(s,len,"megahertz"))) return true;
    if(token(s,len,"boeven")) after=i+6;
  }
  return false;
}
inline bool role(const char* a,size_t x,const char* b,size_t y) {
  size_t stem=x;
  while(stem && digit(a[stem-1])) --stem;
  if(!stem || stem==x) return false;
  // B2 ends in a digit and can be followed directly by its numeric suffix.
  if(x>=3 && fold(a[0])=='b' && a[1]=='2') {
    size_t i=2;
    while(i<x && sep(a[i])) ++i;
    return i<x && x-i<=6 && (i==stem || (i==2 && stem==1));
  }
  if(x-stem>6) return false;
  while(stem && sep(a[stem-1])) --stem;
  if(!stem) return false;
  if(match(a,stem,"de ba+ron")==stem) return true;
  bool japie=match(a,stem,"vlugge ja+pie")==stem;
  return (japie || match(a,stem,"bas+ie")==stem || match(a,stem,"clown bas+ie")==stem
          || match(a,stem,"adria+n")==stem || match(a,stem,"robin+")==stem)
         && dialogue(b,y,japie);
}

inline bool space(char c) { return c==' ' || (c>='\t' && c<='\r'); }
inline uint64_t fingerprint(const char* b,size_t y) {
  // Fold ASCII and Dutch E-diaeresis, collapse ASCII whitespace and strip
  // final .!? runs. This is intentionally narrower than Python's NFKC.
  while(y && space(b[y-1])) --y;
  while(y && (b[y-1]=='.' || b[y-1]=='!' || b[y-1]=='?')) --y;
  uint64_t h=14695981039346656037ULL;
  for(size_t i=0;i<y;++i) {
    uint8_t c=uint8_t(fold(b[i]));
    if(space(b[i])) {
      if(!i || space(b[i-1])) continue;
      c=' ';
    }
    if(i && uint8_t(b[i-1])==0xc3 && c==0x8b) c=0xab;
    h=(h^c)*1099511628211ULL;
  }
  return h;
}

inline bool knownTemplate(const char* b,size_t y) {
  // Sorted FNV-1a fingerprints of the frozen tekst155 and W sets.
  // Non-cryptographic, so collisions cannot be ruled out.
  static const uint64_t signatures[]={
    0x01e05fc741f115dfULL,0x0244d337e1b81d51ULL,0x046d6b492847b35dULL,0x054a61cd398907f4ULL,
    0x0b05d698eeb75c33ULL,0x0ca8333b95034330ULL,0x0cf25be4cfd05f57ULL,0x0d04994ea2c59578ULL,
    0x0d242fc550d2122bULL,0x0d6ef7020439a027ULL,0x12cd5544fb26a7e4ULL,0x1631ff99cb6c9fb4ULL,
    0x169b862f1797a5aeULL,0x1959205a32e9e47bULL,0x1c34c6e26c0a8fa0ULL,0x1d08348ff66fdc7cULL,
    0x1d348a2afb48a8eeULL,0x1d4d7c19eaeee3e3ULL,0x1e0bb34603935de7ULL,0x1e9883d1e64a56bfULL,
    0x1f05e5102eacce7cULL,0x201d2735cd25476aULL,0x2034e2f73baa26a9ULL,0x234c1c2fb665aba3ULL,
    0x23a4f49706a300dfULL,0x264b5525b4be221dULL,0x2c9ad69407ec95c3ULL,0x2dd314647f7363e2ULL,
    0x2ebdff41708f6227ULL,0x31fa5580de420b7cULL,0x32470deaa347d9f6ULL,0x337d3f3340af859cULL,
    0x34fd82df802415f9ULL,0x38686b4dbe5ba8c6ULL,0x3977b7c9ef437f58ULL,0x3ee129ea3a37cd1fULL,
    0x4382d5b69a3cb534ULL,0x43b716a26f0caae7ULL,0x4811d9864aebbef3ULL,0x4a354498cfedd0f5ULL,
    0x4b4fc1038b862610ULL,0x4c2610257dccd4d8ULL,0x4c8a71a7951a6758ULL,0x4cb8fa8afe3b3646ULL,
    0x50392c1cbb1abccaULL,0x51af0764cd32c54aULL,0x52a94b359a3996e7ULL,0x53442bd80458d685ULL,
    0x535ad2121beb5fdaULL,0x543eef0ae4755d32ULL,0x5764149e2a574347ULL,0x57ba4305227f4bd6ULL,
    0x590b568553a90d91ULL,0x59194dc9c9fbbd7eULL,0x5963616b405d8207ULL,0x59be1d1b879b1d8bULL,
    0x5a7dde3068c432f7ULL,0x5bf0dbbbfca818a5ULL,0x5eed1f4012e46b21ULL,0x61a0de0ee5c5d633ULL,
    0x63089a7d06a784c7ULL,0x654d3e9a015fe9cbULL,0x68561a37f95a135bULL,0x68e582a6679c4a70ULL,
    0x6dd80c2128677305ULL,0x6f3c2ddf54476937ULL,0x7054ac6bf6686104ULL,0x7305ed36da039d95ULL,
    0x767d4efece22a367ULL,0x7858ebec13dfc8c2ULL,0x798554d993b64d65ULL,0x7a3a5db9627df7fbULL,
    0x7b5602d4e90f51b3ULL,0x7c2de0a23d93f9a0ULL,0x7c654fa5db11981aULL,0x7c9926c9ebc59434ULL,
    0x7d45de96f1272b6fULL,0x7e2e8937770949edULL,0x8025f352a97a861dULL,0x8052e210357b6f46ULL,
    0x8102720764de0f4dULL,0x816da9a83c29faadULL,0x828b706fe416e495ULL,0x8399c8a43c6ae437ULL,
    0x861372e0b034fa98ULL,0x88144c86fc0e39c1ULL,0x8817b21ce3b0c626ULL,0x89117460097f25e4ULL,
    0x8987ae967a1ddac6ULL,0x8b870f724eabc49cULL,0x8b9d5c7814304932ULL,0x8cc328a491ef0f76ULL,
    0x8fa5efb4ac6a5764ULL,0x90214f81f140819aULL,0x93b0afd437d51d5eULL,0x977bbf7a6491bf3cULL,
    0x98bf223e7f9bfa4cULL,0x9a7996c0910f80e0ULL,0x9ba440858ac27aa5ULL,0x9d32b38d836447f6ULL,
    0x9e464ff639870b22ULL,0x9e538a31e68f57eaULL,0x9ec9c07c803a6b16ULL,0xa0482f357aafeb6aULL,
    0xa434012e8593930eULL,0xa5368c8a62d45b42ULL,0xa796c1ab74e81ea5ULL,0xa7ea824237c961aeULL,
    0xabf74ab204558c1aULL,0xaca035bc85945685ULL,0xb01f7adcfa63298cULL,0xb056d9b8064a5eedULL,
    0xb06c666a2464bfa1ULL,0xb239a89884efd387ULL,0xb5dd7c947f11e414ULL,0xb69100e33631e450ULL,
    0xbcfe8e1629858ac9ULL,0xbf8f9151fb60668aULL,0xc0676ad76bf70ce2ULL,0xc08d8ba4a4bacb16ULL,
    0xc17205f96dd0b6b4ULL,0xc1806bb86b5006a6ULL,0xc59d4528c957ab3cULL,0xc5e2317402f71b8cULL,
    0xc704c7db8251e786ULL,0xca7f62687a1ae5e1ULL,0xcd87131dc4d321a4ULL,0xcf3f82f0cee2c8b8ULL,
    0xd2f95383d5c53002ULL,0xd7d8d5f0b29f8995ULL,0xd9bdd07964901484ULL,0xda01493b83cce28dULL,
    0xda8dd1d39e9b4935ULL,0xdb92f35ef43ba5b9ULL,0xdde26710939cd69aULL,0xde54105f19cba52eULL,
    0xdee711255040a54bULL,0xdf24a6ce2cdb9f01ULL,0xe16628c20bc45a73ULL,0xe21c54b051c34500ULL,
    0xe3d120aecc29c387ULL,0xe579398e9df68efcULL,0xe5eed85b71d6d099ULL,0xe6a43227245e1e32ULL,
    0xe6d22b22dec05ce6ULL,0xe738b490b65e53e5ULL,0xed409efe73746eadULL,0xeeb02d3398a3d058ULL,
    0xef1dc8b5417990e0ULL,0xf33515420008b891ULL,0xf3a1b5112dab77cfULL,0xf6fd8a1d7dbdfcecULL,
    0xf7b1952163b912b6ULL,0xf7c17142f40eb611ULL,0xf98c7c2831c4e929ULL,0xf9eed73b57411cfcULL,
    0xfdd14155b99a8af4ULL,0xfe173df5bdbea039ULL,0xff4040b8e1fbe4fcULL,
  };
  uint64_t needle=fingerprint(b,y);
  size_t lo=0,hi=sizeof signatures/sizeof signatures[0];
  while(lo<hi) {
    size_t mid=lo+(hi-lo)/2;
    if(needle==signatures[mid]) return true;
    if(needle<signatures[mid]) hi=mid;
    else lo=mid+1;
  }
  return false;
}
inline unsigned inspect(const char* a,size_t x,const char* b,size_t y) {
  return (role(a,x,b,y) ? 256u : 0u) | (knownTemplate(b,y) ? 512u : 0u);
}
}
