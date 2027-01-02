#pragma once
#include "../examples/simple_repeater/SentinelDynamic.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

inline void testDynamic04() {
  SentinelDynamic d;
  const char* text="abcdefghijklmnopqrstuvwx";
  auto feed=[&](const char* name,const char* body,uint32_t now) {
    return d.inspect(name,strlen(name),body,strlen(body),now);
  };
  assert(!feed("Alpha1",text,0));
  assert(!feed(" ALPHA_22 ",text,0));
  assert(!feed("Alpha-002","  ABCDEFGHIJKLMNOPQRSTUVWX?! ",0));
  assert(!feed("Beta",text,0));
  assert(!feed("123",text,0));
  assert(!feed("Gamma","abcdefghijklmnopqrstuvw!!!",0));
  assert(!feed("Gamma","abcdefghijklmnopqrstuvwY",0));
  assert(feed("Gamma",text,0));
  assert(feed("Alpha",text,86400));
  assert(!feed("Delta",text,86401));
  d.clear();
  assert(!feed("X",text,100));
  assert(!feed("Y",text,101));
  assert(!feed("Z",text,99)); // no comparison with future records
  d.clear();
  assert(!feed("X","one two three four five six",200));
  assert(!feed("Y","  ONE\tTWO three   four five six!!!",300));
  assert(feed("Z","one two three four five six",400));
  d.clear();
  assert(!feed("X",text,1));
  assert(!feed("Y",text,2));
  const unsigned slots=128;
#if defined(NRF52_PLATFORM)
  static_assert(sizeof(SentinelDynamic)<=2056,"nRF52 dynamic history budget");
#elif defined(ESP32_PLATFORM)
  static_assert(sizeof(SentinelDynamic)<=2056,"ESP32 dynamic history budget");
#endif
  for(unsigned i=0;i<slots-2;++i) {
    char filler[48];
    snprintf(filler,sizeof filler,"unrelated test sentence number %u",i);
    assert(!feed("Filler",filler,3));
  }
  SentinelDynamic full=d;
  assert(full.inspect("Z",1,text,strlen(text),4)); // both oldest entries still present
  assert(!feed("X8",text,4)); // refresh X
  assert(!feed("Filler","another unrelated test sentence",5)); // evict Y
  assert(!feed("Z",text,6));
  assert(feed("Y",text,7));
}
