#pragma once

#include "Movement.h"
#include "OperatingProfile.h"
#include "EnvironmentContext.h"
#include <stddef.h>

template<typename T>
struct Measurement {
    T value{};
    uint32_t measuredAtMs = 0;
    bool valid = false;

    void set(T reading, uint32_t now) {
        value = reading;
        measuredAtMs = now;
        valid = true;
    }
};

enum class PhysicalMotion { Stationary, Moving };
enum class GpsStatus { NoData, Searching, Fixed, Lost };
enum class TelemetryEvent { Snapshot, ProfileTransition, SessionEnd };

struct RadioScanStats {
    uint16_t observations = 0;
    int32_t rssiSum = 0;

    void add(int rssi) {
        ++observations;
        rssiSum += rssi;
    }
};

struct RadioTelemetry {
    Measurement<uint32_t> observationsPerMinute;
    Measurement<float> averageRssi;
};

struct ProfileMetrics {
    uint64_t totalScanMs = 0;
    uint32_t scanCycles = 0, droppedObservations = 0, sdWriteErrors = 0;
};

struct TelemetrySnapshot {
    EnvironmentState movement;
    Measurement<float> accelerationG, accelerationStdDevG;
    Measurement<PhysicalMotion> physicalMotion;

    RadioTelemetry wifi, ble;
    Measurement<uint32_t> recentUnique;
    Measurement<RadioActivity> activity;

    Measurement<GpsStatus> gpsStatus;
    Measurement<uint32_t> satellites, fixAgeMs;
    Measurement<float> hdop, gpsCoveragePercent;

    Measurement<uint32_t> batteryPercent, batteryMv, freeHeapBytes, minimumHeapBytes;
    Measurement<uint32_t> queuePercent, droppedObservations, sdWriteErrors;
    Measurement<uint32_t> scanCycleMs, averageScanCycleMs;
    Measurement<OperatingProfile> batterySampleProfile, heapSampleProfile, scanCycleProfile;
    ProfileMetrics profileMetrics[profileCount]{};
};

class EnvironmentalTelemetry {
public:
    explicit EnvironmentalTelemetry(uint32_t fixMaximumAgeMs) : fixMaximumAgeMs(fixMaximumAgeMs) {}
    MovementTracker& movement() { return movementTracker; }
    const TelemetrySnapshot& snapshot() const { return state; }
    void setOperatingProfile(OperatingProfile profile) { activeProfile = profile; }

    void beginSession(uint32_t now);
    void endSession(uint32_t now);
    void observeAcceleration(uint32_t now, float x, float y, float z);
    void observeRadioScan(uint32_t now, RadioSource radio, const RadioScanStats& scan);
    void observeDiscoveries(uint32_t now, uint16_t count);
    void limitUniqueCounts() { uniqueLimited = true; state.recentUnique.valid = false; }
    void observeGps(uint32_t now, GpsStatus status, uint32_t fixAgeMs);
    void observeBattery(uint32_t now, int percent, int millivolts);
    void observeHeap(uint32_t now, uint32_t freeBytes);
    void beginScanCycle(uint32_t now);
    void endScanCycle(uint32_t now);
    void noteDropped(uint32_t now, uint32_t count);
    void noteSdWriteError(uint32_t now);
    void updateSnapshot(uint32_t now, const Measurement<uint32_t>& satellites, const Measurement<float>& hdop);

private:
    static constexpr uint8_t imuSamples = 24, radioSeconds = 60;
    static constexpr uint32_t imuExpiryMs = 500;
    struct ImuSample { float x, y, z, magnitude; };
    struct RadioBin {
        uint32_t second = UINT32_MAX;
        RadioScanStats wifi, ble;
        uint16_t unique = 0;
        uint8_t measured = 0;
    };
    MovementTracker movementTracker;
    TelemetrySnapshot state;
    ImuSample accelerations[imuSamples]{};
    RadioBin radioBins[radioSeconds]{};
    const uint32_t fixMaximumAgeMs;
    bool active = false, scanRunning = false, acquiringStillness = false, uniqueLimited = false;
    uint8_t imuIndex = 0, imuUsed = 0;
    uint32_t sessionStart = 0, gpsAccountedAt = 0, gpsValidMs = 0, latestFixAt = 0;
    uint32_t stillSince = 0;
    uint32_t scanStarted = 0, scanRounds = 0;
    Measurement<uint32_t> lastScan;
    Measurement<OperatingProfile> lastScanProfile;
    OperatingProfile activeProfile = defaultProfile, scanProfile = defaultProfile;
    uint64_t totalScanMs = 0;

    void accountGps(uint32_t now);
    RadioBin& radioBin(uint32_t now);
    void updateRadio(uint32_t now);
};

const char* physicalMotionName(PhysicalMotion motion);
const char* radioActivityName(RadioActivity activity);
const char* gpsStatusName(GpsStatus status);
extern const char telemetryCsvHeader[];
size_t formatTelemetryRow(char* output, size_t capacity, const char* session, uint32_t elapsed,
                          const TelemetrySnapshot& snapshot, const ProfileUsage& profile, TelemetryEvent event,
                          const waddleBrain::ContextSnapshot& perception,
                          OperatingProfile previous = OperatingProfile::Count, uint32_t attemptsOpened = 0);
