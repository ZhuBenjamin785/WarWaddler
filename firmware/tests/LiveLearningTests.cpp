#include "LiveLearning.h"

#include <stdio.h>

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define TEST_FUNCTION constexpr
#else
#define TEST_FUNCTION
#endif

namespace {
using namespace waddleBrain;

TEST_FUNCTION ContextInput walking() {
    ContextInput input;
    input.movement = MovementMode::Warwalking;
    input.radioActivity.set(RadioActivity::Moderate, 0);
    input.batteryPercent.set(70, 0);
    input.gpsFixFraction.set(.95f, 0);
    return input;
}

TEST_FUNCTION PerformanceEvaluation result(uint32_t id, uint32_t start, OperatingProfile profile = defaultProfile) {
    PerformanceEvaluation evaluation;
    const auto input = walking();
    evaluation.sequence = id;
    evaluation.startMs = start;
    evaluation.endMs = start + 60000;
    evaluation.profile = profile;
    evaluation.reason = EvaluationEnd::Duration;
    evaluation.rewardVersion = RewardConfig{}.version;
    evaluation.context.movement = input.movement;
    evaluation.context.activity = input.radioActivity;
    evaluation.context.batteryPercent = input.batteryPercent;
    evaluation.context.gpsFixFraction = input.gpsFixFraction;
    evaluation.raw.gpsSentences = 60;
    evaluation.raw.gpsLiveMs = 60000;
    evaluation.fullWindow = evaluation.sufficientEvidence = evaluation.comparable = evaluation.suitableForLearning = true;
    evaluation.confidence = .70f;
    evaluation.reliability = ReliabilityConstraint::Passed;
    evaluation.reward.set(.80f);
    return evaluation;
}

TEST_FUNCTION void sample(LiveLearning& live, ContextKey key, int times = 12) {
    for (int i = 0; i < times; ++i) live.observeContext(key);
}

TEST_FUNCTION bool manualAndModeChanges() {
    LiveLearning live;
    const auto key = live.engine().classify(walking());
    live.beginSession(0, key);
    if (live.mode() != LearningMode::Manual || live.process(result(1, 0)) || live.totals().rejected)
        return false;

    live.openWindow(60000, key);
    live.toggle();
    sample(live, key);
    if (!live.process(result(2, 60000)) || live.event().decision != LearningDecision::ModeChanged)
        return false;

    live.openWindow(120000, key);
    sample(live, key);
    live.toggle();
    live.toggle();
    live.toggle();
    live.toggle();
    if (!live.process(result(3, 120000)) || live.event().decision != LearningDecision::ModeChanged ||
        live.totals().accepted() || live.totals().rejected != 2) return false;

    live.openWindow(180000, key);
    sample(live, key);
    return live.process(result(4, 180000, OperatingProfile::Economy)) &&
        live.event().decision == LearningDecision::Accepted && live.totals().accepted() == 1;
}

TEST_FUNCTION bool capturedContextAndSampling() {
    LiveLearning live;
    live.toggle();
    const auto key = live.engine().classify(walking());
    live.beginSession(0, ContextKey{});
    sample(live, key);
    if (!live.process(result(1, 0)) || live.event().decision != LearningDecision::ContextUnavailable) return false;

    live.openWindow(60000, key);
    sample(live, key);
    auto changed = result(2, 60000);
    changed.context.batteryPercent.value = 59;
    if (!live.process(changed) || live.event().decision != LearningDecision::ContextChanged ||
        live.event().startContext.index != key.index || live.event().evaluatedContext.index == key.index) return false;

    live.openWindow(120000, key);
    sample(live, key, 9);
    sample(live, live.engine().classifyEvaluation(changed), 3);
    if (!live.process(result(3, 120000)) || live.event().decision != LearningDecision::ContextChanged) return false;

    live.openWindow(180000, key);
    sample(live, key, 9);
    sample(live, ContextKey{}, 3);
    if (!live.process(result(4, 180000)) || live.event().decision != LearningDecision::ContextUnavailable)
        return false;

    live.openWindow(240000, key);
    sample(live, key, 2);
    if (!live.process(result(5, 240000)) || live.event().decision != LearningDecision::InsufficientEvidence)
        return false;

    live.openWindow(300000, key);
    sample(live, key);
    auto mixed = result(6, 300000);
    mixed.context.changes = 4;
    return live.process(mixed) && live.event().decision == LearningDecision::ContextChanged &&
        !live.totals().accepted() && !live.engine().statistics().exploredActions;
}

TEST_FUNCTION bool versionConfidenceAndPartialWindows() {
    LiveLearning live;
    live.toggle();
    const auto key = live.engine().classify(walking());
    live.beginSession(100, key);
    sample(live, key);
    auto old = result(1, 100);
    ++old.rewardVersion;
    if (!live.process(old) || live.event().decision != LearningDecision::IncompatibleReward) return false;

    live.openWindow(60100, key);
    sample(live, key);
    auto uncertain = result(2, 60100);
    uncertain.confidence = .59f;
    if (!live.process(uncertain) || live.event().decision != LearningDecision::InsufficientEvidence) return false;

    live.openWindow(120100, key);
    sample(live, key);
    auto cut = result(3, 120100);
    cut.fullWindow = false;
    cut.endMs = 140100;
    cut.reason = EvaluationEnd::ProfileChange;
    if (!live.process(cut) || live.event().decision != LearningDecision::Incomplete) return false;

    live.openWindow(140100, key);
    sample(live, key);
    auto ended = result(4, 140100, OperatingProfile::Performance);
    ended.endMs = 150100;
    ended.reason = EvaluationEnd::SessionEnd;
    ended.fullWindow = false;
    if (!live.process(ended) || live.event().decision != LearningDecision::Incomplete ||
        live.event().profile != OperatingProfile::Performance || live.totals().rejected != 4) return false;
    live.endSession();
    return !live.process(result(5, 150100)) && !live.latestAccepted().valid && !live.totals().accepted();
}

TEST_FUNCTION bool failuresRequireAttribution() {
    LiveLearning live;
    live.toggle();
    const auto key = live.engine().classify(walking());
    live.beginSession(0, key);
    sample(live, key);
    auto bad = result(1, 0, OperatingProfile::Performance);
    bad.reliability = ReliabilityConstraint::Failed;
    bad.suitableForLearning = false;
    bad.raw.sdErrors = 1;
    bad.reward.set(0);
    if (!live.process(bad) || live.event().decision != LearningDecision::UnconfirmedFailure ||
        live.totals().accepted()) return false;

    live.openWindow(60000, key);
    sample(live, key);
    auto good = result(2, 60000, OperatingProfile::Performance);
    if (!live.process(good)) return false;

    live.openWindow(120000, key);
    sample(live, key);
    bad.sequence = 3;
    bad.startMs = 120000;
    bad.endMs = 180000;
    if (!live.process(bad, FailureAttribution::ConfirmedForProfile)) return false;
    const auto* estimate = live.engine().inspect(key, OperatingProfile::Performance);
    return live.event().decision == LearningDecision::Negative && live.totals().negative == 1 &&
        live.totals().successful == 1 && live.totals().rejected == 1 && estimate->experiences == 2 &&
        estimate->estimatedReward == .40f && live.latestAccepted().valid && live.latestAccepted().value == 0;
}

TEST_FUNCTION bool processOnceAndKeepRamBetweenSessions() {
    LiveLearning live;
    live.toggle();
    const auto key = live.engine().classify(walking());
    live.beginSession(100, key);
    sample(live, key);
    auto first = result(1, 100, OperatingProfile::Economy);
    if (live.process(result(1, 99)) || !live.process(first) || live.process(first)) return false;
    live.openWindow(60100, key);
    sample(live, key);
    if (live.process(result(1, 60100)) ||
        !live.process(result(2, 60100, OperatingProfile::Balanced)) || live.sessionCounts().successful != 2)
        return false;
    live.endSession();
    live.beginSession(200000, key);
    if (live.sessionCounts().accepted() || live.sessionCounts().rejected ||
        live.totals().accepted() != 2 || live.mode() != LearningMode::Learning ||
        live.engine().inspect(key, OperatingProfile::Economy)->experiences != 1 || !live.latestAccepted().valid ||
        live.latestAcceptedContext().index != key.index)
        return false;
    sample(live, key);
    if (!live.process(result(1, 200000, OperatingProfile::Performance)) || live.totals().accepted() != 3 ||
        live.sessionCounts().accepted() != 1) return false;
    LiveLearning restarted;
    return restarted.mode() == LearningMode::Manual && restarted.engine().statistics().experiences == 0;
}

TEST_FUNCTION bool snapshotsRequireFreshMeasurements() {
    LiveLearning live;
    EnvironmentState movement;
    movement.mode = MovementMode::Warwalking;
    movement.gpsValid = true;
    TelemetrySnapshot snapshot;
    constexpr uint32_t measured = UINT32_MAX - 200;
    snapshot.activity.set(RadioActivity::Moderate, measured);
    snapshot.batteryPercent.set(70, measured);
    snapshot.gpsCoveragePercent.set(95, measured);
    const auto key = live.engine().classify(walking());
    if (live.engine().classify(makeLiveContext(299, movement, snapshot, true)).index != key.index ||
        live.engine().classify(makeLiveContext(2500, movement, snapshot, true)).valid() ||
        live.engine().classify(makeLiveContext(299, movement, snapshot, false)).valid()) return false;
    movement.gpsValid = false;
    return !live.engine().classify(makeLiveContext(299, movement, snapshot, true)).valid();
}

TEST_FUNCTION bool connectRealEvaluator() {
    PerformanceEvaluator evaluator;
    LiveLearning live;
    live.toggle();
    const auto key = live.engine().classify(walking());
    live.beginSession(0, key);
    evaluator.beginSession(0, OperatingProfile::Economy);
    TelemetrySnapshot snapshot;
    snapshot.activity.set(RadioActivity::Moderate, 0);
    snapshot.batteryPercent.set(70, 0);
    EnvironmentState motion;
    motion.mode = MovementMode::Warwalking;
    motion.gpsValid = true;
    motion.speedMph = 3;
    for (uint32_t time = 20; time < 60000; time += 20) {
        evaluator.observeLoop(time, true);
        if (time % 1000 == 0) {
            evaluator.observeGps(time, 0, 0, 1, 0);
            evaluator.observeContext(time, motion, snapshot, 40000);
            live.observeContext(key);
        }
        if (time % 4000 == 0) {
            evaluator.observeRecords(12, 0);
            evaluator.observeScanCycle(3500);
            evaluator.observeResultWork(30000);
            evaluator.observeSdSync(25000);
        }
    }
    if (!evaluator.advance(60000) || evaluator.record().sequence != 1 || evaluator.windowStartMs() != 60000 ||
        !live.process(evaluator.record()) || !live.latestAccepted().valid ||
        live.latestAccepted().value != evaluator.record().reward.value) return false;
    live.openWindow(60000, key);
    if (!evaluator.cut(73000, EvaluationEnd::ProfileChange, OperatingProfile::Balanced) ||
        evaluator.record().sequence != 2 || !live.process(evaluator.record()) ||
        live.event().decision != LearningDecision::Incomplete || live.event().profile != OperatingProfile::Economy)
        return false;
    live.openWindow(evaluator.windowStartMs(), key);
    return evaluator.windowStartMs() == 73000 && live.totals().successful == 1 && live.totals().rejected == 1;
}
}

static_assert(sizeof(waddleBrain::LiveLearning) < 3000, "Stage 5B uses fixed-size state");

#define LIVE_TESTS(check) \
    check(manualAndModeChanges) \
    check(capturedContextAndSampling) \
    check(versionConfidenceAndPartialWindows) \
    check(failuresRequireAttribution) \
    check(processOnceAndKeepRamBetweenSessions) \
    check(snapshotsRequireFreshMeasurements) \
    check(connectRealEvaluator)

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define CHECK_CASE(name) static_assert(name(), #name);
LIVE_TESTS(CHECK_CASE)
#else
int main() {
#define CHECK_CASE(name) if (!name()) { fprintf(stderr, "%s failed\n", #name); return 1; }
    LIVE_TESTS(CHECK_CASE)
    puts("WaddleBrain live learning tests passed.");
}
#endif
