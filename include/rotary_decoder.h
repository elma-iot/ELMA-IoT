#pragma once
#include <stdint.h>
#include <limits.h>
// Gray-code transitions reject contact bounce reversals and impossible jumps.
struct RotaryDecoder {
 uint8_t previous=0;int8_t quarter=0;int32_t position=0;
#if defined(__GNUC__)
 __attribute__((always_inline))
#endif
 inline void sample(uint8_t next){
  next&=3;
  if((previous^next)==3)quarter=0;
  else if(previous!=next)quarter+=((previous&1)^((next>>1)&1))?1:-1;
  previous=next;
  if(quarter>=4){if(position<INT32_MAX)++position;quarter=0;}
  if(quarter<=-4){if(position>INT32_MIN)--position;quarter=0;}
 }
};
