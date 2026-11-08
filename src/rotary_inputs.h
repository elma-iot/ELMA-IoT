#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "rotary_decoder.h"
namespace RotaryInputs {
#ifdef ESP32
struct Slot {int a=-1,b=-1;bool active=false;RotaryDecoder decoder;};
inline Slot* slots(){static Slot value[8];return value;}
__attribute__((always_inline)) inline portMUX_TYPE& mux(){static portMUX_TYPE value=portMUX_INITIALIZER_UNLOCKED;return value;}
// Keep the ISR out of a COMDAT inline section: Xtensa's non-LTO linker cannot
// reliably place the inline function's IRAM literal pool before its l32r uses.
static void IRAM_ATTR changed(void* argument){
 auto& slot=*static_cast<Slot*>(argument);
 portENTER_CRITICAL_ISR(&mux());
 if(slot.active)slot.decoder.sample((digitalRead(slot.a)?2:0)|(digitalRead(slot.b)?1:0));
 portEXIT_CRITICAL_ISR(&mux());
}
inline void configure(JsonArrayConst nodes){
 bool keep[8]{};
 // Release removed/reassigned inputs before allocating replacements, including
 // the case where all eight encoder slots were previously occupied.
 for(int i=0;i<8;i++)if(slots()[i].active){
  auto& slot=slots()[i];bool found=false;
  for(JsonObjectConst node:nodes)if(node["peripheral"]["profile"]=="rotary-encoder"&&node["binding"]["pins"]["A"]==slot.a&&node["binding"]["pins"]["B"]==slot.b){found=true;break;}
  if(!found){portENTER_CRITICAL(&mux());slot.active=false;portEXIT_CRITICAL(&mux());detachInterrupt(slot.a);detachInterrupt(slot.b);slot.a=slot.b=-1;}
 }
 for(JsonObjectConst node:nodes)if(node["peripheral"]["profile"]=="rotary-encoder"){
  int a=node["binding"]["pins"]["A"]|-1,b=node["binding"]["pins"]["B"]|-1;
  if(a<0||b<0||a==b)continue;
  int index=-1;
  for(int i=0;i<8;i++)if(slots()[i].active&&slots()[i].a==a&&slots()[i].b==b){index=i;break;}
  if(index<0)for(int i=0;i<8;i++)if(!slots()[i].active){index=i;break;}
  if(index<0)continue;
  auto& slot=slots()[index];keep[index]=true;
  if(slot.active)continue;
  pinMode(a,INPUT_PULLUP);pinMode(b,INPUT_PULLUP);
  portENTER_CRITICAL(&mux());slot.a=a;slot.b=b;slot.decoder={};slot.decoder.previous=(digitalRead(a)?2:0)|(digitalRead(b)?1:0);slot.active=true;portEXIT_CRITICAL(&mux());
  attachInterruptArg(a,changed,&slot,CHANGE);attachInterruptArg(b,changed,&slot,CHANGE);
 }
 for(int i=0;i<8;i++)if(slots()[i].active&&!keep[i]){
  auto& slot=slots()[i];portENTER_CRITICAL(&mux());slot.active=false;portEXIT_CRITICAL(&mux());
  detachInterrupt(slot.a);detachInterrupt(slot.b);slot.a=slot.b=-1;
 }
}
inline int32_t position(int a,int b){
 int32_t value=0;portENTER_CRITICAL(&mux());for(int i=0;i<8;i++)if(slots()[i].active&&slots()[i].a==a&&slots()[i].b==b){value=slots()[i].decoder.position;break;}portEXIT_CRITICAL(&mux());return value;
}
#else
inline void configure(JsonArrayConst){}
inline int32_t position(int,int){return 0;}
#endif
}
