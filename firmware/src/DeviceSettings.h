#pragma once

#include <stdint.h>
#include "OperatingProfile.h"

namespace deviceSettings {
enum class Setting { Charging, Theme };
struct Row {
    Setting setting;
    const char* label;
};
constexpr Row rows[] = {
    {Setting::Charging, "Charging mode"},
    {Setting::Theme, "Theme colors"},
};
constexpr int rowCount = sizeof(rows) / sizeof(rows[0]);

uint8_t loadTheme();
bool saveTheme(uint8_t theme);
OperatingProfile loadProfile();
bool saveProfile(OperatingProfile profile);
}
