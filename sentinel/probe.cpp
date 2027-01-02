#include "../examples/simple_repeater/Sentinel.h"
Sentinel detector;
bool check(const char* a, unsigned n, const char* b, unsigned m, uint32_t t) {
  return detector.block(detector.inspect(a,n,b,m,t));
}
void command(const char* arg, char* out){
  detector.command(arg,out,160,true,false);
}
