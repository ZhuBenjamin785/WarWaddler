#pragma once

#include <stdint.h>

class TinyGPSPlus;

namespace surveyClock {
void begin();
void sync(TinyGPSPlus& gps);
void update();
void markDetections(uint32_t count, bool firstInSurvey);
void checkpoint();
int32_t foodPoints();
uint32_t foodProgress();
}
