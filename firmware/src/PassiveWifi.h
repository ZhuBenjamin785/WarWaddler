#pragma once

#include <stdint.h>

namespace passiveWifi {
constexpr uint16_t channelDwellMs = 120;
constexpr int scanRunning = -1;
struct Observation {
    const uint8_t* address;
    int channel;
    int rssi;
};

bool begin();
void end();
bool startScan();
int pollScan();
void clearScan(bool cancel);
Observation observation(uint8_t index);
}
