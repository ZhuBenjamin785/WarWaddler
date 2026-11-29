#include "OperatingProfile.h"

namespace {
constexpr ProfileConfiguration configurations[profileCount] = {
    //             Scan rest    Dashboard      Idle     Map   Telemetry update/log    Food clock  Loop
    {"Economy",       2500,          160,       550,     250,       1500, 20000,           700,      12},
    {"Balanced",       750,           80,       350,     150,       1000, 10000,           350,      10},
    {"Performance",    400,           65,       250,     100,       1000, 10000,           350,       5},
};

constexpr bool supported(const ProfileConfiguration& cfg) {
    return cfg.name && cfg.scanRestMs >= 350 && cfg.scanRestMs <= 10000 &&
        cfg.dashboardMs >= 60 && cfg.dashboardMs <= 500 &&
        cfg.idleDisplayMs >= cfg.dashboardMs && cfg.idleDisplayMs <= 2000 &&
        cfg.mapDisplayMs >= 80 && cfg.mapDisplayMs <= 500 &&
        cfg.telemetryUpdateMs >= 500 && cfg.telemetryUpdateMs <= 2000 &&
        cfg.telemetryLogMs >= 5000 && cfg.telemetryLogMs <= 30000 &&
        cfg.foodClockMs >= 200 && cfg.foodClockMs <= 2000 &&
        cfg.loopDelayMs >= 5 && cfg.loopDelayMs <= 15;
}

static_assert(supported(configurations[profileIndex(defaultProfile)]), "Balanced fallback must be supported");
}

const ProfileConfiguration (&OperatingProfiles::available())[profileCount] { return configurations; }

bool OperatingProfiles::valid(OperatingProfile profile) {
    const auto index = profileIndex(profile);
    return index < profileCount && supported(configurations[index]);
}

const char* profileName(OperatingProfile profile) {
    return OperatingProfiles::valid(profile) ? configurations[profileIndex(profile)].name : "N/A";
}

void OperatingProfiles::restore(OperatingProfile stored, uint32_t now) {
    active = pending = valid(stored) ? stored : defaultProfile;
    activeSince = now;
}

bool OperatingProfiles::request(OperatingProfile profile) {
    const bool accepted = valid(profile);
    pending = accepted ? profile : defaultProfile;
    return accepted;
}

void OperatingProfiles::requestNext(uint8_t allowed) {
    for (uint8_t step = 1; step <= profileCount; ++step) {
        const auto next = (profileIndex(pending) + step) % profileCount;
        if ((allowed & (1u << next)) && valid(static_cast<OperatingProfile>(next))) {
            request(static_cast<OperatingProfile>(next));
            return;
        }
    }
}

void OperatingProfiles::accountTo(uint32_t now) {
    if (!sessionRunning) return;
    spent[profileIndex(active)] += now - segmentStarted;
    segmentStarted = now;
}

bool OperatingProfiles::applyPending(uint32_t now, bool betweenScanCycles) {
    if (!betweenScanCycles || pending == active) return false;
    accountTo(now);
    active = pending;
    activeSince = now;
    return true;
}

void OperatingProfiles::beginSession(uint32_t now) {
    for (auto& duration : spent) duration = 0;
    sessionRunning = true;
    segmentStarted = now;
}

void OperatingProfiles::endSession(uint32_t now) {
    accountTo(now);
    sessionRunning = false;
}

ProfileUsage OperatingProfiles::usage(uint32_t now) const {
    ProfileUsage result{active, now - activeSince, {}};
    for (uint8_t i = 0; i < profileCount; ++i) result.sessionMs[i] = spent[i];
    if (sessionRunning) result.sessionMs[profileIndex(active)] += now - segmentStarted;
    return result;
}
