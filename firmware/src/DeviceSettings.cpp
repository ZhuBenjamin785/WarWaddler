#include "DeviceSettings.h"
#include <Preferences.h>

namespace deviceSettings {
namespace {
constexpr char area[] = "ww-settings";
constexpr char themeKey[] = "theme";
constexpr char profileKey[] = "profile";
}

uint8_t loadTheme() {
    Preferences preferences;
    if (!preferences.begin(area, true) || !preferences.isKey(themeKey)) return 0;
    return preferences.getUChar(themeKey, 0);
}

bool saveTheme(uint8_t theme) {
    Preferences preferences;
    return preferences.begin(area) && preferences.putUChar(themeKey, theme) == sizeof(theme);
}

OperatingProfile loadProfile() {
    Preferences preferences;
    if (!preferences.begin(area, true)) return defaultProfile;
    return static_cast<OperatingProfile>(preferences.getUChar(profileKey, profileIndex(defaultProfile)));
}

bool saveProfile(OperatingProfile profile) {
    Preferences preferences;
    return preferences.begin(area) && preferences.putUChar(profileKey, profileIndex(profile)) == sizeof(uint8_t);
}
}
