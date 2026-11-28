#include "LiveLearning.h"

namespace waddleBrain {
namespace {
void count(uint32_t& value) {
    if (value < UINT32_MAX) ++value;
}

void countSample(uint16_t& value) {
    if (value < UINT16_MAX) ++value;
}

template<typename T>
Measurement<T> fresh(Measurement<T> sample, uint32_t now, uint32_t maximumAge) {
    if (now - sample.measuredAtMs > maximumAge) sample.valid = false;
    return sample;
}
}

ContextInput makeLiveContext(uint32_t now, const EnvironmentState& movement, const TelemetrySnapshot& telemetry,
                             bool receiverReporting) {
    ContextInput input;
    if (movement.gpsValid) input.movement = movement.mode;
    input.radioActivity = fresh(telemetry.activity, now, 2500);
    input.batteryPercent = fresh(telemetry.batteryPercent, now, 10000);
    const auto coverage = fresh(telemetry.gpsCoveragePercent, now, 2500);
    if (receiverReporting && coverage.valid) input.gpsFixFraction.set(coverage.value / 100.0f, coverage.measuredAtMs);
    return input;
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

void LiveLearning::beginSession(uint32_t start, ContextKey context) {
    session = LiveLearningCounts{};
    lastEvent = LearningEvent{};
    lastEvaluationId = 0;
    active = true;
    openWindow(start, context);
}

void LiveLearning::openWindow(uint32_t start, ContextKey context) {
    if (!active) return;
    windowStart = start;
    windowContext = context;
    windowOpen = true;
    touchedLearning = learnsFromEvaluation(currentMode);
    modeChanged = false;
    matchingSamples = changedSamples = unavailableSamples = 0;
}

void LiveLearning::endSession() {
    active = windowOpen = false;
}

void LiveLearning::observeContext(ContextKey context) {
    if (!windowOpen || !touchedLearning || modeChanged) return;
    if (!context.valid()) countSample(unavailableSamples);
    else if (context.index != windowContext.index) countSample(changedSamples);
    else countSample(matchingSamples);
}

LearningDecision LiveLearning::assess(const PerformanceEvaluation& evaluation, FailureAttribution attribution) {
    if (modeChanged || !learnsFromEvaluation(currentMode)) return LearningDecision::ModeChanged;
    if (!evaluation.fullWindow || evaluation.reason != EvaluationEnd::Duration) return LearningDecision::Incomplete;
    if (evaluation.rewardVersion != model.configuration().rewardVersion) return LearningDecision::IncompatibleReward;
    if (evaluation.context.changes) return LearningDecision::ContextChanged;
    if (!evaluation.sufficientEvidence || !evaluation.comparable ||
        !(evaluation.confidence >= RewardConfig{}.minimumConfidence && evaluation.confidence <= 1))
        return LearningDecision::InsufficientEvidence;
    if (!windowContext.valid() || !lastEvent.evaluatedContext.valid()) return LearningDecision::ContextUnavailable;
    if (windowContext.index != lastEvent.evaluatedContext.index) return LearningDecision::ContextChanged;
    const uint32_t samples = uint32_t(matchingSamples) + changedSamples + unavailableSamples;
    if (changedSamples >= 3 && changedSamples * 4u >= samples) return LearningDecision::ContextChanged;
    if (unavailableSamples >= 3 && unavailableSamples * 4u >= samples) return LearningDecision::ContextUnavailable;
    if (matchingSamples < 3) return LearningDecision::InsufficientEvidence;

    switch (model.submit(evaluation, attribution)) {
        case ExperienceResult::Learned: return LearningDecision::Accepted;
        case ExperienceResult::ReliabilityFailureRecorded: return LearningDecision::Negative;
        case ExperienceResult::InvalidContext: return LearningDecision::ContextUnavailable;
        case ExperienceResult::IncompatibleReward: return LearningDecision::IncompatibleReward;
        case ExperienceResult::UnconfirmedFailure: return LearningDecision::UnconfirmedFailure;
        case ExperienceResult::InvalidReward: return LearningDecision::InvalidReward;
        case ExperienceResult::InvalidProfile: return LearningDecision::InvalidProfile;
        case ExperienceResult::CounterSaturated: return LearningDecision::CounterSaturated;
        case ExperienceResult::Inconclusive: return LearningDecision::InsufficientEvidence;
    }
    return LearningDecision::InsufficientEvidence;
}

bool LiveLearning::process(const PerformanceEvaluation& evaluation, FailureAttribution attribution) {
    if (!windowOpen || evaluation.sequence <= lastEvaluationId || evaluation.startMs != windowStart) return false;
    lastEvaluationId = evaluation.sequence;
    windowOpen = false;
    if (!touchedLearning) return false;
    lastEvent.evaluationId = evaluation.sequence;
    lastEvent.startMs = evaluation.startMs;
    lastEvent.endMs = evaluation.endMs;
    lastEvent.profile = evaluation.profile;
    lastEvent.mode = currentMode;
    lastEvent.startContext = windowContext;
    lastEvent.evaluatedContext = model.classifyEvaluation(evaluation);
    lastEvent.reward = evaluation.reward;
    lastEvent.confidence = evaluation.confidence;
    lastEvent.rewardVersion = evaluation.rewardVersion;
    lastEvent.reliability = evaluation.reliability;
    lastEvent.endReason = evaluation.reason;
    lastEvent.decision = assess(evaluation, attribution);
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

Recommendation LiveLearning::recommendForDecision(ContextKey context, uint8_t eligible) {
    if (currentMode != LearningMode::Shadow && currentMode != LearningMode::Autonomous) return Recommendation{};
    const auto choice = model.recommend(context, eligible, currentMode == LearningMode::Autonomous);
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
