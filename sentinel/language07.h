#pragma once
static void testLanguage07(){
  static SentinelLanguage lang;
  const char* text="Alpha beta gamma delta epsilon zeta";
  auto feed=[&](const char* n,uint32_t t){return lang.inspect(n,strlen(n),text,strlen(text),t);};
  assert(!feed("One1",0) && !feed("One2",1) && !feed("Two",2));
  assert(feed("Three",86401)==32768);
  lang.clear();
  assert(!feed("One",0) && !feed("Two",1) && !feed("Three",86401));
  const char* body="Hallo, ontvangt iemand mijn node uit Utrecht?";
  assert(lang.inspect("Z",1,body,strlen(body),1)==65536);
}
