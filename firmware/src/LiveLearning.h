#pragma once

#include "LearningEngine.h"

namespace waddleBrain {
enum class LearningMode : uint8_t { Manual, Learning, Shadow, Autonomous };
constexpr bool learnsFromEvaluation(LearningMode mode) {
    return mode == LearningMode::Learning || mode == LearningMode::Shadow || mode == LearningMode::Autonomous;
}
enum class LearningDecision : uint8_t {
    Accepted, Negative, ModeChanged, Incomplete, IncompatibleReward, InsufficientEvidence,
    ContextUnavailable, ContextChanged, UnconfirmedFailure, InvalidReward, InvalidProfile, CounterSaturated,
    IncompatibleComposition, IncompatibleConfiguration, IncompatibleOutcome, ExternalFailure, ProfileMismatch,
    DuplicateOutcome, WrongWindow, Disabled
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
    uint32_t sessionToken = 0, compositionId = 0, configurationId = 0;
    uint16_t rewardVersion = 0, outcomeVersion = 0;
    ReliabilityConstraint reliability = ReliabilityConstraint::Unknown;
    EvaluationEnd endReason = EvaluationEnd::SessionEnd;
    EvaluationOutcome evaluatedOutcome = EvaluationOutcome::Unscored;
    FailureAttribution attribution = FailureAttribution::None;
    LearningDecision decision = LearningDecision::Incomplete;
};

class LiveLearning {
public:
#ifdef WADDLEBRAIN_NATIVE_TESTS
    explicit LiveLearning(const LearningConfig& config = {}, uint32_t seed = 1) : model(config, seed) {}
#endif
    LearningMode mode() const { return currentMode; }
    void toggle();
    void returnToManual();
    void beginSession(uint32_t start, ContextKey context, OperatingProfile profile, uint32_t token = 1);
    void openWindow(uint32_t start, ContextKey context, OperatingProfile profile);
    void endSession();
    bool process(const PerformanceEvaluation& evaluation);

    const LearningEngine& engine() const { return model; }
    Recommendation recommendForDecision(ContextKey context, uint8_t eligible = allProfileActions, uint32_t now = 0);
    const LiveLearningCounts& totals() const { return lifetime; }
    const LiveLearningCounts& powerOnCounts() const { return powerOn; }
    uint32_t powerOnExploration() const { return bootExploration; }
    uint32_t powerOnExploitation() const { return bootExploitation; }
    const LiveLearningCounts& sessionCounts() const { return session; }
    const EvaluationScore& latestAccepted() const { return lastAccepted; }
    ContextKey latestAcceptedContext() const { return lastAcceptedContext; }
    const LearningEvent& event() const { return lastEvent; }
    LearningDecision intakeStatus() const { return lastIntake; }

private:
    friend class BrainStorage;
    bool restoreKnowledge(const LearningEntry (&entries)[contextActionCount], const LearningStatistics& statistics,
                          const LiveLearningCounts& totals);

    LearningEngine model;
    LearningMode currentMode = LearningMode::Manual;
    LiveLearningCounts lifetime, powerOn, session;
    EvaluationScore lastAccepted;
    ContextKey lastAcceptedContext;
    LearningEvent lastEvent;
    ContextKey windowContext;
    uint32_t windowStart = 0, lastEvaluationId = 0, lastClosedEnd = 0, sessionToken = 0;
    OperatingProfile windowProfile = OperatingProfile::Count;
    LearningDecision lastIntake = LearningDecision::WrongWindow;
    uint32_t bootExploration = 0, bootExploitation = 0;
    bool active = false, windowOpen = false, touchedLearning = false, modeChanged = false;

    LearningDecision assess(const PerformanceEvaluation& evaluation);
    void setMode(LearningMode mode);
};

const char* learningModeName(LearningMode mode);
const char* learningDecisionName(LearningDecision decision);
extern const char learningCsvHeader[];
size_t formatLearningEvent(char* output, size_t capacity, const char* session, uint32_t sessionStart,
                           const LearningEvent& event);
}
