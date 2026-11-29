#pragma once

#include <stdint.h>

enum class OperatingProfile : uint8_t { Economy, Balanced, Performance, Count };
constexpr auto profileCount = static_cast<uint8_t>(OperatingProfile::Count);
constexpr OperatingProfile defaultProfile = OperatingProfile::Balanced;
constexpr uint32_t observationRouteFlushMs = 5000;
constexpr uint16_t operatingProfileConfigurationVersion = 1;

constexpr uint8_t profileIndex(OperatingProfile profile) { return static_cast<uint8_t>(profile); }

struct ProfileConfiguration {
    const char* name;
    uint16_t scanRestMs;
    uint16_t dashboardMs, idleDisplayMs, mapDisplayMs;
    uint16_t telemetryUpdateMs, telemetryLogMs, foodClockMs;
    uint8_t loopDelayMs;
};

struct ProfileUsage {
    OperatingProfile current;
    uint32_t activeMs;
    uint32_t sessionMs[profileCount];
};

class OperatingProfiles {
public:
    static const ProfileConfiguration (&available())[profileCount];
    static bool valid(OperatingProfile profile);

    void restore(OperatingProfile stored, uint32_t now);
    OperatingProfile current() const { return active; }
    OperatingProfile requested() const { return pending; }
    const ProfileConfiguration& configuration() const { return available()[profileIndex(active)]; }

    // Invalid input requests the Balanced fallback. The return value describes the input.
    bool request(OperatingProfile profile);
    void cancelPending() { pending = active; }
    void requestNext(uint8_t allowed = (1u << profileCount) - 1);
    // A request becomes active only between complete Wi-Fi/BLE rounds.
    bool applyPending(uint32_t now, bool betweenScanCycles);
    void beginSession(uint32_t now);
    void endSession(uint32_t now);
    ProfileUsage usage(uint32_t now) const;

private:
    OperatingProfile active = defaultProfile, pending = defaultProfile;
    uint32_t activeSince = 0, segmentStarted = 0;
    uint32_t spent[profileCount]{};
    bool sessionRunning = false;

    void accountTo(uint32_t now);
};

const char* profileName(OperatingProfile profile);
