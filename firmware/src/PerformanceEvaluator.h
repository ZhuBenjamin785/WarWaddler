#pragma once

#include "EnvironmentalTelemetry.h"

enum class RewardPart : uint8_t { Reliability, Energy, Processing, Gps, Count };
constexpr auto rewardPartCount = static_cast<uint8_t>(RewardPart::Count);
enum class EvaluationEnd : uint8_t { Duration, ProfileChange, SessionEnd, Interrupted };
enum class ReliabilityConstraint : uint8_t { Unknown, Passed, Failed };

struct RewardConfig {
    uint16_t version = 1;
    uint32_t windowMs = 60000;
    float weights[rewardPartCount] = {0.45f, 0.30f, 0.20f, 0.05f};
    float minimumReliability = 0.98f;
    float minimumConfidence = 0.60f;
    uint16_t minimumObservations = 5;
    uint16_t minimumCycles = 2;
};

struct BatterySamples {
    uint32_t count = 0, first = 0, last = 0, low = 0, high = 0;
    void add(uint32_t value);
};

struct PerformanceMeasurements {
    uint32_t recorded = 0, dropped = 0, unconfirmed = 0, sdErrors = 0;
    uint32_t scanCycles = 0, cycleMs = 0, scanFailures = 0;
    uint32_t resultBatches = 0, resultWorkUs = 0, sdSyncs = 0, sdSyncUs = 0;
    uint32_t heapSamples = 0, minHeap = 0, maxHeap = 0;
    uint32_t polls = 0, stallMs = 0, longestPollGapMs = 0;
    uint32_t gpsLiveMs = 0, gpsFixMs = 0, gpsStallMs = 0, gpsSentences = 0, gpsChecksumErrors = 0;
    BatterySamples percent, millivolts;
};

struct EvaluationContext {
    MovementMode movement = MovementMode::Unknown;
    Measurement<RadioActivity> activity;
    Measurement<PhysicalMotion> imuMotion;
    Measurement<float> meanSpeedMph, gpsFixFraction;
    Measurement<uint32_t> batteryPercent;
    uint16_t samples = 0;
    // Bits: mixed movement, mixed radio activity, mixed IMU motion, GPS coverage shift, speed shift.
    uint8_t changes = 0;
};

struct EvaluationScore {
    float value = 0;
    bool valid = false;
    void set(float score) { value = score; valid = true; }
};

struct PerformanceEvaluation {
    uint32_t sequence = 0;
    uint32_t startMs = 0, endMs = 0;
    OperatingProfile profile = defaultProfile;
    EvaluationEnd reason = EvaluationEnd::SessionEnd;
    PerformanceMeasurements raw;
    EvaluationContext context;
    EvaluationScore scores[rewardPartCount];
    EvaluationScore reward;
    float effectiveWeights[rewardPartCount]{};
    float confidence = 0, batteryConfidence = 0;
    ReliabilityConstraint reliability = ReliabilityConstraint::Unknown;
    uint16_t rewardVersion = 0;
    uint8_t contributors = 0;
    bool fullWindow = false, sufficientEvidence = false, comparable = false, suitableForLearning = false;

    uint32_t durationMs() const { return endMs - startMs; }
    const EvaluationScore& score(RewardPart part) const { return scores[static_cast<uint8_t>(part)]; }
};

class PerformanceEvaluator {
public:
    explicit PerformanceEvaluator(const RewardConfig& config = {});
    void beginSession(uint32_t now, OperatingProfile profile);
    bool advance(uint32_t now);
    bool cut(uint32_t now, EvaluationEnd reason, OperatingProfile next);
    bool contextDue(uint32_t now) const { return active && now - contextAt >= 1000; }
    void observeContext(uint32_t now, const EnvironmentState& movement, const TelemetrySnapshot& telemetry, uint32_t heap);
    void observeBattery(int percent, int millivolts);
    void observeLoop(uint32_t now, bool gpsWaiting);
    void observeGps(uint32_t now, uint32_t fixAgeMs, uint32_t nmeaAgeMs, uint32_t sentences, uint32_t checksumErrors);
    void observeRecords(uint32_t committed, uint32_t dropped, uint32_t unconfirmed = 0);
    void observeScanCycle(uint32_t ms);
    void observeScanFailure();
    void observeResultWork(uint32_t us);
    void observeSdSync(uint32_t us);
    void observeSdError();

    const PerformanceEvaluation& record() const { return result; }
    const PerformanceEvaluation* latestCompleted() const { return completed ? &latest : nullptr; }
    EvaluationScore latestReward() const { return lastReward; }
    float latestRewardConfidence() const { return lastRewardConfidence; }
    OperatingProfile latestRewardProfile() const { return lastRewardProfile; }
    uint32_t completedCount() const { return completed; }
    uint32_t windowMs() const { return config.windowMs; }
    uint32_t windowStartMs() const { return start; }
    uint32_t progressMs(uint32_t now) const;

private:
    RewardConfig config;
    PerformanceEvaluation result, latest;
    EvaluationScore lastReward;
    float lastRewardConfidence = 0;
    OperatingProfile lastRewardProfile = defaultProfile;
    PerformanceMeasurements raw;
    OperatingProfile profile = defaultProfile;
    struct ContextSamples {
        uint16_t movement[movementModeCount]{};
        uint16_t radio[3]{}, imu[2]{}, speedCount[2]{}, gpsFix[2]{}, gpsCount[2]{};
        float speedSum[2]{};
        uint16_t count = 0;
        Measurement<uint32_t> battery;
    } context;
    uint32_t completed = 0, start = 0, contextAt = 0, pollAt = 0, gpsAt = 0;
    uint32_t published = 0;
    uint32_t fixAge = UINT32_MAX, nmeaAge = UINT32_MAX;
    bool active = false;

    void open(uint32_t now, OperatingProfile next);
    void publish(uint32_t now, EvaluationEnd reason);
    void accountGps(uint32_t now);
};

const char* evaluationEndName(EvaluationEnd reason);
const char* reliabilityName(ReliabilityConstraint status);
extern const char evaluationCsvHeader[];
size_t formatEvaluationRow(char* buffer, size_t capacity, const char* session, uint32_t sessionStart,
                           const PerformanceEvaluation& evaluation);
