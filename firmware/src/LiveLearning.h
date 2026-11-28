#pragma once

#include "LearningEngine.h"

namespace waddleBrain {
enum class LearningMode : uint8_t { Manual, Learning, Shadow, Autonomous };
constexpr bool learnsFromEvaluation(LearningMode mode) {
    return mode == LearningMode::Learning || mode == LearningMode::Shadow || mode == LearningMode::Autonomous;
}
enum class LearningDecision : uint8_t {
    Accepted, Negative, ModeChanged, Incomplete, IncompatibleReward, InsufficientEvidence,
    ContextUnavailable, ContextChanged, UnconfirmedFailure, InvalidReward, InvalidProfile, CounterSaturated
};

struct LiveLearningCounts {
    uint32_t successful = 0, negative = 0, rejected = 0;
    uint64_t accepted() const { return uint64_t(successful) + negative; }
};

struct LearningEvent {
    uint32_t evaluationId = 0, startMs = 0, endMs = 0;
    OperatingProfile profile = defaultProfile;
    LearningMode mode = LearningMode::Manual;
    ContextKey startContext, evaluatedContext;
    EvaluationScore reward;
    float confidence = 0;
    uint16_t rewardVersion = 0;
    ReliabilityConstraint reliability = ReliabilityConstraint::Unknown;
    EvaluationEnd endReason = EvaluationEnd::SessionEnd;
    LearningDecision decision = LearningDecision::Incomplete;
};

class LiveLearning {
public:
    LearningMode mode() const { return currentMode; }
    void toggle();
    void returnToManual();
    void beginSession(uint32_t start, ContextKey context);
    void openWindow(uint32_t start, ContextKey context);
    void endSession();
    void observeContext(ContextKey context);
    bool process(const PerformanceEvaluation& evaluation,
                 FailureAttribution attribution = FailureAttribution::Unconfirmed);

    const LearningEngine& engine() const { return model; }
    Recommendation recommendForDecision(ContextKey context, uint8_t eligible = allProfileActions);
    const LiveLearningCounts& totals() const { return lifetime; }
    const LiveLearningCounts& powerOnCounts() const { return powerOn; }
    uint32_t powerOnExploration() const { return bootExploration; }
    uint32_t powerOnExploitation() const { return bootExploitation; }
    bool restoreKnowledge(const LearningEntry (&entries)[contextActionCount], const LearningStatistics& statistics,
                          const LiveLearningCounts& totals);
    const LiveLearningCounts& sessionCounts() const { return session; }
    const EvaluationScore& latestAccepted() const { return lastAccepted; }
    ContextKey latestAcceptedContext() const { return lastAcceptedContext; }
    const LearningEvent& event() const { return lastEvent; }

private:
    LearningEngine model;
    LearningMode currentMode = LearningMode::Manual;
    LiveLearningCounts lifetime, powerOn, session;
    EvaluationScore lastAccepted;
    ContextKey lastAcceptedContext;
    LearningEvent lastEvent;
    ContextKey windowContext;
    uint32_t windowStart = 0, lastEvaluationId = 0;
    uint32_t bootExploration = 0, bootExploitation = 0;
    uint16_t matchingSamples = 0, changedSamples = 0, unavailableSamples = 0;
    bool active = false, windowOpen = false, touchedLearning = false, modeChanged = false;

    LearningDecision assess(const PerformanceEvaluation& evaluation, FailureAttribution attribution);
    void setMode(LearningMode mode);
};

ContextInput makeLiveContext(uint32_t now, const EnvironmentState& movement, const TelemetrySnapshot& telemetry,
                             bool receiverReporting);
const char* learningModeName(LearningMode mode);
const char* learningDecisionName(LearningDecision decision);
extern const char learningCsvHeader[];
size_t formatLearningEvent(char* output, size_t capacity, const char* session, uint32_t sessionStart,
                           const LearningEvent& event);
}
