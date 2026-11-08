#include "display_logic_binding.h"
#include <cassert>
#include <iostream>
int main() {
    const int tembed[] = {12,11,10,13,9,15};
    JsonDocument document;
    auto pins = document.to<JsonObject>();
    const char* keys[] = {"SCK","MOSI","CS","DC","RST","BL"};
    for(unsigned i=0;i<6;++i)pins[keys[i]]=tembed[i];
    assert(DisplayLogic::matchesSpiPins(tembed,pins));
    for(unsigned i=0;i<6;++i){
        pins[keys[i]]=tembed[i]+1;assert(!DisplayLogic::matchesSpiPins(tembed,pins));
        pins[keys[i]]=true;assert(!DisplayLogic::matchesSpiPins(tembed,pins));
        pins[keys[i]]="12";assert(!DisplayLogic::matchesSpiPins(tembed,pins));
        pins.remove(keys[i]);assert(!DisplayLogic::matchesSpiPins(tembed,pins));
        pins[keys[i]]=tembed[i];
    }
    const int noOptional[] = {12,11,10,13,-1,-1};
    pins.remove("RST");pins.remove("BL");
    assert(DisplayLogic::matchesSpiPins(noOptional,pins));
    pins["BL"]=15;assert(!DisplayLogic::matchesSpiPins(noOptional,pins));
    std::cout << "PASS SPI display binding: exact pins, stale pins, malformed pins and optional signals\n";
}
