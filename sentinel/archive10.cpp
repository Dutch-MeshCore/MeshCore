#include "../examples/simple_repeater/Sentinel.h"
#include "../examples/simple_repeater/SenderRules.h"
#include <assert.h>
#include <stdio.h>
static Sentinel s;
int main(){
  printf("%u\n",unsigned(sizeof s));
  uint32_t now;
  while(fread(&now,4,1,stdin)==1){
    uint16_t n;
    assert(fread(&n,2,1,stdin)==1 && n<500);
    if(!n && now==UINT32_MAX){
      const char* names[]={"name","campaign","echo","repeat7d","dynamic","text_only","exact","chain","role","template","learned"};
      unsigned mask;
      assert(fread(&mask,4,1,stdin)==1);
      char reply[160];
      for(unsigned i=0;i<11;++i) s.toggle(names[i],mask&(1u<<i)?"on":"off",reply,sizeof reply);
      s.toggle("timer",mask&4096?"on":"off",reply,sizeof reply);
      s.toggle("reviewed",mask&8192?"on":"off",reply,sizeof reply);
      s.toggle("burst",mask&16384?"on":"off",reply,sizeof reply);
      s.toggle("phrase",mask&32768?"on":"off",reply,sizeof reply);
      s.toggle("dialogue",mask&65536?"on":"off",reply,sizeof reply);
      s.toggle("linked",mask&131072?"on":"off",reply,sizeof reply);
      s.toggle("restart",mask&262144?"on":"off",reply,sizeof reply);
      s.toggle("names",mask&1048576?"on":"off",reply,sizeof reply);
      s.toggle("reuse",mask&524288?"on":"off",reply,sizeof reply);
      continue;
    }
    if(!n){char out[160]; s.command("clear",out,sizeof out,true,false);continue;}
    uint8_t raw[512]={};
    assert(fread(raw+5,1,n,stdin)==n);
    FilterRules::GroupText g;
    unsigned f=0;
    if(FilterRules::parseGroupText(raw,5+n,&g))
      f=s.inspect(g.sender,g.sender_len,g.text,g.text_len,now);
    f=(f&4095)|(Sentinel::score(f)<<12)|(unsigned(s.block(f))<<20)
        |(unsigned(bool(f&Sentinel::Timer))<<21)
        |(unsigned(bool(f&Sentinel::Reviewed))<<22)|(unsigned(bool(f&Sentinel::Burst))<<23)
        |(unsigned(bool(f&Sentinel::Phrase))<<24)|(unsigned(bool(f&Sentinel::Dialogue))<<25)
        |(unsigned(bool(f&Sentinel::Linked))<<26)|(unsigned(bool(f&Sentinel::Restart))<<27)|(unsigned(bool(f&Sentinel::Reuse))<<28)|(unsigned(bool(f&Sentinel::NameReview))<<29);
    printf("%u\n",f);
  }
}
