#pragma once

#include "EnvironmentalTelemetry.h"
#include "RewardContract.h"

enum class EvaluationRejection : uint8_t {
    None, PartialWindow, RecordingFailure, InsufficientRecords, MissingMeasurements, LoopGap, UnstableContext, TerminalFailure, IndexCapacity
};

constexpr uint8_t surveyRadioCount = 2;
enum class EvaluationEnd : uint8_t { Duration, ProfileChange, SessionEnd, Interrupted, TerminalFailure };
enum class ReliabilityConstraint : uint8_t { Unknown, Passed, Failed };

struct RewardConfig {
    uint16_t version = rewardSchemaVersion;
    uint32_t windowMs = rewardContract::windowMs;
    float minimumReliability = rewardContract::fraction(rewardContract::reliabilityBasis);
    float minimumConfidence = rewardContract::fraction(rewardContract::confidenceBasis);
    uint16_t minimumObservations = rewardContract::minimumObservations;
    uint32_t compatibilityId() const;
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
    uint32_t surveyGapMs[surveyRadioCount]{}, surveyOpportunities[surveyRadioCount]{};
    uint32_t radioBusyMs = 0, displayFrames = 0;
    BatterySamples percent, millivolts;
};

 constexpr bool contextShareTooHigh(uint32_t count, uint32_t total) {
    return total && count * 100u >= total * maximumContextDriftPercent;
}

struct EvaluationContext {
    MovementMode movement = MovementMode::Unknown;
    Measurement<RadioActivity> activity;
    Measurement<PhysicalMotion> imuMotion;
    Measurement<float> meanSpeedMph, gpsFixFraction;
    Measurement<uint32_t> batteryPercent;
    uint16_t samples = 0;
    // Bits: mixed movement, schema context drift, mixed IMU motion, reserved, speed shift.
    uint8_t changes = 0;
    waddleBrain::ContextKey opening, closing;
    uint16_t openingReasons = 0, closingReasons = 0;
    uint16_t matching = 0, changed = 0, uncertain = 0;
    bool stable() const;
};

struct EvaluationScore {
    float value = 0;
    bool valid = false;
    void set(float score) { value = score; valid = true; }
};

struct PerformanceEvaluation {
    uint32_t sequence = 0, sessionToken = 0;
    uint32_t startMs = 0, endMs = 0;
    OperatingProfile profile = defaultProfile;
    EvaluationEnd reason = EvaluationEnd::SessionEnd;
    PerformanceMeasurements raw;
    EvaluationContext context;
    waddleBrain::FailureSummary failure;
    waddleBrain::EvaluationOutcome outcome = waddleBrain::EvaluationOutcome::Unscored;
    EvaluationScore scores[rewardPartCount];
    EvaluationScore reward;
    float effectiveWeights[rewardPartCount]{};
    float confidence = 0, batteryConfidence = 0;
    ReliabilityConstraint reliability = ReliabilityConstraint::Unknown;
    uint32_t compositionId = 0, configurationId = 0;
    uint16_t rewardVersion = 0, outcomeVersion = 0;
    uint8_t contributors = 0;
    bool efficiencyGate = false;
    EvaluationRejection rejection = EvaluationRejection::PartialWindow;
    bool canonicalComposition() const;
    float weightedReward() const;
    bool attributedTerminal() const;
    bool mayLearnTerminal() const;
    bool fullWindow = false, sufficientEvidence = false, comparable = false, suitableForLearning = false;

    uint32_t durationMs() const { return endMs - startMs; }
    const EvaluationScore& score(RewardPart part) const { return scores[static_cast<uint8_t>(part)]; }
};

class PerformanceEvaluator {
public:
    explicit PerformanceEvaluator(const RewardConfig& config = {});
    void beginSession(uint32_t now, OperatingProfile profile, uint32_t token = 1);
    bool advance(uint32_t now, const waddleBrain::ContextSnapshot* boundarySnapshot = nullptr);
    bool cut(uint32_t now, EvaluationEnd reason, OperatingProfile next);
    bool contextDue(uint32_t now) const { return active && now - contextAt >= waddleBrain::contextSampleMs; }
    void setOpeningContext(const waddleBrain::ContextSnapshot& snapshot);
    void observeContext(uint32_t now, const EnvironmentState& movement, const TelemetrySnapshot& telemetry, uint32_t heap,
                        const waddleBrain::ContextSnapshot& perception);
    void observeBattery(int percent, int millivolts);
    void observeLoop(uint32_t now, bool gpsWaiting);
    void observeGps(uint32_t now, uint32_t fixAgeMs, uint32_t nmeaAgeMs, uint32_t sentences, uint32_t checksumErrors);
    void observeRecords(uint32_t committed, uint32_t dropped, uint32_t unconfirmed = 0);
    void startRadio(uint32_t now);
    void endRadio(uint32_t now, RadioSource source, bool completed);
    // Canonical display workload proxy, including scheduled frames skipped with the backlight off.
    void observeDisplayFrame();
    void observeScanCycle(uint32_t ms);
    void observeScanFailure();
    void observeResultWork(uint32_t us);
    void observeSdSync(uint32_t us);
    void observeSdError();
    void recordFailure(const waddleBrain::FailureObservation& failure, waddleBrain::FailureSafety safety = waddleBrain::FailureSafety::None);
    void markPublishedSafety(waddleBrain::FailureSafety safety) { result.failure.markSafety(safety); }
    void observeGpsStatus(uint32_t now, waddleBrain::GpsEvidence state, uint32_t pollGapMs);
    bool terminate(const waddleBrain::FailureObservation& failure, const waddleBrain::ContextSnapshot& beforeWork);

    const PerformanceEvaluation& record() const { return result; }
    const PerformanceEvaluation* latestCompleted() const { return completed ? &latest : nullptr; }
    EvaluationScore latestReward() const { return lastReward; }
    float latestRewardConfidence() const { return lastRewardConfidence; }
    OperatingProfile latestRewardProfile() const { return lastRewardProfile; }
    uint32_t completedCount() const { return completed; }
    uint32_t attemptedCount() const { return attempted; }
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
        uint16_t radio[3]{}, imu[2]{}, speedCount[2]{};
        float speedSum[2]{};
        uint16_t count = 0;
        Measurement<uint32_t> battery;
    } context;
    EvaluationContext perception;
    waddleBrain::FailureSummary incident;
    waddleBrain::GpsEvidence gpsState = waddleBrain::GpsEvidence::NoReceiverData;
    bool gpsStateObserved = false, indexingDegraded = false;
    uint32_t completed = 0, start = 0, contextAt = 0, pollAt = 0, gpsAt = 0;
    uint32_t published = 0, attempted = 0, sessionToken = 0;
    uint32_t fixAge = UINT32_MAX, nmeaAge = UINT32_MAX;
    uint32_t surveyAt = 0, lastOpportunity[surveyRadioCount]{}, observedPollGap = 0;
    bool recentOpportunity[surveyRadioCount]{};
    bool active = false, radioBusy = false, hasObservedPoll = false, gpsWaitingAtPoll = false;

    void open(uint32_t now, OperatingProfile next);
    void publish(uint32_t now, EvaluationEnd reason);
    void accountGps(uint32_t now);
    void accountSurvey(uint32_t now);
    void accountPollSlice(uint32_t gap, uint32_t afterWindow, uint32_t windowSpan, bool gpsWaiting);
};

const char* evaluationEndName(EvaluationEnd reason);
const char* reliabilityName(ReliabilityConstraint status);
const char* evaluationRejectionName(EvaluationRejection status);
extern const char evaluationCsvHeader[];
size_t formatEvaluationRow(char* buffer, size_t capacity, const char* session, uint32_t sessionStart,
                           const PerformanceEvaluation& evaluation, const char* learningIntake = "N/A");
