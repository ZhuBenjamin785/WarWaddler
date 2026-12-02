#include "DeviceSettings.h"
#include <Preferences.h>
#include <string.h>

namespace deviceSettings {
namespace {
constexpr char area[] = "ww-settings";
constexpr char themeKey[] = "theme";
constexpr char profileKey[] = "profile";
constexpr char duckNameKey[] = "duck-name";
constexpr char powerKey[] = "power";
}

devicePower::Preferences loadPower() {
    Preferences preferences;
    const auto fallback = devicePower::Preferences{};
    return preferences.begin(area, true)
        ? devicePower::Preferences::decode(preferences.getUChar(powerKey, fallback.encode())) : fallback;
}

bool savePower(devicePower::Preferences power) {
    Preferences preferences;
    return preferences.begin(area) && preferences.putUChar(powerKey, power.encode()) == sizeof(uint8_t);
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

bool duckNameCharacter(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == ' ' || character == '-' ||
           character == '\'' || character == '.';
}

void loadDuckName(char (&name)[duckNameCapacity]) {
    name[0] = '\0';
    Preferences preferences;
    if (!preferences.begin(area, true) || !preferences.isKey(duckNameKey) ||
        !preferences.getString(duckNameKey, name, sizeof(name))) return;
    for (const char* letter = name; *letter; ++letter) {
        if (!duckNameCharacter(*letter)) {
            name[0] = '\0';
            return;
        }
    }
}

bool saveDuckName(const char* name) {
    const auto length = strlen(name);
    if (length >= duckNameCapacity) return false;
    for (const char* letter = name; *letter; ++letter)
        if (!duckNameCharacter(*letter)) return false;
    Preferences preferences;
    if (!preferences.begin(area)) return false;
    if (!length) return !preferences.isKey(duckNameKey) || preferences.remove(duckNameKey);
    return preferences.putString(duckNameKey, name) == length;
}
}
