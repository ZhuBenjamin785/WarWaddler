#include "ContextFixtures.h"
#include "ShadowAdvisor.h"

#include <stdio.h>

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define TEST_FUNCTION constexpr
#else
#define TEST_FUNCTION
#endif

namespace {
using namespace waddleBrain;
using namespace contextFixtures;

TEST_FUNCTION ContextInput walking() {
    ContextInput input;
    input.movement = MovementMode::Warwalking;
    input.radioActivity.set(RadioActivity::Moderate, 0);
    input.batteryPercent.set(72, 0);
    input.gpsFixFraction.set(.96f, 0);
    return input;
}

TEST_FUNCTION PerformanceEvaluation sample(uint32_t id, uint32_t start, OperatingProfile profile, float reward) {
    PerformanceEvaluation evaluation;
    const auto env = walking();
    evaluation.sequence = id;
    evaluation.startMs = start;
    evaluation.endMs = start + 60000;
    evaluation.profile = profile;
    evaluation.reason = EvaluationEnd::Duration;
    evaluation.context.movement = env.movement;
    evaluation.context.activity = env.radioActivity;
    evaluation.context.batteryPercent = env.batteryPercent;
    evaluation.context.gpsFixFraction = env.gpsFixFraction;
    evaluatedIn(evaluation.context, env);
    evaluation.raw.gpsSentences = 60;
    evaluation.raw.gpsLiveMs = 60000;
    evaluation.reliability = ReliabilityConstraint::Passed;
    evaluation.fullWindow = evaluation.sufficientEvidence = evaluation.comparable = evaluation.suitableForLearning = true;
    evaluation.rewardVersion = RewardConfig{}.version;
    fixedRewardComposition(evaluation, reward);
    evaluation.confidence = .70f;
    evaluation.reward.set(reward);
    return evaluation;
}

TEST_FUNCTION bool train(LiveLearning& learning, uint8_t count, const float (&rewards)[profileCount]) {
    learning.toggle();
    const auto key = testContext(walking());
    learning.beginSession(0, key, OperatingProfile::Economy);
    uint32_t index = 0;
    for (uint8_t i = 0; i < profileCount; ++i) {
        for (uint8_t n = 0; n < count; ++n) {
            const uint32_t start = index * 60000;
            if (index) learning.openWindow(start, key, static_cast<OperatingProfile>(i));
            if (!learning.process(sample(++index, start, static_cast<OperatingProfile>(i), rewards[i])) ||
                learning.event().decision != LearningDecision::Accepted) return false;
        }
    }
    learning.endSession();
    learning.toggle();
    return learning.mode() == LearningMode::Shadow;
}

TEST_FUNCTION bool modesAndColdStart() {
    LiveLearning learning;
    ShadowAdvisor shadow;
    const auto key = testContext(walking());
    shadow.beginSession(100);
    if (learning.mode() != LearningMode::Manual ||
        shadow.openWindow(100, 101, key, OperatingProfile::Balanced, learning)) return false;
    learning.toggle();
    if (learning.mode() != LearningMode::Learning ||
        shadow.openWindow(100, 101, key, OperatingProfile::Balanced, learning)) return false;
    learning.toggle();
    if (learning.mode() != LearningMode::Shadow ||
        !shadow.openWindow(100, 101, key, OperatingProfile::Balanced, learning)) return false;
    const auto* decision = shadow.current();
    if (!decision || decision->reason != ShadowReason::ColdStart ||
        decision->confidence != ShadowConfidence::Untrained ||
        decision->recommendation.profile != OperatingProfile::Balanced || !decision->matched ||
        decision->recommendedEstimate().experiences || shadow.sessionCounts().fallback != 1) return false;
    if (!shadow.leaveShadowMode() || shadow.current()->validity != ShadowValidity::Disabled ||
        shadow.leaveShadowMode()) return false;
    learning.toggle();
    if (learning.mode() != LearningMode::Autonomous) return false;
    learning.toggle();
    if (learning.mode() != LearningMode::Manual || !shadow.closeWindow(100, 1, true)) return false;
    return shadow.sessionCounts().invalidated == 0 && shadow.eventDecision().evaluationId == 1 &&
        !shadow.current();
}

TEST_FUNCTION bool duplicateBoundariesAndAgreement() {
    LiveLearning learning;
    learning.toggle();
    learning.toggle();
    ShadowAdvisor shadow;
    const auto key = testContext(walking());
    constexpr uint32_t start = UINT32_MAX - 10000u;
    shadow.beginSession(start);
    if (!shadow.openWindow(start, start + 1, ContextKey{}, OperatingProfile::Performance, learning)) return false;
    const auto& decision = shadow.eventDecision();
    if (decision.reason != ShadowReason::ContextUnavailable || decision.confidence != ShadowConfidence::Untrained ||
        decision.recommendation.profile != OperatingProfile::Balanced || decision.context.valid() ||
        decision.matched || shadow.sessionCounts().differed != 1 ||
        shadow.openWindow(start, start + 2, ContextKey{}, OperatingProfile::Performance, learning)) return false;
    if (shadow.manualTransition(OperatingProfile::Performance, OperatingProfile::Balanced, key) ||
        !shadow.manualTransition(OperatingProfile::Performance, OperatingProfile::Balanced, ContextKey{}) ||
        shadow.manualTransition(OperatingProfile::Economy, OperatingProfile::Balanced, ContextKey{}) ||
        !shadow.closeWindow(start, 10, false) || decision.evaluationId != 10 || !decision.followed ||
        shadow.openWindow(start, start + 3, ContextKey{}, OperatingProfile::Balanced, learning)) return false;

    const auto next = start + 60000u;
    if (!shadow.openWindow(next, next, key, OperatingProfile::Balanced, learning) ||
        shadow.manualTransition(OperatingProfile::Performance, OperatingProfile::Balanced, key) ||
        !shadow.closeWindow(next, 11, false) ||
        shadow.openWindow(start, next + 1, key, OperatingProfile::Balanced, learning)) return false;
    const auto& totals = shadow.sessionCounts();
    if (totals.total != 2 || totals.matched != 1 || totals.differed != 1 || totals.followed != 1) return false;
    shadow.endSession();
    shadow.beginSession(next + 60000u);
    return shadow.sessionCounts().total == 0 && shadow.lifetimeCounts().total == 2 &&
        shadow.lifetimeCounts().followed == 1;
}

TEST_FUNCTION bool staleAfterSustainedChange() {
    LiveLearning learning;
    learning.toggle();
    learning.toggle();
    ShadowAdvisor advisor;
    advisor.beginSession(0);
    const auto key = testContext(walking());
    if (!advisor.openWindow(0, 0, key, OperatingProfile::Economy, learning)) return false;
    if (advisor.observeContext(ContextKey{}) || advisor.observeContext(ContextKey{}) ||
        advisor.observeContext(key) ||
        advisor.observeContext(ContextKey{}) || advisor.observeContext(ContextKey{}) ||
        !advisor.observeContext(ContextKey{}) || advisor.observeContext(ContextKey{})) return false;
    if (advisor.current()->validity != ShadowValidity::Stale || advisor.sessionCounts().invalidated != 1 ||
        advisor.manualTransition(OperatingProfile::Economy, OperatingProfile::Balanced, key)) return false;
    if (!advisor.closeWindow(0, 1, true) || advisor.eventDecision().validity != ShadowValidity::Stale ||
        advisor.sessionCounts().invalidated != 1) return false;
    if (!advisor.openWindow(60000, 60000, key, OperatingProfile::Economy, learning) ||
        !advisor.closeWindow(60000, 2, true)) return false;
    return advisor.sessionCounts().invalidated == 2;
}

TEST_FUNCTION bool explorationUsesActualEvidence() {
    LiveLearning learning;
    learning.toggle();
    const auto key = testContext(walking());
    learning.beginSession(0, key, defaultProfile);
    for (uint32_t i = 0; i < 3; ++i) {
        if (i) learning.openWindow(i * 60000, key, defaultProfile);
        if (!learning.process(sample(i + 1, i * 60000, defaultProfile, .7f))) return false;
    }
    learning.endSession();
    learning.toggle();
    ShadowAdvisor advisor;
    advisor.beginSession(190000);
    for (uint32_t i = 0; i < 20; ++i) {
        const uint32_t time = 190000 + i * 60000;
        if (!advisor.openWindow(time, time, key, defaultProfile, learning)) return false;
        const auto& decision = advisor.eventDecision();
        if (decision.recommendation.probe == ExplorationKind::Coverage)
            return decision.recommendation.reason == RecommendationReason::Exploration &&
                decision.reason == ShadowReason::UndertrainedAction && decision.recommendation.profile != defaultProfile &&
                decision.confidence == ShadowConfidence::Untrained && decision.explorationProbability > .40f &&
                decision.explorationProbability < .50f && learning.engine().statistics().experiences == 3;
        if (!advisor.closeWindow(time, i + 1, true)) return false;
    }
    return false;
}

TEST_FUNCTION bool checkTrained(uint8_t count, const float (&rewards)[profileCount], OperatingProfile expected,
                                ShadowReason reason, ShadowConfidence confidence) {
    LiveLearning learning;
    if (!train(learning, count, rewards)) return false;
    const auto key = testContext(walking());
    ShadowAdvisor advisor;
    advisor.beginSession(10000000);
    bool sawExploration = false, sawExploitation = false;
    for (uint32_t i = 0; i < 20; ++i) {
        const uint32_t start = 10000000 + i * 60000;
        if (!advisor.openWindow(start, start, key, defaultProfile, learning)) return false;
        const auto& choice = advisor.eventDecision();
        if (choice.recommendation.reason == RecommendationReason::Exploitation) {
            if (choice.recommendation.profile != expected || choice.reason != reason ||
                choice.confidence != confidence || choice.recommendedEstimate().experiences != count) return false;
            sawExploitation = true;
        } else {
            if (choice.recommendation.reason != RecommendationReason::Exploration ||
                choice.reason != ShadowReason::Exploration || choice.confidence != ShadowConfidence::Low) return false;
            sawExploration = true;
        }
        if (!advisor.closeWindow(start, i + 1, false)) return false;
    }
    return sawExploration && sawExploitation && advisor.sessionCounts().total == 20 &&
        learning.engine().statistics().experiences == count * profileCount;
}

TEST_FUNCTION bool trainedChoicesAndConfidence() {
    const float clear[profileCount] = {.55f, .59f, .9f};
    const float similar[profileCount] = {.82f, .84f, .61f};
    return checkTrained(20, clear, OperatingProfile::Performance, ShadowReason::HighestSupportedReward,
                        ShadowConfidence::Low) &&
        checkTrained(12, clear, OperatingProfile::Performance, ShadowReason::HighestSupportedReward,
                     ShadowConfidence::Low) &&
        checkTrained(20, similar, OperatingProfile::Balanced, ShadowReason::SimilarSupportedRewards,
                     ShadowConfidence::Low);
}

TEST_FUNCTION bool learnOnlyExecutedProfile() {
    LiveLearning learning;
    learning.toggle();
    learning.toggle();
    const auto key = testContext(walking());
    learning.beginSession(0, key, OperatingProfile::Performance);
    ShadowAdvisor advisor;
    advisor.beginSession(0);
    if (!advisor.openWindow(0, 0, key, OperatingProfile::Performance, learning) ||
        advisor.current()->recommendation.profile != OperatingProfile::Balanced ||
        learning.totals().accepted()) return false;
    if (!learning.process(sample(1, 0, OperatingProfile::Performance, .81f)) ||
        learning.event().decision != LearningDecision::Accepted ||
        !advisor.closeWindow(0, 1, false)) return false;
    const auto* actual = learning.engine().inspect(key, OperatingProfile::Performance);
    const auto* hypothetical = learning.engine().inspect(key, OperatingProfile::Balanced);
    return actual->experiences == 1 && actual->estimatedReward == .81f && !hypothetical->experiences &&
        advisor.eventDecision().recommendedEstimate().experiences == 0 &&
        learning.totals().successful == 1 && learning.totals().negative == 0 &&
        advisor.sessionCounts().differed == 1 && advisor.sessionCounts().followed == 0;
}
}

static_assert(sizeof(waddleBrain::ShadowAdvisor) < 512, "Shadow state must remain bounded");

#define SHADOW_TESTS(check) \
    check(modesAndColdStart) \
    check(duplicateBoundariesAndAgreement) \
    check(staleAfterSustainedChange) \
    check(explorationUsesActualEvidence) \
    check(trainedChoicesAndConfidence) \
    check(learnOnlyExecutedProfile)

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define CHECK_CASE(name) static_assert(name(), #name);
SHADOW_TESTS(CHECK_CASE)
#else
int main() {
#define CHECK_CASE(name) if (!name()) { fprintf(stderr, "%s failed\n", #name); return 1; }
    SHADOW_TESTS(CHECK_CASE)
    puts("WaddleBrain shadow advisor tests passed.");
}
#endif
