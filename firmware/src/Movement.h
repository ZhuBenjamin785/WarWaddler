#pragma once

#include <stdint.h>

enum class MovementMode : uint8_t { Unknown, Resting, Warwalking, Warcycling, Wardriving, Count };

constexpr auto movementModeCount = static_cast<uint8_t>(MovementMode::Count);

struct MovementConfig {
    float restingBelowMph = 1.0f;
    float walkingThroughMph = 5.0f;
    float cyclingThroughMph = 18.0f;
    float stationaryDeadbandMph = 0.6f;
    float maximumMph = 170.0f;
    float maximumAccelerationMphPerSecond = 25.0f;
    float speedChangeToleranceMph = 8.0f;
    float restingHysteresisMph = 0.25f;
    float walkingHysteresisMph = 0.6f;
    float cyclingHysteresisMph = 1.0f;
    uint32_t fixAgeMs = 5000;
    uint32_t modeHoldMs = 15000;
    uint32_t acquireMs = 2000;
    uint32_t transitionMs = 3000;
    uint32_t stopMs = 8000;
};

struct EnvironmentState {
    float speedMph = 0;
    float smoothedMph = 0;
    MovementMode mode = MovementMode::Unknown;
    uint32_t modeDurationMs = 0;
    bool gpsValid = false;
    uint32_t latestReliableMs = 0;  // Monotonic device time, in the millis() clock.
};

struct MovementStatistics {
    uint32_t durationMs[movementModeCount]{};
    double distanceMeters[movementModeCount]{};
    uint32_t movingMs = 0;
    double movingMphMs = 0;
    float maximumMph = 0;
    bool hasSpeed = false;

    double averageMovingMph() const { return movingMs ? movingMphMs / movingMs : 0; }
};

class MovementTracker {
public:
    explicit MovementTracker(const MovementConfig& config = {}) : config(config) {}

    const EnvironmentState& state() const { return environment; }
    const MovementStatistics& statistics() const { return session; }

    void observeSpeed(uint32_t now, float mph);
    void update(uint32_t now);
    void suspendGps(uint32_t now);
    void beginSession(uint32_t now);
    void endSession(uint32_t now);
    void addDistance(double meters);

private:
    static constexpr uint32_t windowMs = 10000;
    static constexpr uint32_t sampleIntervalMs = 500;
    static constexpr uint8_t capacity = windowMs / sampleIntervalMs + 1;
    struct SpeedSample { uint32_t time; float mph; };
    SpeedSample samples[capacity]{};
    const MovementConfig config;
    EnvironmentState environment;
    MovementStatistics session;
    uint8_t first = 0, used = 0;
    bool running = false, clockStarted = false;
    uint32_t previousUpdate = 0, modeSince = 0, candidateSince = 0;
    MovementMode candidate = MovementMode::Unknown;

    void changeMode(MovementMode mode, uint32_t time);
    void refreshAverage();
    MovementMode classify(float mph) const;
};

const char* movementModeName(MovementMode mode);

// TinyGPSPlus can commit an old value when a sentence omits a numeric field.
// Check speed (RMC field 7), satellites and HDOP (GGA fields 7 and 8).
// TinyGPSPlus still identifies sentences and handles checksums and units.
class NmeaSurveyFields {
public:
    void feed(char character);
    bool speedValid() const { return fieldSevenValid; }
    bool satellitesValid() const { return fieldSevenValid && fieldSevenInteger; }
    bool hdopValid() const { return fieldEightValid; }
private:
    uint8_t field = 9, digits = 0, integerDigits = 0;
    bool decimal = false, wellFormed = false;
    bool fieldSevenValid = false, fieldSevenInteger = false, fieldEightValid = false;
};
