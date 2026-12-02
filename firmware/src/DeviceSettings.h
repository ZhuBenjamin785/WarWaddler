#pragma once

#include <stdint.h>
#include "OperatingProfile.h"
#include "PowerMode.h"

namespace deviceSettings {
enum class Setting { Charging, Theme, DuckName, DuckProfile, Power, DisplayTimeout };
struct Row {
    Setting setting;
    const char* label;
};
constexpr Row rows[] = {
    {Setting::Charging, "Charging mode"},
    {Setting::Theme, "Theme colors"},
    {Setting::DuckName, "Duck name"},
    {Setting::DuckProfile, "Duck profile"},
    {Setting::Power, "Power mode"},
    {Setting::DisplayTimeout, "Display timeout"},
};
constexpr int rowCount = sizeof(rows) / sizeof(rows[0]);
constexpr int duckNameCapacity = 15;  // Fourteen characters plus the terminator.

devicePower::Preferences loadPower();
bool savePower(devicePower::Preferences power);
uint8_t loadTheme();
bool saveTheme(uint8_t theme);
OperatingProfile loadProfile();
bool saveProfile(OperatingProfile profile);
bool duckNameCharacter(char character);
void loadDuckName(char (&name)[duckNameCapacity]);
bool saveDuckName(const char* name);
}
