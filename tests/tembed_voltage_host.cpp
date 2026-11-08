#include "logic_runtime.h"
#include <cassert>
#include <iostream>
int main(){
 const char* program=R"json({"schemaVersion":1,"nodes":[
 {"id":"voltage","type":"peripheral.voltage","peripheral":{"id":"battery"},"parameters":{},"ports":[]},
 {"id":"low","type":"peripheral.low","peripheral":{"id":"battery"},"parameters":{"threshold":3.5},"ports":[]},
 {"id":"edge","type":"event.rising","parameters":{},"ports":[]},
 {"id":"mqtt","type":"mainboard.mqtt.publish","binding":{"kind":"action"},"parameters":{"topic":"elma/tembed/battery","text":"Low battery: ","separator":"","retained":false,"qos":1},"ports":[]},
 {"id":"relay","type":"peripheral.off","peripheral":{"id":"relay"},"binding":{"kind":"peripheral","group":"control","index":1,"pins":{"IN":16}},"parameters":{},"ports":[]},
 {"id":"plot","type":"mainboard.plot","binding":{"kind":"action"},"parameters":{"plot":"Battery","series":"Voltage","unit":"V"},"ports":[]}
 ],"connections":[
 {"source":{"node":"voltage","port":"voltage"},"target":{"node":"mqtt","port":"value"}},
 {"source":{"node":"voltage","port":"voltage"},"target":{"node":"plot","port":"value"}},
 {"source":{"node":"low","port":"low"},"target":{"node":"edge","port":"value"}},
 {"source":{"node":"edge","port":"out"},"target":{"node":"mqtt","port":"in"}},
 {"source":{"node":"edge","port":"out"},"target":{"node":"relay","port":"in"}}
 ],"groups":[]})json";
 ElmaLogic::Runtime runtime;std::string error;int mqtt=0,relay=0,plots=0;
 assert(runtime.begin(program,[&](JsonObjectConst node,JsonVariantConst args,std::string&){
  if(node["type"]=="mainboard.mqtt.publish"){
   assert(args["topic"]=="elma/tembed/battery");assert(args["qos"]==1);
   const std::string payload=args["payload"]|"";assert(payload.find("Low battery: 3.")==0);++mqtt;
  }else if(node["type"]=="peripheral.off"){
   assert(args["action"]=="off");assert(node["binding"]["pins"]["IN"]==16);++relay;
  }else if(node["type"]=="mainboard.plot"){assert(args["value"].is<double>());++plots;}
  else assert(false);
  return true;
 },error));
 JsonDocument status;
 auto tick=[&](uint32_t now,double volts){status["peripherals"]["battery"]["voltage"]=volts;runtime.tick(now,status.as<JsonVariantConst>());};
 tick(0,3.9);assert(mqtt==0&&relay==0);
 tick(100,3.4);assert(mqtt==1&&relay==1);
 tick(200,3.3);assert(mqtt==1&&relay==1);
 tick(300,3.7);assert(mqtt==1&&relay==1);
 tick(400,3.2);assert(mqtt==2&&relay==2);
 tick(6000,3.2);assert(mqtt==2&&relay==2&&plots>0);
 assert(runtime.error().empty());
 std::cout<<"PASS actual runtime: voltage crossing sends MQTT, switches GPIO16 relay, plots voltage; no repeated low-state alerts\n";
}
