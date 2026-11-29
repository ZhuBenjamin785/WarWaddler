#include "LiveLearning.h"

namespace waddleBrain {
namespace {
void count(uint32_t& value) {
    if (value < UINT32_MAX) ++value;
}

}

void LiveLearning::toggle() {
    switch (currentMode) {
        case LearningMode::Manual: setMode(LearningMode::Learning); break;
        case LearningMode::Learning: setMode(LearningMode::Shadow); break;
        case LearningMode::Shadow: setMode(LearningMode::Autonomous); break;
        case LearningMode::Autonomous: returnToManual(); break;
    }
}

void LiveLearning::returnToManual() { setMode(LearningMode::Manual); }

void LiveLearning::setMode(LearningMode mode) {
    if (mode == currentMode) return;
    currentMode = mode;
    if (!windowOpen) return;
    modeChanged = true;
    touchedLearning |= learnsFromEvaluation(currentMode);
}

void LiveLearning::beginSession(uint32_t start, ContextKey context, OperatingProfile profile, uint32_t token) {
    model.beginOuting();
    sessionToken = token;
    lastIntake = LearningDecision::WrongWindow;
    session = LiveLearningCounts{};
    lastEvent = LearningEvent{};
    lastEvaluationId = 0;
    active = true;
    windowOpen = false;
    openWindow(start, context, profile);
}

void LiveLearning::openWindow(uint32_t start, ContextKey context, OperatingProfile profile) {
    if (!active || (lastEvaluationId && start - lastClosedEnd > INT32_MAX)) return;
    // An empty opening may be replaced by a different profile at the exact same boundary.
    if (windowOpen && (start != windowStart || profile == windowProfile)) return;
    if (!windowOpen && lastEvaluationId && start == windowStart && profile == windowProfile) return;
    windowStart = start;
    windowProfile = profile;
    windowContext = context;
    windowOpen = true;
    touchedLearning = learnsFromEvaluation(currentMode);
    modeChanged = false;
}

void LiveLearning::endSession() {
    active = windowOpen = false;
}

LearningDecision LiveLearning::assess(const PerformanceEvaluation& evaluation) {
    if (modeChanged || !learnsFromEvaluation(currentMode)) return LearningDecision::ModeChanged;
    if (evaluation.profile != windowProfile) return LearningDecision::ProfileMismatch;
    switch (model.submit(evaluation, windowContext)) {
        case ExperienceResult::Learned: return LearningDecision::Accepted;
        case ExperienceResult::ReliabilityFailureRecorded: return LearningDecision::Negative;
        case ExperienceResult::InvalidContext: return LearningDecision::ContextUnavailable;
        case ExperienceResult::IncompatibleReward: return LearningDecision::IncompatibleReward;
        case ExperienceResult::UnconfirmedFailure: return LearningDecision::UnconfirmedFailure;
        case ExperienceResult::InvalidReward: return LearningDecision::InvalidReward;
        case ExperienceResult::InvalidProfile: return LearningDecision::InvalidProfile;
        case ExperienceResult::CounterSaturated: return LearningDecision::CounterSaturated;
        case ExperienceResult::Inconclusive: return LearningDecision::InsufficientEvidence;
        case ExperienceResult::IncompatibleComposition: return LearningDecision::IncompatibleComposition;
        case ExperienceResult::IncompatibleConfiguration: return LearningDecision::IncompatibleConfiguration;
        case ExperienceResult::IncompatibleOutcome: return LearningDecision::IncompatibleOutcome;
        case ExperienceResult::Incomplete: return LearningDecision::Incomplete;
        case ExperienceResult::ContextChanged: return LearningDecision::ContextChanged;
        case ExperienceResult::ExternalFailure: return LearningDecision::ExternalFailure;
    }
    return LearningDecision::InsufficientEvidence;
}

bool LiveLearning::process(const PerformanceEvaluation& evaluation) {
    if (evaluation.sessionToken != sessionToken || !sessionToken) {
        lastIntake = LearningDecision::WrongWindow;
        return false;
    }
    if (!evaluation.sequence || lastEvaluationId == UINT32_MAX) {
        lastIntake = LearningDecision::CounterSaturated;
        return false;
    }
    if (evaluation.sequence <= lastEvaluationId) {
        lastIntake = LearningDecision::DuplicateOutcome;
        return false;
    }
    if (!windowOpen || evaluation.sequence != lastEvaluationId + 1 || evaluation.startMs != windowStart) {
        lastIntake = LearningDecision::WrongWindow;
        return false;
    }
    lastEvaluationId = evaluation.sequence;
    lastClosedEnd = evaluation.endMs;
    windowOpen = false;
    if (!touchedLearning) {
        lastIntake = LearningDecision::Disabled;
        return false;
    }
    lastEvent.evaluationId = evaluation.sequence;
    lastEvent.startMs = evaluation.startMs;
    lastEvent.endMs = evaluation.endMs;
    lastEvent.profile = evaluation.profile;
    lastEvent.mode = currentMode;
    lastEvent.startContext = windowContext;
    lastEvent.evaluatedContext = evaluation.context.closing;
    lastEvent.reward = evaluation.reward;
    lastEvent.confidence = evaluation.confidence;
    lastEvent.rewardVersion = evaluation.rewardVersion;
    lastEvent.outcomeVersion = evaluation.outcomeVersion;
    lastEvent.compositionId = evaluation.compositionId;
    lastEvent.configurationId = evaluation.configurationId;
    lastEvent.sessionToken = evaluation.sessionToken;
    lastEvent.reliability = evaluation.reliability;
    lastEvent.endReason = evaluation.reason;
    lastEvent.evaluatedOutcome = evaluation.outcome;
    lastEvent.attribution = evaluation.failure.primary.attribution;
    lastEvent.decision = lastIntake = assess(evaluation);
    if (lastEvent.decision == LearningDecision::Accepted) {
        count(lifetime.successful);
        count(powerOn.successful);
        count(session.successful);
        lastAccepted = lastEvent.reward;
        lastAcceptedContext = windowContext;
    } else if (lastEvent.decision == LearningDecision::Negative) {
        count(lifetime.negative);
        count(powerOn.negative);
        count(session.negative);
        lastAccepted = lastEvent.reward;
        lastAcceptedContext = windowContext;
    } else {
        count(lifetime.rejected);
        count(powerOn.rejected);
        count(session.rejected);
    }
    return true;
}

bool LiveLearning::restoreKnowledge(const LearningEntry (&entries)[contextActionCount],
                                    const LearningStatistics& stats, const LiveLearningCounts& totals) {
    if (active || !model.restore(entries, stats)) return false;
    lifetime = totals;
    session = LiveLearningCounts{};
    lastEvent = LearningEvent{};
    lastAccepted = EvaluationScore{};
    lastAcceptedContext = ContextKey{};
    returnToManual();
    return true;
}

const char* learningModeName(LearningMode mode) {
    switch (mode) {
        case LearningMode::Manual: return "MANUAL";
        case LearningMode::Learning: return "LEARNING";
        case LearningMode::Shadow: return "SHADOW";
        case LearningMode::Autonomous: return "AUTONOMOUS";
    }
    return "MANUAL";
}

Recommendation LiveLearning::recommendForDecision(ContextKey context, uint8_t eligible, uint32_t now) {
    if (currentMode != LearningMode::Shadow && currentMode != LearningMode::Autonomous) return Recommendation{};
    model.noteActivity(context, now);
    const auto choice = model.recommend(context, eligible);
    if (choice.reason == RecommendationReason::Exploration) count(bootExploration);
    if (choice.reason == RecommendationReason::Exploitation) count(bootExploitation);
    return choice;
}

const char* learningDecisionName(LearningDecision decision) {
    switch (decision) {
        case LearningDecision::Accepted: return "accepted";
        case LearningDecision::Negative: return "negative";
        case LearningDecision::ModeChanged: return "mode_changed";
        case LearningDecision::Incomplete: return "incomplete";
        case LearningDecision::IncompatibleReward: return "incompatible_reward";
        case LearningDecision::IncompatibleComposition: return "incompatible_composition";
        case LearningDecision::IncompatibleConfiguration: return "incompatible_configuration";
        case LearningDecision::IncompatibleOutcome: return "incompatible_outcome";
        case LearningDecision::ExternalFailure: return "external_failure";
        case LearningDecision::ProfileMismatch: return "profile_mismatch";
        case LearningDecision::DuplicateOutcome: return "duplicate_outcome";
        case LearningDecision::WrongWindow: return "wrong_window";
        case LearningDecision::Disabled: return "learning_disabled";
        case LearningDecision::InsufficientEvidence: return "insufficient_evidence";
        case LearningDecision::ContextUnavailable: return "context_unavailable";
        case LearningDecision::ContextChanged: return "context_changed";
        case LearningDecision::UnconfirmedFailure: return "unconfirmed_reliability_failure";
        case LearningDecision::InvalidReward: return "invalid_reward";
        case LearningDecision::InvalidProfile: return "invalid_profile";
        case LearningDecision::CounterSaturated: return "counter_saturated";
    }
    return "unknown";
}
}
