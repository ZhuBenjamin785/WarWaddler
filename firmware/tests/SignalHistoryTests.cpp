#include "ContextFixtures.h"
#include "LearningEngine.h"
#include "SignalHistory.h"
#include <assert.h>
#include <stdio.h>

using namespace waddleBrain;

namespace {
static_assert(sizeof(SignalHistory) <= 22600, "Signal index must stay within its fixed RAM budget");
SignalHistory history;

void distinct(size_t count) {
    history.clear();
    size_t exact = 0, rows = 0;
    for (size_t i = 0; i < count; ++i) {
        // Distinct, reproducible identifiers, including zero.
        const uint64_t id = i * UINT64_C(0x9e3779b97f4a7c15);
        const auto result = history.observe(id, {}, 1);
        assert(result == (i < 1024 ? SignalHistory::FirstSeen : SignalHistory::Unindexed));
        exact += result == SignalHistory::FirstSeen;
        rows += result != SignalHistory::Duplicate;
        assert(history.observe(id, {}, 1) == SignalHistory::Duplicate);
    }
    assert(exact == (count < 1024 ? count : 1024));
    assert(rows == count);
    for (uint64_t id = 0; id < exact; ++id)
        assert(history.observe(id * UINT64_C(0x9e3779b97f4a7c15), {}, 1) == SignalHistory::Duplicate);
}

void movementAndEviction() {
    history.clear();
    for (uint64_t id = 0; id < 1024; ++id)
        assert(history.observe(id, {}, 1) == SignalHistory::FirstSeen);
    assert(history.observe(1024, {}, 1) == SignalHistory::Unindexed);
    SignalHistory::Place a, near, far;
    a.set(0, 179.9999); near.set(0, -179.99995); far.set(0, -179.9996);
    assert(history.observe(0, a, 1) == SignalHistory::Moved);
    assert(history.observe(1024, a, 1) == SignalHistory::Unindexed);
    assert(history.observe(0, near, 1) == SignalHistory::Duplicate);
    assert(history.observe(1024, near, 1) == SignalHistory::Duplicate);
    assert(history.observe(0, far, 1) == SignalHistory::Moved);
    assert(history.observe(1024, far, 1) == SignalHistory::Unindexed);
    assert(history.observe(0, {}, 1) == SignalHistory::Duplicate);
    assert(history.observe(1024, {}, 1) == SignalHistory::Duplicate);

    for (uint64_t id = 1025; id < 4000; ++id)
        assert(history.observe(id, {}, 1) == SignalHistory::Unindexed);
    unsigned loggedAgain = 0;
    for (uint64_t id = 1025; id < 4000; ++id) {
        const auto result = history.observe(id, {}, 1);
        assert(result == SignalHistory::Duplicate || result == SignalHistory::Unindexed);
        loggedAgain += result == SignalHistory::Unindexed;
    }
    assert(loggedAgain && history.observe(0, far, 1) == SignalHistory::Duplicate);
    history.clear();
    assert(history.observe(0, far, 1) == SignalHistory::FirstSeen);
    assert(history.observe(1, far, 1) == SignalHistory::FirstSeen);
    assert(history.observe(1024, far, 1) == SignalHistory::FirstSeen);
}

void window(PerformanceEvaluator& performance, const ContextSnapshot& snapshot, uint32_t start, bool limit) {
    performance.setOpeningContext(snapshot);
    EnvironmentState movement;
    TelemetrySnapshot telemetry;
    for (uint32_t elapsed = 0; elapsed < 60000; elapsed += 50) {
        const uint32_t now = start + elapsed;
        performance.observeLoop(now, false);
        if (elapsed && elapsed % 1000 == 0) performance.observeContext(now, movement, telemetry, 40000, snapshot);
        if (elapsed == 5000) performance.observeRecords(100, 0);
        if (limit && elapsed == 59500)
            performance.recordFailure(observeFailure(FailureType::IndexCapacity, now, 1));
        const uint32_t phase = elapsed % 6000;
        if (!phase) performance.startRadio(now);
        if (phase == 1500) { performance.endRadio(now, RadioSource::Wifi, true); performance.startRadio(now); }
        if (phase == 3500) performance.endRadio(now, RadioSource::Ble, true);
    }
    assert(performance.advance(start + 60000, &snapshot));
}

void learningIntegrity() {
    contextFixtures::ContextInput input;
    input.movement = MovementMode::Wardriving;
    input.radioActivity.set(RadioActivity::Moderate, 0);
    input.batteryPercent.set(70, 0);
    input.gpsFixFraction.set(1, 0);
    const auto context = contextFixtures::snapshot(input);
    constexpr auto profile = OperatingProfile::Balanced;
    const uint32_t start = UINT32_MAX - 130000u;
    PerformanceEvaluator performance;
    LearningEngine engine;
    performance.beginSession(start, profile);
    window(performance, context, start, false);
    const auto clean = performance.record();
    assert(clean.suitableForLearning && LearningEngineTestAccess::submit(engine, clean) == ExperienceResult::Learned);

    window(performance, context, start + 60000, true);
    for (unsigned i = 0; i < 5; ++i) {
        const auto& degraded = performance.record();
        assert(degraded.fullWindow && degraded.failure.contains(FailureType::IndexCapacity));
        assert(degraded.raw.recorded == 100 && degraded.raw.dropped == 0 &&
            degraded.rejection == EvaluationRejection::IndexCapacity &&
            degraded.outcome == EvaluationOutcome::Unscored && !degraded.reward.valid && !degraded.suitableForLearning);
        assert(LearningEngineTestAccess::submit(engine, degraded) == ExperienceResult::Inconclusive);
        if (i < 4) window(performance, context, start + (i + 2) * 60000, false);
    }
    // An otherwise valid reward cannot bypass the engine guard, even when another incident has priority.
    auto misleading = clean;
    misleading.failure.record(observeFailure(FailureType::IndexCapacity, start, 1));
    misleading.failure.record(observeFailure(FailureType::StorageIo, start));
    assert(misleading.failure.primary.type == FailureType::StorageIo);
    assert(LearningEngineTestAccess::submit(engine, misleading) == ExperienceResult::Inconclusive);
    assert(engine.inspect(context.key(), profile)->experiences == 1);

    const uint32_t next = start + 360000;
    performance.beginSession(next, profile);
    window(performance, context, next, false);
    assert(LearningEngineTestAccess::submit(engine, performance.record()) == ExperienceResult::Learned);
    assert(engine.inspect(context.key(), profile)->experiences == 2);
}

void telemetryQuality() {
    EnvironmentalTelemetry telemetry(5000);
    const Measurement<uint32_t> satellites;
    const Measurement<float> hdop;
    RadioScanStats scan;
    scan.add(-70);
    telemetry.beginSession(0);
    telemetry.observeRadioScan(1000, RadioSource::Wifi, scan);
    telemetry.observeDiscoveries(1000, 1);
    telemetry.updateSnapshot(1000, satellites, hdop);
    assert(telemetry.snapshot().recentUnique.valid && telemetry.snapshot().activity.valid);
    telemetry.limitUniqueCounts();
    telemetry.observeRadioScan(2000, RadioSource::Ble, scan);
    telemetry.updateSnapshot(2000, satellites, hdop);
    assert(!telemetry.snapshot().recentUnique.valid && telemetry.snapshot().activity.valid);
    assert(telemetry.snapshot().droppedObservations.value == 0);
    telemetry.beginSession(3000);
    telemetry.observeRadioScan(3200, RadioSource::Wifi, scan);
    telemetry.updateSnapshot(3200, satellites, hdop);
    assert(telemetry.snapshot().recentUnique.valid);
}
}

int main() {
    const size_t cases[] = {1023, 1024, 1025, 10000, 100000};
    for (auto count : cases) distinct(count);
    movementAndEviction();
    learningIntegrity();
    telemetryQuality();
    printf("Signal index passed 1,023 to 100,000 IDs, repeats, movement, eviction, resets and learning isolation at %u bytes.\n",
        unsigned(sizeof(SignalHistory)));
}
