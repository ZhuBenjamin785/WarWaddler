#pragma once

#include <stdint.h>

class TinyGPSPlus;

namespace surveyClock {
enum class Snack { Served, Full, StorageError };
void begin();
void sync(TinyGPSPlus& gps);
void update();
void markDetections(uint32_t count, bool firstInSurvey);
bool checkpoint();
uint32_t utcSeconds();
bool utcFresh();
Snack feedDuck();
int32_t foodPoints();
uint32_t foodProgress();
}
