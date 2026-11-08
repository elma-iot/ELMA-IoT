#pragma once
#include <ArduinoJson.h>

namespace DisplayLogic {
// Compare with the successfully initialized driver, including optional pins.
inline bool matchesSpiPins(const int (&active)[6], JsonObjectConst binding) {
    const char* names[] = {"SCK", "MOSI", "CS", "DC", "RST", "BL"};
    for (unsigned i = 0; i < 6; ++i) {
        auto value = binding[names[i]];
        if (!value.isNull() && !value.is<int>()) return false;
        if ((value | -1) != active[i]) return false;
    }
    return true;
}
}
