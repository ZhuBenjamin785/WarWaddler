#include "ContextFixtures.h"
#include <assert.h>
#include <math.h>
#include <initializer_list>
#include <stdio.h>
#include <string.h>

using namespace waddleBrain;
using namespace contextFixtures;

namespace {
constexpr uint32_t windowMs = 60000;

ContextSnapshot knownContext() {
    ContextInput input;
    input.movement = MovementMode::Warwalking;
    input.radioActivity.set(RadioActivity::Moderate, 0);
    input.batteryPercent.set(70, 0);
    input.gpsFixFraction.set(.9f, 0);
    return snapshot(input);
}

struct Scenario {
    uint32_t start = 0, cycleMs = 6000, framesPerSecond = 10;
    uint32_t records = 12, drops = 0, unconfirmed = 0;
    OperatingProfile profile = OperatingProfile::Balanced;
    bool wifi = true, ble = true, gps = false, stall = false, sdFault = false;
};

PerformanceEvaluation simulate(const Scenario& scenario) {
    PerformanceEvaluator evaluator;
    const auto context = knownContext();
    evaluator.beginSession(scenario.start, scenario.profile);
    evaluator.setOpeningContext(context);
    EnvironmentState movement;
    TelemetrySnapshot telemetry;
    for (uint32_t elapsed = 0; elapsed < windowMs; elapsed += 50) {
        const auto now = scenario.start + elapsed;
        if (!scenario.stall || elapsed < 10000 || elapsed >= 10900) {
            evaluator.observeLoop(now, scenario.gps);
        }
        if (elapsed && elapsed % 1000 == 0) {
            evaluator.observeContext(now, movement, telemetry, 40000, context);
            evaluator.observeGps(now, scenario.gps ? 0 : UINT32_MAX, scenario.gps ? 0 : UINT32_MAX, scenario.gps ? 1 : 0, 0);
        }
        if (scenario.framesPerSecond && elapsed % (1000 / scenario.framesPerSecond) == 0) evaluator.observeDisplayFrame();
        if (elapsed == 5000) evaluator.observeRecords(scenario.records, scenario.drops, scenario.unconfirmed);
        if (elapsed == 7000 && scenario.sdFault) evaluator.observeSdError();
        if (!scenario.cycleMs) continue;
        const auto phase = elapsed % scenario.cycleMs;
        if (phase == 0) evaluator.startRadio(now);
        if (phase == 1500) {
            evaluator.endRadio(now, RadioSource::Wifi, scenario.wifi);
            evaluator.startRadio(now);
        }
        if (phase == 3500) evaluator.endRadio(now, RadioSource::Ble, scenario.ble);
    }
    assert(evaluator.advance(scenario.start + windowMs, &context));
    return evaluator.record();
}

void adequacyAndResources() {
    Scenario base;
    const auto normal = simulate(base);
    assert(normal.canonicalComposition() && normal.suitableForLearning && normal.efficiencyGate);
    assert(normal.raw.radioBusyMs == 35000 && normal.raw.displayFrames == 600);
    assert(normal.raw.surveyOpportunities[0] == 10 && normal.raw.surveyOpportunities[1] == 10);
    assert(normal.raw.surveyGapMs[0] == 1500 && normal.raw.surveyGapMs[1] == 3500);
    assert(fabs(normal.score(RewardPart::Efficiency).value - (1 - (0.8 * 35 / 60 + 0.2 * .5))) < .00001);
    Scenario faster = base;
    faster.cycleMs = 4000;
    const auto busy = simulate(faster);
    assert(busy.score(RewardPart::Adequacy).value == normal.score(RewardPart::Adequacy).value);
    assert(busy.reward.value < normal.reward.value);
    Scenario sparse = base;
    sparse.cycleMs = 12000;
    const auto gaps = simulate(sparse);
    assert(gaps.score(RewardPart::Adequacy).value < .8f && !gaps.efficiencyGate && gaps.reward.value < normal.reward.value);
    Scenario display = base;
    display.framesPerSecond = 20;
    assert(simulate(display).reward.value < normal.reward.value);
    for (const auto radio : {RadioSource::Wifi, RadioSource::Ble}) {
        Scenario lost = base;
        lost.wifi = radio != RadioSource::Wifi;
        lost.ble = radio != RadioSource::Ble;
        const auto oneRadio = simulate(lost);
        assert(oneRadio.raw.surveyOpportunities[unsigned(radio)] == 0);
        assert(oneRadio.score(RewardPart::Adequacy).value == 0);
        assert(oneRadio.score(RewardPart::Efficiency).valid && oneRadio.score(RewardPart::Efficiency).value == 0);
        assert(!oneRadio.efficiencyGate && oneRadio.reward.value < normal.reward.value);
    }
}

void independenceAndService() {
    Scenario base;
    const auto normal = simulate(base);
    Scenario alternative = base;
    alternative.start = UINT32_MAX - 30000;
    alternative.profile = OperatingProfile::Economy;
    alternative.records = 950;
    alternative.gps = true;
    const auto sameBehavior = simulate(alternative);
    assert(sameBehavior.reward.value == normal.reward.value && sameBehavior.raw.gpsFixMs > normal.raw.gpsFixMs);
    base.stall = alternative.stall = true;
    const auto stalledWithReceiver = simulate(alternative);
    const auto stalledAlone = simulate(base);
    assert(stalledWithReceiver.raw.gpsStallMs && !stalledAlone.raw.gpsStallMs);
    assert(stalledWithReceiver.score(RewardPart::Health).value == stalledAlone.score(RewardPart::Health).value);
    assert(stalledWithReceiver.reward.value < normal.reward.value);
}

void persistenceAndComposition() {
    Scenario none;
    none.records = none.cycleMs = 0;
    const auto idle = simulate(none);
    assert(!idle.reward.valid && !idle.score(RewardPart::Reliability).valid && !idle.score(RewardPart::Efficiency).valid);
    assert(idle.score(RewardPart::Adequacy).valid && idle.score(RewardPart::Adequacy).value == 0);
    assert(idle.rejection == EvaluationRejection::InsufficientRecords);

    Scenario failed;
    failed.records = 12;
    failed.unconfirmed = 1;
    const auto syncUnknown = simulate(failed);
    assert(syncUnknown.reliability == ReliabilityConstraint::Failed && syncUnknown.reward.valid && syncUnknown.reward.value == 0);
    failed.unconfirmed = 0;
    failed.drops = 1;
    const auto loss = simulate(failed);
    assert(loss.reliability == ReliabilityConstraint::Failed && loss.raw.dropped == 1 && !loss.efficiencyGate);
    failed.drops = 0;
    failed.sdFault = true;
    const auto hardFault = simulate(failed);
    assert(hardFault.reliability == ReliabilityConstraint::Failed && hardFault.reward.value == 0);
    assert(hardFault.rejection == EvaluationRejection::RecordingFailure);

    auto compatible = simulate(Scenario{});
    LearningEngine engine;
    --compatible.rewardVersion;
    assert(waddleBrain::LearningEngineTestAccess::submit(engine, compatible) == ExperienceResult::IncompatibleReward);
    ++compatible.rewardVersion;
    compatible.contributors &= ~(1u << unsigned(RewardPart::Health));
    assert(waddleBrain::LearningEngineTestAccess::submit(engine, compatible) == ExperienceResult::IncompatibleComposition);
    compatible.contributors = fullRewardComposition;
    compatible.effectiveWeights[0] += .01f;
    assert(waddleBrain::LearningEngineTestAccess::submit(engine, compatible) == ExperienceResult::IncompatibleComposition);
    compatible.effectiveWeights[0] = rewardWeights[0];
    assert(waddleBrain::LearningEngineTestAccess::submit(engine, compatible) == ExperienceResult::Learned && engine.statistics().experiences == 1);
}

void boundaryAndDiagnostics() {
    PerformanceEvaluator evaluator;
    evaluator.beginSession(0, OperatingProfile::Performance);
    evaluator.startRadio(59000);
    assert(evaluator.advance(60000));
    auto first = evaluator.record();
    assert(first.raw.radioBusyMs == 1000 && first.raw.surveyOpportunities[0] == 0 && first.raw.unconfirmed == 0);
    evaluator.endRadio(61000, RadioSource::Wifi, true);
    evaluator.observeRecords(10, 0);
    assert(evaluator.advance(120000));
    const auto second = evaluator.record();
    assert(second.raw.radioBusyMs == 1000 && second.raw.surveyOpportunities[0] == 1);
    assert(second.raw.surveyGapMs[0] == 51000 && second.raw.recorded == 10 && second.raw.unconfirmed == 0);
    assert(second.rejection == EvaluationRejection::MissingMeasurements);
    char row[1024];
    assert(formatEvaluationRow(row, sizeof(row), "R0123456", 0, second));
    unsigned headerCommas = 0, commas = 0;
    for (const char* p = evaluationCsvHeader; *p; ++p) if (*p == ',') ++headerCommas;
    for (const char* p = row; *p; ++p) if (*p == ',') ++commas;
    assert(commas == headerCommas && strstr(row, "missing_measurements"));

    evaluator.beginSession(0, OperatingProfile::Balanced);
    for (uint32_t now = 0; now <= 59000; now += 100) evaluator.observeLoop(now, false);
    evaluator.observeLoop(61000, true);
    assert(evaluator.advance(61000) && evaluator.record().raw.stallMs == 850 && evaluator.record().raw.gpsStallMs == 850);
    for (uint32_t now = 61100; now < 120000; now += 100) evaluator.observeLoop(now, false);
    assert(evaluator.advance(120000) && evaluator.record().raw.stallMs == 1000 && evaluator.record().raw.gpsStallMs == 1000);
}
}

int main() {
    adequacyAndResources();
    independenceAndService();
    persistenceAndComposition();
    boundaryAndDiagnostics();
    puts("Reward V2: adequacy saturation, peripheral costs, health, reliability gate, scan boundary accounting and version checks passed.");
}

