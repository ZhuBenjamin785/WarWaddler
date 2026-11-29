#pragma once

#include "ShadowAdvisor.h"

namespace waddleBrain {
enum class AutoOutcome : uint8_t { Held, Queued, Applied, Blocked, Cancelled, ManualControl };
enum class AutoReason : uint8_t {
    Waiting, Exploring, Exploiting, ConservativeFallback, AlreadyActive, Dwell, InsufficientImprovement,
    Restricted, Stale, Busy, RequestRejected, RequestExpired, TransitionApplied, ManualOverride,
    ModeExit, SessionEnded, RecordingFault, NoSafeProfile, ReliabilityFallback, ServiceDeadline
};

struct AutonomousConfig {
    uint32_t dwellMs = 120000, requestTimeoutMs = 15000, recentFailureMs = 120000, recoveryMs = 600000;
    float minimumImprovement = 0.05f;
    uint8_t repeatedFailures = 2;
};

struct AutonomousDecision {
    ShadowDecision proposal;
    uint32_t evaluationWindow = 0, dwellRemainingMs = 0;
    uint8_t restricted = 0;
    OperatingProfile requested = OperatingProfile::Count, actual = defaultProfile;
    AutoOutcome outcome = AutoOutcome::Held;
    AutoReason reason = AutoReason::Waiting;
    bool safetyFallback = false, hasRecommendation = false;
};

struct AutonomousCounts {
    uint32_t decisions = 0, applied = 0, blocked = 0, overrides = 0;
};

class AutonomousController {
public:
    explicit AutonomousController(const AutonomousConfig& config = {});
    void beginSession(uint32_t now, uint32_t profileSince);
    void endSession();
    void enable() { enabled = true; safetyAttempted = false; }
    bool leave(uint32_t now, OperatingProfile active, AutoReason why);
    bool consider(const ShadowDecision& proposal, uint32_t now, uint8_t available, bool manualPending,
                  bool safetyOnly = false);
    void requestResult(bool accepted);
    bool validatePending(uint32_t now, ContextKey context, OperatingProfile requested, uint8_t available);
    void transitionApplied(uint32_t now, OperatingProfile actual, uint32_t newWindow);
    void noteActualTransition(uint32_t now) { lastTransition = now; }
    bool linkEvaluation(uint32_t start, uint32_t id);
    void signalRecordingFault() { if (enabled && activeSession) recordingFault = true; }
    bool observeFailure(const PerformanceEvaluation& evaluation);
    bool needsSafetyFallback(uint32_t now, OperatingProfile active) const;

    uint32_t dwellRemaining(uint32_t now) const;
    uint8_t restrictedProfiles(uint32_t now) const;
    void expireFailureHistory(uint32_t now);
    bool pending() const { return current.outcome == AutoOutcome::Queued; }
    bool faulted() const { return recordingFault; }
    bool running() const { return enabled && activeSession; }
    const AutonomousDecision& decision() const { return current; }
    const AutonomousCounts& counts() const { return statistics; }

private:
    AutonomousConfig config;
    AutonomousDecision current;
    AutonomousCounts statistics;
    struct Failure { uint32_t at = 0; uint8_t count = 0; };
    Failure failures[profileCount]{};
    uint32_t sessionStart = 0, lastTransition = 0, lastWindow = 0, nextId = 0, lastFailureId = 0;
    bool enabled = false, activeSession = false, recordingFault = false, sawWindow = false, safetyAttempted = false;

    void block(AutoReason reason);
};

const char* autonomousReasonText(AutoReason reason);
const char* autonomousOutcomeName(AutoOutcome outcome);
extern const char autonomousCsvHeader[];
size_t formatAutonomousEvent(char* output, size_t capacity, const char* session, uint32_t sessionStart,
                             uint32_t now, const char* event, const AutonomousDecision& decision);
}
