#include "../examples/simple_repeater/Sentinel.h"
#include "../examples/simple_repeater/SenderRules.h"
#include "../examples/simple_repeater/SentinelLog.h"
#include <assert.h>
#include <stdio.h>
#include "dynamic04.h"
static Sentinel s;
static unsigned feed(const char* body,uint32_t now) {
  uint8_t raw[512]={};
  assert(strlen(body)<500);
  memcpy(raw+5,body,strlen(body));
  FilterRules::GroupText g;
  if(!FilterRules::parseGroupText(raw,5+strlen(body),&g)) return 0;
  return s.inspect(g.sender,g.sender_len,g.text,g.text_len,now);
}
static void checkEchoes() {
  char out[160];
  const unsigned dynamic=Sentinel::EchoCopy|Sentinel::DynamicEcho;
  assert(s.mode==Sentinel::Monitor);
  assert(!feed("One: hello",10));
  assert(feed("One : hello ",1210)==dynamic);
  assert(feed("One  : hello  ",1810)==dynamic); // previous copies aged 600 and 1800
  assert(feed("One   : hello   ",2411)==(Sentinel::EchoCopy|Sentinel::Chain)); // 601 with two in history
  assert(!feed("Two: hello",2500));
  assert(feed("Two : hello ",3701)==Sentinel::EchoCopy);
  assert(feed("Two  : hello  ",4450)==dynamic); // first record expired

  assert(!feed("Short: 12345678901",5000));
  assert(!feed("Short: 12345678901 ",5001));
  assert(!feed("Text : 123456789012",5002));
  assert(!feed("Text: 123456789012   ",5003)); // sender padding changed
  assert(feed("Text : 123456789012  ",6802)==Sentinel::TextEcho);
  assert(!feed("Clock: 123456789012",6803));
  assert(!feed("Clock: 123456789012 ",6803)); // same second
  assert(!feed("Clock: 123456789012  ",8604)); // both records expired

  s.command("clear",out,sizeof out,true,false);
  assert(!feed("Mix: 123456789012",10));
  assert(!feed("Mix : 123456789012",11));
  assert(feed("Mix : 123456789012 ",12)==dynamic); // strict beats text-only
  assert(!feed("Other: 123456789012",20));
  assert(feed("Other: 123456789012 ",21)==Sentinel::TextEcho);
  s.command("echoes",out,sizeof out,true,false);
  assert(!strcmp(out,"> Sentinel 1.0 dynamic=1 text_only=1"));
  s.command("protect",out,sizeof out,true,false);
  assert(!s.block(Sentinel::DynamicEcho) && !s.block(Sentinel::TextEcho));
  assert(!s.block(dynamic));
  s.command("off",out,sizeof out,true,false);
  assert(!feed("Other: 123456789012  ",22));
  s.command("clear",out,sizeof out,true,false);
  s.command("echoes",out,sizeof out,true,false);
  assert(!strcmp(out,"> Sentinel 1.0 dynamic=0 text_only=0"));
  assert(s.mode==Sentinel::Disabled);
  s.command("monitor",out,sizeof out,true,false);
}
static void switches() {
  char out[160];
  const char* names[]={"name","campaign","echo","repeat7d","dynamic","text_only","exact","chain","role","template","learned","timer","reviewed","burst","phrase","dialogue","linked","restart","reuse","names"};
  for(auto name:names) s.toggle(name,"off",out,sizeof out);
  s.command("clear",out,sizeof out,true,false);
  s.command("rules",out,sizeof out,true,false);
  assert(!strcmp(out,"> name=0 campaign=0 echo=0 repeat7d=0 dynamic=0 text_only=0 exact=0 chain=0 role=0 template=0 learned=0 timer=0 reviewed=0 burst=0 phrase=0 dialogue=0"));
  assert(!feed("DeBaron13: Bassie",100));
  assert(!feed("DeBaron14: Bassie",110));
  s.toggle("exact","on",out,sizeof out);
  assert(!feed("A: abc",200));
  assert(!feed("A: abc",201));
  assert(feed("A: abc",800)==Sentinel::Exact);
  assert(!feed("A: abc",802));
  s.toggle("chain","on",out,sizeof out);
  assert(!feed("Z  : abc  ",900));
  assert(feed("Z   : abc   ",1000)==Sentinel::Chain);
  s.command("history",out,sizeof out,true,false);
  assert(!strcmp(out,"> Sentinel 1.0 exact=1 chain=1 role=0 template=0"));
  s.command("protect",out,sizeof out,true,false);
  assert(!s.block(1023));
  s.toggle("echo","on",out,sizeof out);
  assert(!s.block(4) && !s.block(2));
  s.toggle("campaign","invalid",out,sizeof out);
  assert(!s.block(2));
  for(auto name:names) s.toggle(name,"on",out,sizeof out);
  assert(s.block(2) && s.block(1023^6));
  s.command("monitor",out,sizeof out,true,false);
  s.command("clear",out,sizeof out,true,false);
  assert(feed("DeBaron12: test",1)&Sentinel::Role);
  s.command("clear",out,sizeof out,true,false);
}
static void checkTimer() {
  char reply[160];
  const unsigned bit=Sentinel::Timer;
  assert(s.mode==Sentinel::Protect && !s.block(bit));
  assert(!feed("Q: Hello",1));
  assert(feed("Q : Hello ",90)&bit);
  assert(feed("Q  : Hello  ",535)&bit);
  assert(feed("Q  : Hello   ",890)&bit); // 445 - 90
  assert(feed("Q  : Hello    ",1425)&bit); // 445 + 90
  assert(!(feed("Q  : Hello     ",1961)&bit));
  assert(!feed("R: Hi",2000));
  assert(feed("R: Hi   ",2979)&bit); // 89 + 2 * 445
  assert(!(feed("R: Hi    ",2979)&bit));
  assert(feed("R: Hi     ",3423)&bit); // latest tied arrival wins
  assert(!feed("T: Test",4000));
  assert(!(feed("T: Test ",4180)&bit));
  assert(!feed("U: Test",5000));
  assert(feed("U: Test ",5179)&bit);
  assert(!(feed("U  : Test  ",5624)&bit));
  s.command("timer",reply,sizeof reply,true,false);
  assert(strstr(reply,"timer=7 enabled=1"));
  s.command("clear",reply,sizeof reply,true,false);
  assert(!feed("Q: Hello",1));
  s.toggle("timer","off",reply,sizeof reply);
  assert(!(feed("Q: Hello ",90)&bit));
  s.toggle("timer","on",reply,sizeof reply);
  s.command("timer",reply,sizeof reply,true,false);
  assert(strstr(reply,"timer=0 enabled=1"));
  s.command("clear",reply,sizeof reply,true,false);
}
static void checkPatterns() {
  char reply[160];
  s.command("rules",reply,sizeof reply,true,false);
  assert(strstr(reply,"timer=1 reviewed=1 burst=1"));
  assert(Sentinel::score(Sentinel::Reviewed|Sentinel::TemplateMatch|Sentinel::Learned)==45);
  assert(!s.block(Sentinel::Reviewed|Sentinel::Burst));
  assert(s.block(Sentinel::Reviewed|Sentinel::TextEcho));
  for(unsigned late=0;late<=1;++late) {
    s.command("clear",reply,sizeof reply,true,false);
    feed("Alpha1: one",10); feed("Alpha2: two",11);
    feed("Beta: three",12); feed("Gamma: four",13);
    assert(!(feed("Alpha1 : one ",100)&Sentinel::Burst));
    assert(!(feed("Alpha2 : two ",100)&Sentinel::Burst));
    assert(!(feed("Beta : three ",150)&Sentinel::Burst));
    assert(bool(feed("Gamma : four ",280+late)&Sentinel::Burst)==!late);
  }
  s.command("clear",reply,sizeof reply,true,false);
  s.command("patterns",reply,sizeof reply,true,false);
  assert(strstr(reply,"reviewed=0 burst=0"));
}
#include "language07.h"
static void checkProfiles() {
  char out[160];
  s.command("rules",out,sizeof out,true,false);
  assert(strstr(out,"phrase=1 dialogue=1"));
  assert(!s.block(Sentinel::Phrase|Sentinel::Dialogue));
  feed("Robin1: abc",10);
  feed("Robin2: abc",1810);
  feed("Robin3: abc",3611);
  s.toggle("name","profile",out,sizeof out);
  assert(!strcmp(out,"> name enabled=1 hits=3 last=3611 runs=2 latest=1"));
  s.toggle("name","off",out,sizeof out);
  feed("Robin4: abc",4000);
  s.toggle("name","profile",out,sizeof out);
  assert(strstr(out,"enabled=0 hits=3"));
  s.toggle("name","on",out,sizeof out);
  s.command("clear",out,sizeof out,true,false);
  s.toggle("name","profile",out,sizeof out);
  assert(strstr(out,"hits=0 last=0 runs=0 latest=0"));
}
int main() {
  static SentinelNames learned;
  auto sample=[](const char* name,unsigned t){
    return learned.inspect(name,strlen(name),"synthetic payload",17,t);
  };
  assert(!sample("RedBlue",1) && !sample("BlueGreen",2) && !sample("GreenRed",3));
  assert(!sample("RedGreen",3) && sample("GreenBlue42",4));
  assert(!sample("RedGreen",86404));
  learned.clear();
  assert(!sample("GreenBlue42",5));
  static SentinelWindow w;
  const char* msg="This is a sample";
  assert(!w.inspect("A1",2,msg,16,1));
  assert(!w.inspect("A2",2,msg,16,2));
  assert(!w.inspect("B",1,msg,16,3));
  assert(w.inspect("C",1,msg,16,4));
  assert(!w.inspect("D",1,msg,16,604805));
  const char* testNames[]={"A","B","C"}; for(auto a:testNames) assert(!w.inspect(a,1,"Goedemorgen hier",16,604806));
  assert(!Sentinel::score(Sentinel::Reuse|Sentinel::NameReview));
#ifdef TEST_SWITCHES
  {
    static Sentinel probe;
    char buf[160];
    unsigned trio=Sentinel::Dialogue|Sentinel::TextEcho|Sentinel::Timer;
    assert(probe.testResearch(trio,1)==(trio|Sentinel::Linked));
    assert(probe.testResearch(32,3600)==32);
    assert(probe.testResearch(32,7200)==(32|Sentinel::Restart));
    probe.command("research",buf,sizeof buf,true,false);
    assert(strstr(buf,"echo=7200"));
    probe.command("clear",buf,sizeof buf,true,false);
    assert(probe.testResearch(32,12000)==32);
    probe.toggle("timer","off",buf,sizeof buf);
    assert(!(probe.testResearch(trio,12001)&Sentinel::Linked));
    assert(!probe.block(Sentinel::Linked|Sentinel::Restart));
  }
#endif
  testLanguage07();
  checkProfiles();
  checkPatterns();
  checkTimer();
  testDynamic04();
  assert(s.mode==Sentinel::Protect);
  assert(Sentinel::score(1|2|8|256)==70);
  assert(Sentinel::score(4|16|64|128)==65);
  assert(Sentinel::score(512|1024)==45);
  assert(Sentinel::score(2047)==100);
  assert(!s.block(128) && s.block(128|1));
  assert(feed("DeBaron1: Bassie",1)==257);
  unsigned high=feed("DeBaron2: Bassie",2);
  assert((high&Sentinel::High) && s.block(high));
  char reply[160];
  s.command("score",reply,sizeof reply,true,false);
  assert(!strcmp(reply,"> Sentinel 1.0 learned=0 threshold=70 high=1"));
  switches();
  char out[160];
  uint8_t hash[8]={0,1,2,3,4,5,0xab,0xff};
  int n=SentinelLog::format(out,sizeof out,123,hash,3,Sentinel::Monitor,false);
  assert(n>0 && !strcmp(out,"SENTINEL,123,000102030405ABFF,would_block,name|campaign|score=70\n"));
  assert(!strcmp(SentinelLog::decision(2,Sentinel::Protect,false),"blocked"));
  assert(!strcmp(SentinelLog::decision(2,Sentinel::Protect,true),"would_block"));
  assert(!strcmp(SentinelLog::decision(9,Sentinel::Protect,false),"candidate"));
  assert(!strcmp(SentinelLog::decision(Sentinel::TextEcho,Sentinel::Protect,false),"candidate"));
  SentinelLog::format(out,sizeof out,123,hash,Sentinel::TextEcho,Sentinel::Protect,false);
  assert(!strcmp(out,"SENTINEL,123,000102030405ABFF,candidate,text_only|score=45\n"));
  SentinelLog::format(out,sizeof out,123,hash,Sentinel::EchoCopy|Sentinel::DynamicEcho,Sentinel::Monitor,false);
  assert(!strcmp(out,"SENTINEL,123,000102030405ABFF,candidate,echo|dynamic|score=55\n"));
  char log[224];
  assert(SentinelLog::format(log,sizeof log,UINT32_MAX,hash,2097151,Sentinel::Monitor,false)<224);
  s.toggle("timer","off",out,sizeof out);
  checkEchoes();
  s.toggle("timer","on",out,sizeof out);
  s.toggle("role","off",out,sizeof out);
  s.toggle("template","off",out,sizeof out);
  assert(!feed("Erik: over Bassie en Adriaan",1));
  assert(!feed("Node42: 16 hops",2));
  assert(!feed("Node42 : 16 hops",3));
  assert(feed("Node42 : 16 hops ",1802)==4);
  assert(!feed("Node42  : 16 hops  ",3603));
  assert(feed("Robin12: goedemorgen",4000)==1);
  assert(feed("Robin14: Bassie",4001)==1);
  assert(feed("Robin14: Bassie",4002)==1);
  unsigned f=feed("Robin15: Bassie",4002+86400);
  assert(f==(11|Sentinel::High) && !s.block(f));
  s.command("protect",out,sizeof out,true,false);
  assert(s.block(f) && !s.block(4) && !s.block(1));
  assert(feed("Robin17: Bassie",4003+172800)==9);
  assert(feed("Robin18: Bassie",4004+172800+604800)==1);
  s.command("monitor",out,sizeof out,true,false);
  s.command("clear",out,sizeof out,true,false);
  s.toggle("role","on",out,sizeof out);
  s.toggle("template","on",out,sizeof out);
  char line[1024]; unsigned count=0,combined=0;
  while(fgets(line,sizeof line,stdin)){
    char* tab=strchr(line,'\t'); assert(tab);
    *tab++=0;
    tab[strcspn(tab,"\n")]=0;
    unsigned flags=feed(tab,strtoul(line,nullptr,10));
    assert(!s.block(flags));
    combined+=bool(flags&Sentinel::High);
    count++;
  }
  s.command("stats",out,sizeof out,true,false);
  printf("sizeof=%zu records=%u protect_candidates=%u %s\n",sizeof s,count,combined,out);
}
