#include "ContextFixtures.h"
#include "AutonomousController.h"

#include <stdio.h>

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define TEST_FUNCTION constexpr
#else
#define TEST_FUNCTION
#endif

namespace {
using namespace waddleBrain;
using namespace contextFixtures;

TEST_FUNCTION ShadowDecision choose(uint32_t time, OperatingProfile active, OperatingProfile next,
                                    RecommendationReason selection = RecommendationReason::Exploitation) {
    ShadowDecision result;
    result.windowStartMs = result.issuedAtMs = time;
    result.context = ContextKey(10);
    result.activeAtIssue = active;
    result.recommendation.profile = next;
    result.recommendation.reason = selection;
    result.validity = ShadowValidity::Current;
    for (auto& entry : result.estimates) {
        entry.experiences = 10;
        entry.estimatedReward = .45f;
    }
    result.estimates[profileIndex(next)].estimatedReward = .80f;
    return result;
}

TEST_FUNCTION bool safeTransitionAndDwell() {
    OperatingProfiles profiles;
    profiles.restore(OperatingProfile::Economy, 0);
    AutonomousController controller;
    controller.beginSession(120000, 0);
    auto proposal = choose(120000, profiles.current(), OperatingProfile::Performance);
    if (controller.consider(proposal, 120000, allProfileActions, false)) return false;
    controller.enable();
    if (!controller.consider(proposal, 120000, allProfileActions, false) || !controller.pending()) return false;
    controller.requestResult(profiles.request(controller.decision().requested));
    if (profiles.applyPending(124000, false) || !controller.pending() ||
        !controller.validatePending(124000, proposal.context, profiles.requested(), allProfileActions) ||
        !profiles.applyPending(124000, true)) return false;
    controller.transitionApplied(124000, profiles.current(), 124000);
    if (controller.pending() || controller.decision().actual != OperatingProfile::Performance ||
        controller.decision().outcome != AutoOutcome::Applied || controller.dwellRemaining(124000) != 120000 ||
        controller.dwellRemaining(244000) || controller.linkEvaluation(120000, 1) ||
        !controller.linkEvaluation(124000, 2) || controller.linkEvaluation(124000, 2)) return false;

    proposal = choose(184000, profiles.current(), OperatingProfile::Economy, RecommendationReason::Exploration);
    proposal.recommendation.bonus[profileIndex(OperatingProfile::Economy)] = .26f;
    proposal.recommendation.decisionScore[profileIndex(OperatingProfile::Economy)] = 1.06f;
    return controller.consider(proposal, 184000, allProfileActions, false) &&
        controller.decision().reason == AutoReason::Dwell && !controller.pending() &&
        !controller.consider(proposal, 184002, allProfileActions, false) &&
        controller.counts().applied == 1 && controller.counts().blocked == 1;
}

TEST_FUNCTION bool improvementValidityAndProfileMasks() {
    AutonomousController controller;
    controller.enable();
    controller.beginSession(120000, 0);
    auto proposal = choose(120000, defaultProfile, OperatingProfile::Economy);
    proposal.estimates[profileIndex(defaultProfile)].estimatedReward = .78f;
    if (!controller.consider(proposal, 120000, allProfileActions, false) ||
        controller.decision().reason != AutoReason::InsufficientImprovement) return false;
    proposal = choose(180000, defaultProfile, OperatingProfile::Economy, RecommendationReason::Exploration);
    proposal.recommendation.bonus[profileIndex(OperatingProfile::Economy)] = .26f;
    proposal.recommendation.decisionScore[profileIndex(OperatingProfile::Economy)] = 1.06f;
    if (!controller.consider(proposal, 180000, profileAction(defaultProfile), false) ||
        controller.decision().reason != AutoReason::Restricted) return false;
    proposal = choose(240000, defaultProfile, defaultProfile);
    if (!controller.consider(proposal, 240000, allProfileActions, false) ||
        controller.decision().reason != AutoReason::AlreadyActive) return false;
    proposal = choose(300000, defaultProfile, OperatingProfile::Economy);
    proposal.validity = ShadowValidity::Stale;
    if (!controller.consider(proposal, 300000, allProfileActions, false) ||
        controller.decision().reason != AutoReason::Stale) return false;
    proposal = choose(360000, OperatingProfile::Performance, defaultProfile, RecommendationReason::InvalidContext);
    proposal.context = ContextKey{};
    if (!controller.consider(proposal, 360000, allProfileActions, false) || !controller.pending() ||
        controller.decision().reason != AutoReason::ConservativeFallback ||
        controller.validatePending(360001, ContextKey(10), defaultProfile, allProfileActions)) return false;
    return controller.decision().reason == AutoReason::Stale && !controller.pending() && !controller.counts().applied;
}

TEST_FUNCTION bool rejectedDelayedAndManualPending() {
    AutonomousController controller;
    controller.enable();
    controller.beginSession(120000, 0);
    auto proposal = choose(120000, defaultProfile, OperatingProfile::Economy);
    if (!controller.consider(proposal, 120000, allProfileActions, true) ||
        controller.decision().reason != AutoReason::Busy) return false;
    proposal = choose(180000, defaultProfile, OperatingProfile::Economy);
    if (!controller.consider(proposal, 180000, allProfileActions, false)) return false;
    controller.requestResult(false);
    if (controller.pending() || controller.decision().reason != AutoReason::RequestRejected ||
        controller.dwellRemaining(180000)) return false;
    proposal = choose(240000, defaultProfile, OperatingProfile::Economy);
    if (!controller.consider(proposal, 240000, allProfileActions, false) ||
        !controller.validatePending(254999, proposal.context, OperatingProfile::Economy, allProfileActions) ||
        controller.validatePending(255000, proposal.context, OperatingProfile::Economy, allProfileActions) ||
        controller.decision().reason != AutoReason::RequestExpired) return false;
    proposal = choose(300000, defaultProfile, OperatingProfile::Economy);
    if (!controller.consider(proposal, 300000, allProfileActions, false)) return false;
    controller.transitionApplied(300001, OperatingProfile::Performance, 300001);
    return controller.decision().reason == AutoReason::RequestRejected && !controller.counts().applied;
}

TEST_FUNCTION bool improvementUsesAdaptiveUtility() {
    AutonomousController controller;
    controller.enable();
    controller.beginSession(120000, 0);
    auto proposal = choose(120000, defaultProfile, OperatingProfile::Economy);
    proposal.estimates[profileIndex(defaultProfile)].estimatedReward = .9f;
    proposal.estimates[profileIndex(OperatingProfile::Economy)].estimatedReward = .4f;
    proposal.recommendation.decisionUtility[profileIndex(defaultProfile)] = .5f;
    proposal.recommendation.decisionUtility[profileIndex(OperatingProfile::Economy)] = .8f;
    return controller.consider(proposal, 120000, allProfileActions, false) && controller.pending() &&
        controller.decision().requested == OperatingProfile::Economy;
}

TEST_FUNCTION PerformanceEvaluation failure(uint32_t id, uint32_t end, OperatingProfile profile) {
    PerformanceEvaluation result;
    result.sequence = id;
    result.startMs = end - 60000;
    result.endMs = end;
    result.profile = profile;
    terminalOutcome(result);
    return result;
}

TEST_FUNCTION bool quarantineAndSafetyFallback() {
    AutonomousController controller;
    controller.enable();
    controller.beginSession(500000, 500000);
    auto bad = failure(1, 550000, OperatingProfile::Performance);
    const auto confirmed = bad.failure.primary;
    bad.failure.primary = observeFailure(FailureType::StorageIo, bad.endMs);
    if (controller.observeFailure(bad) || controller.restrictedProfiles(550000)) return false;
    bad.failure.primary = confirmed;
    bad.raw.sdErrors = 1;
    if (controller.observeFailure(bad)) return false;
    bad.raw.sdErrors = 0;
    if (!controller.observeFailure(bad) || controller.observeFailure(bad) ||
        !controller.needsSafetyFallback(550000, OperatingProfile::Performance)) return false;
    auto proposal = choose(550000, OperatingProfile::Performance, OperatingProfile::Economy);
    if (!controller.consider(proposal, 550000, allProfileActions, false, true) ||
        controller.decision().requested != defaultProfile || !controller.decision().safetyFallback ||
        !controller.validatePending(550010, ContextKey{}, defaultProfile, allProfileActions)) return false;
    controller.transitionApplied(550010, defaultProfile, 550010);
    if (!controller.observeFailure(failure(2, 620000, OperatingProfile::Performance)) ||
        !(controller.restrictedProfiles(800000) & profileAction(OperatingProfile::Performance)) ||
        controller.restrictedProfiles(1220000)) return false;
    if (!controller.observeFailure(failure(3, 650000, defaultProfile))) return false;
    proposal = choose(650000, OperatingProfile::Performance, OperatingProfile::Economy);
    return controller.consider(proposal, 650000, allProfileActions, false, true) &&
        controller.decision().outcome == AutoOutcome::ManualControl &&
        controller.decision().reason == AutoReason::NoSafeProfile && !controller.running();
}

TEST_FUNCTION bool overridesAndFaults() {
    LiveLearning learning;
    AutonomousController controller;
    OperatingProfiles profiles;
    const LearningMode sequence[] = { LearningMode::Manual, LearningMode::Learning, LearningMode::Shadow,
                                      LearningMode::Autonomous, LearningMode::Manual };
    for (const auto mode : sequence) {
        if (learning.mode() != mode) return false;
        learning.toggle();
    }
    learning.toggle();
    learning.toggle();
    if (learning.mode() != LearningMode::Autonomous) return false;
    profiles.restore(defaultProfile, 0);
    controller.enable();
    controller.beginSession(120000, 0);
    auto proposal = choose(120000, defaultProfile, OperatingProfile::Performance);
    if (!controller.consider(proposal, 120000, allProfileActions, false)) return false;
    controller.requestResult(profiles.request(controller.decision().requested));
    profiles.cancelPending();
    if (!controller.leave(120010, profiles.current(), AutoReason::ManualOverride) ||
        controller.pending() || profiles.applyPending(120020, true) ||
        controller.consider(proposal, 120020, allProfileActions, false)) return false;
    learning.returnToManual();
    profiles.requestNext();
    if (!profiles.applyPending(120020, true) || profiles.current() != OperatingProfile::Performance ||
        learning.mode() != LearningMode::Manual || controller.counts().overrides != 1) return false;

    controller.enable();
    controller.signalRecordingFault();
    if (!controller.faulted() || controller.consider(proposal, 120030, allProfileActions, false) ||
        !controller.leave(120030, profiles.current(), AutoReason::RecordingFault) ||
        controller.restrictedProfiles(120030) || controller.decision().actual != OperatingProfile::Performance) return false;
    controller.endSession();
    controller.beginSession(200000, 120020);
    return !controller.faulted() && !controller.running() && !controller.counts().decisions &&
        controller.dwellRemaining(200000) == 40020;
}

TEST_FUNCTION bool cancelAtModeAndWaddleBoundaries() {
    AutonomousController controller;
    controller.enable();
    controller.beginSession(120000, 0);
    auto proposal = choose(120000, defaultProfile, OperatingProfile::Economy);
    if (!controller.consider(proposal, 120000, allProfileActions, false) ||
        !controller.leave(121000, defaultProfile, AutoReason::ModeExit) ||
        controller.pending() || controller.running()) return false;
    controller.enable();
    proposal = choose(180000, defaultProfile, OperatingProfile::Economy);
    if (!controller.consider(proposal, 180000, allProfileActions, false) ||
        !controller.leave(182000, defaultProfile, AutoReason::SessionEnded)) return false;
    controller.endSession();
    return !controller.pending() && !controller.running() && controller.decision().outcome == AutoOutcome::Cancelled;
}

TEST_FUNCTION ContextInput contextFor(uint8_t scene) {
    ContextInput input;
    input.movement = MovementMode::Warwalking;
    input.radioActivity.set(static_cast<RadioActivity>(scene), 0);
    input.batteryPercent.set(55, 0);
    input.gpsFixFraction.set(.96f, 0);
    return input;
}

TEST_FUNCTION PerformanceEvaluation actualEvaluation(uint32_t id, uint32_t start, OperatingProfile active,
                                                     const ContextInput& context, float reward) {
    PerformanceEvaluation result;
    result.sequence = id;
    result.startMs = start;
    result.endMs = start + 60000;
    result.profile = active;
    result.reason = EvaluationEnd::Duration;
    result.reward.set(reward);
    result.context.movement = context.movement;
    result.context.activity = context.radioActivity;
    result.context.batteryPercent = context.batteryPercent;
    result.context.gpsFixFraction = context.gpsFixFraction;
    evaluatedIn(result.context, context);
    result.raw.gpsLiveMs = 60000;
    result.raw.gpsSentences = 60;
    result.confidence = .70f;
    result.rewardVersion = RewardConfig{}.version;
    fixedRewardComposition(result, reward);
    result.reliability = ReliabilityConstraint::Passed;
    result.fullWindow = result.comparable = result.sufficientEvidence = result.suitableForLearning = true;
    return result;
}

TEST_FUNCTION bool learnThreeEnvironments() {
    LiveLearning learning;
    learning.toggle();
    learning.toggle();
    learning.toggle();
    const auto cold = testContext(contextFor(0));
    const auto first = learning.recommendForDecision(cold, profileAction(OperatingProfile::Economy));
    if (!first.isFallback() || first.profile != OperatingProfile::Count ||
        learning.totals().accepted()) return false;

    OperatingProfiles profiles;
    profiles.restore(defaultProfile, 0);
    AutonomousController controller;
    controller.enable();
    for (uint8_t scene = 0; scene < profileCount; ++scene) {
        const uint32_t start = 120000 + uint32_t(scene) * 18000000;
        const auto context = contextFor(scene);
        const auto key = testContext(context);
        learning.beginSession(start, key, profiles.current());
        controller.beginSession(start, start - profiles.usage(start).activeMs);
        uint32_t lastStepAt = 0;
        for (uint32_t index = 0; index < 260; ++index) {
            const uint32_t now = start + index * 60000;
            const auto proposal = makeProfileRecommendation(now, now, key, profiles.current(), learning);
            if (!controller.consider(proposal, now, allProfileActions, false)) return false;
            if (controller.pending()) {
                if (lastStepAt && now - lastStepAt < 120000) return false;
                controller.requestResult(profiles.request(controller.decision().requested));
                if (profiles.applyPending(now, false) ||
                    !controller.validatePending(now, key, profiles.requested(), allProfileActions) ||
                    !profiles.applyPending(now, true)) return false;
                controller.transitionApplied(now, profiles.current(), now);
                lastStepAt = now;
            }
            const auto actual = profiles.current();
            learning.openWindow(now, key, actual);
            const float reward = profileIndex(actual) == scene ? .9f : .4f;
            auto evaluation = actualEvaluation(index + 1, now, actual, context, reward);
            if (!learning.process(evaluation) || learning.event().decision != LearningDecision::Accepted ||
                learning.process(evaluation) || !controller.linkEvaluation(now, index + 1)) return false;
        }
        const auto estimates = learning.engine().estimates(key);
        for (uint8_t i = 0; i < profileCount; ++i) {
            if (!estimates.actions[i].sufficientlyExplored ||
                estimates.actions[i].estimate.estimatedReward != (i == scene ? .9f : .4f)) return false;
        }
        learning.endSession();
        controller.endSession();
    }
    return learning.totals().accepted() == 780 && learning.engine().statistics().exploredActions == 9;
}
}

static_assert(sizeof(waddleBrain::AutonomousController) < 512, "Controller state stays bounded");

#define AUTO_TESTS(check) \
    check(safeTransitionAndDwell) \
    check(improvementValidityAndProfileMasks) \
    check(rejectedDelayedAndManualPending) \
    check(improvementUsesAdaptiveUtility) \
    check(quarantineAndSafetyFallback) \
    check(overridesAndFaults) \
    check(cancelAtModeAndWaddleBoundaries) \
    check(learnThreeEnvironments)

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define CHECK_CASE(name) static_assert(name(), #name);
AUTO_TESTS(CHECK_CASE)
#else
int main() {
#define CHECK_CASE(name) if (!name()) { fprintf(stderr, "%s failed\n", #name); return 1; }
    AUTO_TESTS(CHECK_CASE)
    puts("WaddleBrain autonomous controller tests passed.");
}
#endif
