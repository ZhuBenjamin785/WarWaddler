#pragma once

#include <stddef.h>
#include <stdint.h>

namespace bleSurvey {
constexpr uint8_t listenSeconds = 2;
struct Observation {
    uint8_t address[6];
    int rssi;
};

enum class State { Unavailable, Configuring, Ready, Scanning, Complete, Failed };

void begin();
void end();
State state();
bool start();
void disable();
size_t count();
uint32_t overflowCount();
const Observation& observation(size_t index);
}
