#pragma once

#include "Movement.h"
#include <stdint.h>

enum class RadioActivity : uint8_t { Low, Moderate, High };
enum class RadioSource : uint8_t { Wifi, Ble };

namespace waddleBrain {
constexpr uint16_t contextClassificationVersion = 2;
constexpr uint8_t movementCategories = 4, radioCategories = 3, batteryCategories = 3, gpsCategories = 3;
constexpr uint16_t contextCount = movementCategories * radioCategories * batteryCategories * gpsCategories;

enum class Evidence : uint8_t { Ready, Insufficient, Stale, Unavailable, Incomplete, Truncated, Duration, Motion, HostDelay };
enum class Band : uint8_t { Low, Moderate, High };
enum class GpsEvidence : uint8_t { FreshFix, StaleFix, Searching, NoReceiverData, HostDelay };

constexpr uint32_t contextSampleMs = 1000;
constexpr uint32_t contextBatterySampleMs = 5000;
constexpr uint32_t gpsSerialDelayMs = 150;

struct ContextKey {
    constexpr ContextKey() : index(contextCount) {}
    explicit constexpr ContextKey(uint16_t index, uint16_t version = contextClassificationVersion)
        : index(index), version(version) {}
    constexpr bool valid() const { return version == contextClassificationVersion && index < contextCount; }
    uint16_t index;
    uint16_t version = contextClassificationVersion;
};

template<typename T>
struct ContextReading {
    T value{};
    Evidence evidence = Evidence::Insufficient;
    uint32_t ageMs = UINT32_MAX;
    bool valid() const { return evidence == Evidence::Ready; }
};

struct ContextSnapshot {
    uint16_t version = contextClassificationVersion;
    uint32_t observedAtMs = 0;
    ContextReading<MovementMode> movement;
    ContextReading<RadioActivity> radio;
    ContextReading<Band> battery, gps;
    GpsEvidence gpsState = GpsEvidence::NoReceiverData;
    uint16_t radioIndex = 0;  // 120 represents one dimensionless unit.
    uint8_t radioPairs = 0, gpsSamples = 0, gpsFixes = 0;
    Evidence lastRadioAttempt = Evidence::Insufficient;
    ContextKey key() const;
    uint16_t reasons() const;  // Low to high nibbles: movement, radio, battery, GPS.
};

class EnvironmentalPerception {
public:
    void beginSession();
    void observeMovement(const EnvironmentState& movement);
    void observeBattery(uint32_t now, int percent);
    void observeGps(uint32_t now, uint32_t nmeaAgeMs, uint32_t fixAgeMs, bool delayedSerialService);
    void beginRound();
    void observeScan(RadioSource source, uint16_t count, uint32_t durationMs, bool truncated);
    void finishRound(uint32_t now);
    ContextSnapshot snapshot(uint32_t now) const;
    GpsEvidence gpsObservation() const { return gpsState; }

private:
    static constexpr uint8_t radioCapacity = 3, gpsCapacity = 20;
    struct RadioPair { uint32_t at; uint16_t index; };
    struct GpsSample { uint32_t at; bool hasFix; };
    RadioPair pairs[radioCapacity]{};
    GpsSample fixes[gpsCapacity]{};
    uint8_t pairNext = 0, pairCount = 0, gpsNext = 0, gpsCount = 0;
    uint16_t counts[2]{};
    Evidence scanEvidence[2]{Evidence::Incomplete, Evidence::Incomplete};
    ContextReading<MovementMode> movement;
    MovementMode lastKnownMovement = MovementMode::Unknown;
    Evidence lastRadioAttempt = Evidence::Insufficient;
    GpsEvidence gpsState = GpsEvidence::NoReceiverData;
    Band radioBand = Band::Low, gpsBand = Band::Low, batteryBand = Band::Low;
    uint32_t movementAt = 0, batteryAt = 0, gpsAt = 0, sampleAt = 0, delayedAt = 0;
    bool roundOpen = false, roundMotion = false, radioBanded = false, gpsBanded = false, batteryKnown = false;
    bool gpsObserved = false, sampleStarted = false, delayed = false;

    uint8_t readRadio(uint32_t now, uint16_t& index, uint32_t& age) const;
    void readGps(uint32_t now, uint8_t& samples, uint8_t& valid) const;
};
}
