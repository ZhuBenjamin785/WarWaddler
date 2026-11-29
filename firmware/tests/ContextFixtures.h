#pragma once

#include "LearningEngine.h"

#ifdef WADDLEBRAIN_NATIVE_TESTS
namespace waddleBrain {
struct LearningEngineTestAccess {
    static void beginOuting(LearningEngine& engine) { engine.beginOuting(); }
    static ExperienceResult submit(LearningEngine& engine, const PerformanceEvaluation& evaluation) {
        return engine.submit(evaluation, evaluation.context.opening);
    }
};
}
#endif

namespace contextFixtures {
using namespace waddleBrain;

// Convenient fixture inputs for the existing bandit and controller simulations.
struct ContextInput {
    MovementMode movement = MovementMode::Unknown;
    Measurement<RadioActivity> radioActivity;
    Measurement<uint32_t> batteryPercent;
    Measurement<float> gpsFixFraction;
};

inline ContextSnapshot snapshot(const ContextInput& input) {
    ContextSnapshot result;
    result.movement.value = input.movement;
    result.movement.evidence = Evidence::Ready;
    result.radio.value = input.radioActivity.value;
    if (input.radioActivity.valid) result.radio.evidence = Evidence::Ready;
    if (input.batteryPercent.valid && input.batteryPercent.value <= 100) {
        const auto percent = input.batteryPercent.value;
        result.battery.value = percent < 25 ? Band::Low : percent < 61 ? Band::Moderate : Band::High;
        result.battery.evidence = Evidence::Ready;
    }
    if (input.gpsFixFraction.valid && input.gpsFixFraction.value >= 0 && input.gpsFixFraction.value <= 1) {
        const auto fix = input.gpsFixFraction.value;
        result.gps.value = fix < .50f ? Band::Low : fix < .80f ? Band::Moderate : Band::High;
        result.gps.evidence = Evidence::Ready;
    }
    return result;
}

inline ContextKey testContext(const ContextInput& input) { return snapshot(input).key(); }

inline void fixedRewardComposition(PerformanceEvaluation& evaluation, float reward) {
    evaluation.sessionToken = 1;
    evaluation.outcomeVersion = learningOutcomeVersion;
    evaluation.compositionId = rewardContract::compositionId;
    evaluation.configurationId = rewardContract::configurationId;
    evaluation.confidence = .70f;
    evaluation.outcome = EvaluationOutcome::CompleteReward;
    evaluation.contributors = fullRewardComposition;
    for (uint8_t i = 0; i < rewardPartCount; ++i) {
        evaluation.effectiveWeights[i] = rewardWeights[i];
        evaluation.scores[i].set(reward >= 0 && reward <= 1 ? reward : 0.5f);
    }
}

inline FailureObservation isolatedFault(uint32_t time, FailureType type = FailureType::ProfileDeadline) {
    ProfileWorkEvidence work;
    work.durationMs = 2200;
    work.scheduleAgeMs = 70;
    work.activeIntervalMs = 65;
    work.baselineIntervalMs = 80;
    work.isolated = true;
    return observeScopedFailure(type, time, type == FailureType::InternalQueue ? 3 : work.durationMs, work);
}

inline void terminalOutcome(PerformanceEvaluation& evaluation) {
    evaluation.failure = FailureSummary{};
    evaluation.failure.record(isolatedFault(evaluation.endMs));
    evaluation.reason = EvaluationEnd::TerminalFailure;
    evaluation.outcome = EvaluationOutcome::TerminalFailure;
    evaluation.fullWindow = evaluation.sufficientEvidence = evaluation.comparable = evaluation.suitableForLearning = false;
    evaluation.reliability = ReliabilityConstraint::Unknown;
    evaluation.contributors = 0;
    evaluation.reward.set(0);
    for (uint8_t i = 0; i < rewardPartCount; ++i) {
        evaluation.effectiveWeights[i] = 0;
        evaluation.scores[i] = EvaluationScore{};
    }
}

inline void evaluatedIn(EvaluationContext& result, const ContextInput& input) {
    result.opening = result.closing = testContext(input);
    result.matching = 12;
}
}
