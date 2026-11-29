#include "AutonomousController.h"
#include "ContextFixtures.h"
#include "LiveLearning.h"
#include <assert.h>
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace waddleBrain;
using namespace contextFixtures;

namespace {
ContextSnapshot known(uint32_t now = 0) {
    ContextInput input;
    input.movement = MovementMode::Warwalking;
    input.radioActivity.set(RadioActivity::Moderate, now);
    input.batteryPercent.set(75, now);
    input.gpsFixFraction.set(.9f, now);
    auto value = snapshot(input);
    value.observedAtMs = now;
    return value;
}

void feed(PerformanceEvaluator& evaluator, uint32_t start, uint32_t length) {
    TelemetrySnapshot raw;
    EnvironmentState movement;
    movement.mode = MovementMode::Warwalking;
    for (uint32_t elapsed = 0; elapsed < length; elapsed += 100) {
        const auto now = start + elapsed;
        evaluator.observeLoop(now, false);
        if (elapsed % 1000 == 0) evaluator.observeContext(now, movement, raw, 40000, known(now));
        if (elapsed == 5000) evaluator.observeRecords(12, 0);
        switch (elapsed % 6000) {
            case 0: evaluator.startRadio(now); break;
            case 1500:
                evaluator.endRadio(now, RadioSource::Wifi, true);
                evaluator.startRadio(now);
                break;
            case 3500: evaluator.endRadio(now, RadioSource::Ble, true); break;
            default: break;
        }
    }
}

void classifyEvidence() {
    assert(observeFailure(FailureType::CardRemoved, 2).attribution == FailureAttribution::External);
    assert(observeFailure(FailureType::StorageIo, 3).attribution == FailureAttribution::Unknown);
    assert(observeFailure(FailureType::GpsReception, 4).attribution == FailureAttribution::Environmental);
    auto servicing = observeFailure(FailureType::GpsService, 5, 1900);
    assert(servicing.attribution == FailureAttribution::Unknown && servicing.evidence == FailureEvidence::Direct);
    assert(observeFailure(FailureType::UserStop, 6).attribution == FailureAttribution::User);
    assert(observeFailure(FailureType::InsufficientEvidence, 7).attribution == FailureAttribution::Insufficient);
    assert(!observeFailure(FailureType::RadioBuffer, 8, 100).terminalProfileFault());
    assert(isolatedFault(10, FailureType::InternalQueue).terminalProfileFault());

    ProfileWorkEvidence work;
    work.durationMs = 2500;
    work.activeIntervalMs = 65;
    work.baselineIntervalMs = 80;
    work.scheduleAgeMs = 68;
    auto suspect = observeScopedFailure(FailureType::InternalQueue, 9, 2, work);
    assert(suspect.attribution == FailureAttribution::Suspected && !suspect.terminalProfileFault());
    work.isolated = true;
    work.duringTransition = true;
    assert(!observeScopedFailure(FailureType::InternalQueue, 9, 2, work).terminalProfileFault());
    work.duringTransition = false;
    work.scheduleAgeMs = 80;
    assert(!observeScopedFailure(FailureType::ProfileDeadline, 9, 2500, work).terminalProfileFault());
}

void terminalAndSurvivorship() {
    LiveLearning live;
    assert(live.mode() == LearningMode::Manual);
    live.toggle();
    AutonomousController safety;
    const auto context = known().key();
    const auto profile = OperatingProfile::Performance;
    double completeMean = 0;
    unsigned passed = 0, failed = 0, total = 0;
    const uint32_t start = UINT32_MAX - 19000;
    for (unsigned i = 0; i < 7; ++i) {
        PerformanceEvaluator evaluator;
        const auto origin = start + i * 60000;
        evaluator.beginSession(origin, profile);
        evaluator.setOpeningContext(known(origin));
        live.beginSession(origin, context, profile);
        safety.beginSession(origin, origin);
        total += evaluator.attemptedCount();
        if (i == 2 || i == 5) {
            feed(evaluator, origin, 30000);
            const auto trigger = isolatedFault(origin + 32200);
            assert(evaluator.terminate(trigger, known(origin + 30000)));
            const auto& result = evaluator.record();
            assert(result.sequence == 1 && !evaluator.completedCount() && result.mayLearnTerminal());
            assert(!result.canonicalComposition() && result.reward.value == 0 && result.failure.primary.atMs == origin + 32200);
            assert(safety.observeFailure(result) && !safety.observeFailure(result));
            assert(safety.restrictedProfiles(origin + 32200) & profileAction(profile));
            char line[1024];
            assert(formatEvaluationRow(line, sizeof(line), "R0123456", origin, result) > 0);
            assert(strstr(line, "terminal_failure,profile_deadline,32200,confirmed_profile,isolated"));
            assert(!evaluator.terminate(trigger, known(origin + 30000)));
            ++failed;
        } else if (i == 6) {
            feed(evaluator, origin, 20000);
            evaluator.observeSdError();
            evaluator.recordFailure(observeFailure(FailureType::CardRemoved, origin + 20000), FailureSafety::StopRecording);
            assert(evaluator.cut(origin + 20000, EvaluationEnd::Interrupted, profile));
            assert(!evaluator.record().reward.valid && !safety.observeFailure(evaluator.record()));
        } else {
            feed(evaluator, origin, 60000);
            // Even an observed incident inside a completed score cannot produce a second update.
            if (i == 1) evaluator.recordFailure(isolatedFault(origin + 59100));
            const auto closing = known(origin + 60000);
            assert(evaluator.advance(origin + 60000, &closing));
            assert(evaluator.record().reward.value > .85f && evaluator.completedCount() == 1);
            assert(evaluator.record().outcome == EvaluationOutcome::CompleteReward && !safety.observeFailure(evaluator.record()));
            completeMean += evaluator.record().reward.value;
            ++passed;
        }
        assert(live.process(evaluator.record()) && !live.process(evaluator.record()));
        live.endSession();
    }
    assert(total == 7 && passed == 4 && failed == 2);
    const auto& counts = live.totals();
    assert(counts.successful == passed && counts.negative == failed && counts.rejected == 1);
    const auto estimate = live.engine().inspect(context, profile);
    assert(estimate && estimate->experiences == passed + failed && live.engine().statistics().reliabilityFailures == 2);
    assert(fabs(estimate->estimatedReward - completeMean / (passed + failed)) < .00001);
    assert(estimate->estimatedReward < completeMean / passed);
    printf("Survivorship: %u attempts, %u full scores, %u terminal negatives, 1 external exclusion; score-only %.3f, learned %.3f.\n",
           total, passed, failed, completeMean / passed, estimate->estimatedReward);
}

void conservativeHandling() {
    const auto profile = OperatingProfile::Performance;
    AutonomousController safety;
    safety.beginSession(0, 0);
    for (const auto type : {FailureType::StorageIo, FailureType::StorageIo, FailureType::StorageIo,
                            FailureType::GpsReception, FailureType::GpsService, FailureType::UserStop,
                            FailureType::ProfileTransition, FailureType::RadioBuffer}) {
        PerformanceEvaluator evaluator;
        evaluator.beginSession(0, profile);
        evaluator.setOpeningContext(known());
        const auto event = observeFailure(type, 1000, 200, type == FailureType::ProfileTransition);
        evaluator.recordFailure(event);
        assert(!evaluator.terminate(event, known()));
        assert(evaluator.cut(1000, type == FailureType::UserStop ? EvaluationEnd::SessionEnd :
            EvaluationEnd::Interrupted, profile));
        const auto& partial = evaluator.record();
        assert(!partial.reward.valid && !partial.mayLearnTerminal() && !safety.observeFailure(partial));
        assert(partial.failure.primary.type == type && !safety.restrictedProfiles(1000));
    }
    PerformanceEvaluator evaluator;
    evaluator.beginSession(0, profile);
    evaluator.observeGpsStatus(10, GpsEvidence::StaleFix, 10);
    evaluator.observeGpsStatus(20, GpsEvidence::StaleFix, 10);
    evaluator.observeGpsStatus(400, GpsEvidence::HostDelay, 250);
    evaluator.observeGpsStatus(410, GpsEvidence::HostDelay, 10);
    assert(evaluator.cut(800, EvaluationEnd::SessionEnd, profile));
    assert(evaluator.record().failure.count == 2 && evaluator.record().failure.primary.type == FailureType::GpsService);
    const auto fixes = 1u << (unsigned(FailureType::GpsReception) - 1);
    assert(evaluator.record().failure.types & fixes);

    FailureSummary summary;
    const auto repeated = observeFailure(FailureType::StorageIo, UINT32_MAX);
    for (uint32_t i = 0; i < 70000; ++i) summary.record(repeated, FailureSafety::StopRecording);
    assert(summary.count == UINT16_MAX && summary.safety == FailureSafety::StopRecording);

    // Safety restrictions apply even when the opening key was unavailable.
    evaluator.beginSession(0, profile);
    assert(evaluator.terminate(isolatedFault(4300), ContextSnapshot{} ) == false);
    ContextSnapshot unknown;
    unknown.observedAtMs = 2100;
    assert(evaluator.terminate(isolatedFault(4300), unknown));
    assert(!evaluator.record().mayLearnTerminal() && !evaluator.record().reward.valid && safety.observeFailure(evaluator.record()));
    OperatingProfiles manual;
    manual.restore(OperatingProfile::Balanced, 4300);
    assert(safety.restrictedProfiles(4300) & profileAction(profile));
    manual.requestNext(allProfileActions & ~safety.restrictedProfiles(4300));
    assert(manual.requested() == OperatingProfile::Economy);
    safety.enable();
    ShadowDecision optimistic;
    optimistic.activeAtIssue = defaultProfile;
    optimistic.context = known().key();
    optimistic.issuedAtMs = optimistic.windowStartMs = 5000;
    optimistic.validity = ShadowValidity::Current;
    optimistic.recommendation.profile = profile;
    optimistic.recommendation.reason = RecommendationReason::Exploitation;
    optimistic.estimates[profileIndex(profile)].estimatedReward = 1;
    optimistic.estimates[profileIndex(profile)].experiences = 100;
    assert(safety.consider(optimistic, 5000, allProfileActions, false));
    assert(safety.decision().outcome == AutoOutcome::Blocked && safety.decision().reason == AutoReason::Restricted);
    assert(!safety.restrictedProfiles(124300));
    safety.expireFailureHistory(604300);
    assert(!safety.restrictedProfiles(4300)); // The expired entry cannot reappear after timer rollover.
    manual.requestNext(allProfileActions);
    manual.requestNext(allProfileActions);
    assert(manual.requested() == profile);

    // A profile transition at the exact opening timestamp replaces the empty attempt.
    evaluator.beginSession(0, profile);
    assert(evaluator.attemptedCount() == 1 && !evaluator.cut(0, EvaluationEnd::ProfileChange, defaultProfile));
    assert(evaluator.attemptedCount() == 1);
    assert(evaluator.advance(60000) && evaluator.attemptedCount() == 2 && evaluator.completedCount() == 1);
}
}

int main() {
    classifyEvidence();
    terminalAndSurvivorship();
    conservativeHandling();
    puts("Stage 8C classification, attribution, terminal outcomes, uncertain incidents, chronology and manual cooldown passed.");
}

