#include "ContextFixtures.h"
#include "LiveLearning.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <limits>

using namespace waddleBrain;
using namespace contextFixtures;

namespace {
constexpr uint32_t session = 71;
constexpr auto profile = OperatingProfile::Performance;

ContextKey frozen() {
    ContextInput input;
    input.movement = MovementMode::Warwalking;
    input.radioActivity.set(RadioActivity::Moderate, 0);
    input.batteryPercent.set(70, 0);
    input.gpsFixFraction.set(.9f, 0);
    return testContext(input);
}

PerformanceEvaluation complete(uint32_t start, uint32_t id = 1) {
    PerformanceEvaluation value;
    fixedRewardComposition(value, .9f);
    value.rewardVersion = rewardSchemaVersion;
    value.sessionToken = session;
    value.sequence = id;
    value.profile = profile;
    value.startMs = start;
    value.endMs = start + rewardContract::windowMs;
    value.reason = EvaluationEnd::Duration;
    value.context.opening = value.context.closing = frozen();
    value.context.matching = 10;
    value.fullWindow = value.suitableForLearning = value.sufficientEvidence = value.comparable = true;
    value.reliability = ReliabilityConstraint::Passed;
    value.reward.set(.9f);
    return value;
}

void replay() {
    LiveLearning live;
    live.toggle();
    const uint32_t start = UINT32_MAX - 24000;
    live.beginSession(start, frozen(), profile, session);
    const LearningDecision expected[] = {LearningDecision::Accepted, LearningDecision::Incomplete,
        LearningDecision::Negative, LearningDecision::ExternalFailure, LearningDecision::Accepted};
    for (uint32_t i = 0; i < 5; ++i) {
        const auto now = start + i * rewardContract::windowMs;
        live.openWindow(now, frozen(), profile);
        auto value = complete(now, i + 1);
        if (i == 1) {
            value.fullWindow = false;
            value.reward.set(.99f);
        }
        if (i == 2) {
            value.endMs = now + 32000;
            terminalOutcome(value);
        }
        if (i == 3) {
            value.fullWindow = false;
            value.reason = EvaluationEnd::Interrupted;
            value.failure.record(observeFailure(FailureType::CardRemoved, value.endMs));
        }
        assert(live.process(value) && live.event().decision == expected[i]);
        assert(!live.process(value) && live.intakeStatus() == LearningDecision::DuplicateOutcome);
        if (i == 0) {
            auto duplicateTerminal = value;
            terminalOutcome(duplicateTerminal);
            assert(!live.process(duplicateTerminal) && live.intakeStatus() == LearningDecision::DuplicateOutcome);
            duplicateTerminal.sequence++;
            live.openWindow(now, frozen(), profile);
            assert(!live.process(duplicateTerminal) && live.intakeStatus() == LearningDecision::WrongWindow);
            duplicateTerminal.profile = defaultProfile;
            duplicateTerminal.failure.primary = isolatedFault(duplicateTerminal.endMs, FailureType::InternalQueue);
            live.openWindow(now, frozen(), defaultProfile);
            assert(!live.process(duplicateTerminal) && live.intakeStatus() == LearningDecision::WrongWindow);
        }
    }
    const auto estimate = live.engine().inspect(frozen(), profile);
    assert(estimate->experiences == 3 && live.totals().successful == 2 && live.totals().negative == 1 && live.totals().rejected == 2);
    assert(fabs(estimate->estimatedReward - .6f) < .00001f);
    printf("Integrity replay: five attempts, two complete scores at 0.900, one terminal zero, two exclusions; utility %.3f.\n",
           estimate->estimatedReward);
}

void invalidInputs() {
    const auto base = complete(100);
    auto expect = [&base](const PerformanceEvaluation& value, LearningDecision expected) {
        LiveLearning live;
        live.toggle();
        live.beginSession(base.startMs, frozen(), profile, session);
        assert(live.process(value) && live.event().decision == expected && !live.totals().accepted());
    };
    auto bad = base;
    bad.scores[3].valid = false;
    expect(bad, LearningDecision::IncompatibleComposition);
    bad.contributors &= ~8u;
    bad.effectiveWeights[0] = .4f;
    bad.effectiveWeights[1] = .35f;
    bad.effectiveWeights[2] = .25f;
    bad.effectiveWeights[3] = 0;
    expect(bad, LearningDecision::IncompatibleComposition);
    bad = base;
    --bad.rewardVersion;
    expect(bad, LearningDecision::IncompatibleReward);
    bad = base;
    ++bad.outcomeVersion;
    expect(bad, LearningDecision::IncompatibleOutcome);
    bad = base;
    ++bad.compositionId;
    expect(bad, LearningDecision::IncompatibleComposition);
    bad = base;
    ++bad.configurationId;
    expect(bad, LearningDecision::IncompatibleConfiguration);
    bad = base;
    bad.context.opening = ContextKey(base.context.opening.index, 1);
    expect(bad, LearningDecision::ContextUnavailable);
    bad = base;
    bad.failure.record(observeFailure(FailureType::CardRemoved, bad.endMs));
    expect(bad, LearningDecision::ExternalFailure);
    bad = base;
    bad.profile = defaultProfile;
    expect(bad, LearningDecision::ProfileMismatch);
    const float invalid[] = {1.01f, -.1f, .80f, std::numeric_limits<float>::quiet_NaN(),
                             std::numeric_limits<float>::infinity()};
    for (const float value : invalid) {
        bad = base;
        bad.reward.set(value);
        expect(bad, LearningDecision::InvalidReward);
    }
    bad = base;
    terminalOutcome(bad);
    bad.scores[0].set(0);
    expect(bad, LearningDecision::IncompatibleComposition);
    terminalOutcome(bad);
    bad.failure.primary.duringTransition = true;
    expect(bad, LearningDecision::UnconfirmedFailure);
    terminalOutcome(bad);
    bad.failure.primary.detail = 80;
    expect(bad, LearningDecision::UnconfirmedFailure);
    terminalOutcome(bad);
    bad.failure.primary.attribution = FailureAttribution::Suspected;
    expect(bad, LearningDecision::UnconfirmedFailure);

    assert(rewardContract::configurationId == 3821574711u && rewardContract::compositionId == 1313270797u);
    assert(RewardConfig{}.compatibilityId() == rewardContract::configurationId);
    RewardConfig changed;
    changed.windowMs += 1000;
    assert(changed.compatibilityId() == 0);
    PerformanceEvaluator evaluator(changed);
    evaluator.beginSession(100, profile, session);
    assert(evaluator.advance(61100) && evaluator.record().configurationId == 0);
}

void bindingAndModes() {
    const auto baseline = complete(100);
    for (unsigned mode = 0; mode < 4; ++mode) {
        LiveLearning live;
        for (unsigned i = 0; i < mode; ++i) live.toggle();
        live.beginSession(100, frozen(), profile, session);
        auto wrong = baseline;
        wrong.sessionToken++;
        assert(!live.process(wrong) && live.intakeStatus() == LearningDecision::WrongWindow);
        wrong = baseline;
        wrong.sequence = 2;
        assert(!live.process(wrong) && live.intakeStatus() == LearningDecision::WrongWindow);
        wrong.sequence = 0;
        assert(!live.process(wrong) && live.intakeStatus() == LearningDecision::CounterSaturated);
        assert(live.process(baseline) == (mode != 0));
        assert(live.totals().successful == (mode != 0 ? 1u : 0u));
        live.endSession();
        live.beginSession(100, frozen(), profile, session + 1);
        assert(!live.process(baseline) && live.intakeStatus() == LearningDecision::WrongWindow);
        auto fresh = baseline;
        ++fresh.sessionToken;
        terminalOutcome(fresh);
        assert(live.process(fresh) == (mode != 0));
        assert(live.sessionCounts().negative == (mode != 0 ? 1u : 0u));
    }
    LearningEntry capped;
    capped.experiences = UINT32_MAX;
    capped.estimatedReward = .4f;
    assert(!capped.update(.8f) && capped.experiences == UINT32_MAX && capped.estimatedReward == .4f);
}
}

int main() {
    replay();
    invalidInputs();
    bindingAndModes();
    puts("Stage 8D compatibility, canonical outcomes, modes, binding, rollover and saturation passed.");
}

