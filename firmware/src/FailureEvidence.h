#pragma once

#include <stdint.h>

namespace waddleBrain {
enum class FailureType : uint8_t {
    None, StorageIo, CardRemoved, RadioBuffer, IndexCapacity, Identifier, WifiScan, BleScan,
    RadiosUnavailable, GpsReception, GpsUnavailable, GpsService, ForegroundGap, ProfileTransition,
    UserStop, InsufficientEvidence, RecordingLoss, ProfileDeadline, InternalQueue
};
enum class FailureAttribution : uint8_t {
    None, ConfirmedForProfile, Suspected, External, Environmental, User, Insufficient, Unknown
};
enum class FailureEvidence : uint8_t { None, Observed, Direct, Isolated };
enum class FailureSafety : uint8_t { None, SuspendAutonomy, StopRecording, StopAndCooldown };
enum class EvaluationOutcome : uint8_t { Unscored, CompleteReward, TerminalFailure };

constexpr uint16_t learningOutcomeVersion = 2;
constexpr uint32_t criticalForegroundGapMs = 2000;

struct FailureObservation {
    FailureType type = FailureType::None;
    FailureAttribution attribution = FailureAttribution::None;
    FailureEvidence evidence = FailureEvidence::None;
    bool duringTransition = false;
    uint32_t atMs = 0, amount = 0, detail = 0;
    bool terminalProfileFault() const;
};

struct ProfileWorkEvidence {
    uint32_t durationMs = 0, scheduleAgeMs = 0;
    uint16_t activeIntervalMs = 0, baselineIntervalMs = 0;
    bool isolated = false, duringTransition = false;
};

FailureObservation observeFailure(FailureType type, uint32_t at, uint32_t amount = 0, bool transition = false);
FailureObservation observeScopedFailure(FailureType type, uint32_t at, uint32_t amount, const ProfileWorkEvidence& work);

struct FailureSummary {
    FailureObservation primary;
    uint32_t types = 0;
    uint16_t count = 0;
    FailureSafety safety = FailureSafety::None;
    bool contains(FailureType type) const {
        const unsigned index = unsigned(type);
        return index && index <= unsigned(FailureType::InternalQueue) && (types & (1u << (index - 1)));
    }
    void record(const FailureObservation& observation, FailureSafety action = FailureSafety::None);
    void markSafety(FailureSafety action);
};

const char* failureTypeName(FailureType type);
const char* failureAttributionName(FailureAttribution classification);
const char* failureEvidenceName(FailureEvidence level);
const char* failureSafetyName(FailureSafety safety);
const char* evaluationOutcomeName(EvaluationOutcome outcome);
}
