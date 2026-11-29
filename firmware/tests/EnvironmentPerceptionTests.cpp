#include "EnvironmentContext.h"
#include "PerformanceEvaluator.h"
#include "LiveLearning.h"
#include <stdio.h>
#include <initializer_list>

namespace {
using namespace waddleBrain;

void movement(EnvironmentalPerception& model, uint32_t now, MovementMode mode = MovementMode::Resting) {
    EnvironmentState state;
    state.mode = mode;
    state.gpsValid = mode != MovementMode::Unknown;
    state.latestReliableMs = now;
    model.observeMovement(state);
}

void pair(EnvironmentalPerception& model, uint32_t now, uint16_t wifi, uint16_t ble) {
    movement(model, now);
    model.beginRound();
    model.observeScan(RadioSource::Wifi, wifi, 1500, false);
    model.observeScan(RadioSource::Ble, ble, 2000, false);
    model.finishRound(now);
}

ContextSnapshot simulate(OperatingProfile profile, uint16_t wifi, uint16_t ble, uint32_t start = 0) {
    EnvironmentalPerception model;
    OperatingProfiles scheduler;
    scheduler.restore(profile, start);
    // Retain real profile-specific pauses around identical simulated Wi-Fi and BLE exposures.
    const uint32_t duration = 3500 + scheduler.configuration().scanRestMs;
    for (uint32_t elapsed = 0; elapsed <= 60000; elapsed += 50) {
        const uint32_t now = start + elapsed;
        movement(model, now);
        model.observeGps(now, 0, 0, false);
        if (elapsed % 5000 == 0) model.observeBattery(now, 65);
        if (elapsed % duration == 0) pair(model, now, wifi, ble);
    }
    return model.snapshot(start + 60000);
}

bool comparableEnvironments() {
    for (uint8_t band = 0; band < 3; ++band) {
        const uint16_t wifi[] = {4, 20, 40};
        const uint16_t ble[] = {2, 12, 24};
        const uint16_t expected[] = {22, 120, 240};
        const auto economy = simulate(OperatingProfile::Economy, wifi[band], ble[band]);
        const auto balanced = simulate(OperatingProfile::Balanced, wifi[band], ble[band]);
        const auto performance = simulate(OperatingProfile::Performance, wifi[band], ble[band], UINT32_MAX - 35000);
        if (!economy.key().valid() || economy.key().index != balanced.key().index ||
            balanced.key().index != performance.key().index || unsigned(economy.radio.value) != band ||
            economy.radioIndex != expected[band] || balanced.radioIndex != economy.radioIndex ||
            performance.radioIndex != economy.radioIndex || performance.gpsSamples != 20) return false;
    }
    return true;
}

bool incompleteRadioAndFreshness() {
    EnvironmentalPerception model;
    const auto absent = model.snapshot(0);
    if (absent.key().valid() || absent.radio.evidence != Evidence::Insufficient) return false;
    movement(model, 1000);
    model.beginRound();
    model.observeScan(RadioSource::Wifi, 0, 1500, false);
    model.finishRound(1000);
    if (model.snapshot(1000).radio.evidence != Evidence::Incomplete) return false;
    model.beginRound();
    model.observeScan(RadioSource::Wifi, 0, 4000, false);
    model.observeScan(RadioSource::Ble, 0, 2000, false);
    model.finishRound(2000);
    if (model.snapshot(2000).radio.evidence != Evidence::Duration) return false;
    model.beginRound();
    model.observeScan(RadioSource::Wifi, 0, 1500, false);
    model.observeScan(RadioSource::Ble, 0, 2000, true);
    model.finishRound(3000);
    if (model.snapshot(3000).radio.evidence != Evidence::Truncated) return false;
    pair(model, 4000, 0, 0);
    pair(model, 12000, 0, 0);
    if (model.snapshot(12000).radio.valid()) return false;
    pair(model, 20000, 0, 0);
    model.observeBattery(20000, 65);
    return model.snapshot(20000).radio.valid() && model.snapshot(20000).radio.value == RadioActivity::Low &&
        model.snapshot(40000).radio.evidence == Evidence::Stale &&
        model.snapshot(40000).battery.evidence == Evidence::Stale &&
        model.snapshot(40000).movement.evidence == Evidence::Stale;
}

bool gpsLossAndRecovery() {
    EnvironmentalPerception model;
    for (uint32_t now = 0; now <= 5000; now += 1000) {
        model.observeGps(now, 70, UINT32_MAX, false);
        const auto state = model.snapshot(now);
        if (state.gpsState != GpsEvidence::Searching || state.gps.valid() != (now == 5000)) return false;
    }
    if (model.snapshot(5000).gps.value != Band::Low) return false;
    model.observeGps(6000, 10, 5001, false);
    if (model.snapshot(6000).gpsState != GpsEvidence::StaleFix) return false;
    model.observeGps(7000, 10, 10, true);
    if (model.snapshot(7000).gps.evidence != Evidence::HostDelay || model.snapshot(7000).gpsFixes != 0) return false;
    model.observeGps(11000, 10, 10, false);
    if (model.snapshot(11000).gps.evidence != Evidence::HostDelay) return false;
    model.observeGps(12000, 10, 10, false);
    if (model.snapshot(12000).gpsFixes != 1) return false;
    model.observeGps(13000, UINT32_MAX, 10, false);
    if (model.snapshot(13000).gpsState != GpsEvidence::NoReceiverData || model.snapshot(13000).gps.valid()) return false;
    for (uint32_t now = 33000; now <= 38000; now += 1000) model.observeGps(now, 0, 0, false);
    const auto recovered = model.snapshot(38000);
    return recovered.gps.valid() && recovered.gps.value == Band::High &&
        recovered.gpsSamples == 6 && recovered.gpsFixes == 6 && recovered.gpsState == GpsEvidence::FreshFix;
}

bool hysteresisAndMotion() {
    EnvironmentalPerception model;
    pair(model, 0, 15, 0);
    pair(model, 8000, 15, 0);
    pair(model, 16000, 15, 0);
    pair(model, 24000, 21, 0);
    pair(model, 32000, 21, 0);
    if (model.snapshot(32000).radio.value != RadioActivity::Low) return false;
    pair(model, 40000, 25, 0);
    pair(model, 48000, 25, 0);
    if (model.snapshot(48000).radio.value != RadioActivity::Moderate) return false;
    model.observeBattery(48000, 24);
    model.observeBattery(53000, 26);
    if (model.snapshot(53000).battery.value != Band::Low) return false;
    model.observeBattery(58000, 27);
    if (model.snapshot(58000).battery.value != Band::Moderate) return false;
    model.beginRound();
    model.observeScan(RadioSource::Wifi, 20, 1500, false);
    movement(model, 58000, MovementMode::Warwalking);
    model.observeScan(RadioSource::Ble, 12, 2000, false);
    model.finishRound(58000);
    auto state = model.snapshot(58000);
    if (state.movement.value != MovementMode::Warwalking || state.radio.evidence != Evidence::Motion ||
        state.radioPairs != 0) return false;
    movement(model, 58500, MovementMode::Wardriving);
    state = model.snapshot(58500);
    return state.movement.value == MovementMode::Wardriving && state.movement.valid() && !state.key().valid();
}

bool frozenDecisionAndBoundary() {
    const auto before = simulate(OperatingProfile::Balanced, 20, 12);
    const auto different = simulate(OperatingProfile::Economy, 4, 2);
    for (const bool changedAtBoundary : {false, true}) {
        PerformanceEvaluator evaluator;
        LiveLearning live;
        live.toggle();
        live.beginSession(0, before.key(), OperatingProfile::Economy);
        evaluator.beginSession(0, OperatingProfile::Economy);
        evaluator.setOpeningContext(before);
        TelemetrySnapshot raw;
        raw.activity.set(RadioActivity::High, 0);
        raw.batteryPercent.set(10, 0);
        EnvironmentState motion;
        motion.mode = MovementMode::Resting;
        for (uint32_t now = 100; now < 60000; now += 100) {
            evaluator.observeLoop(now, false);
            if (now % 1000 == 0) {
                evaluator.observeGps(now, UINT32_MAX, UINT32_MAX, 0, 0);
                evaluator.observeContext(now, motion, raw, 40000, before);
            }
            if (now % 5000 == 0) {
                evaluator.observeRecords(12, 0);
                evaluator.observeScanCycle(3500);
                evaluator.observeResultWork(30000);
                evaluator.observeSdSync(25000);
            }
        }
        if (!evaluator.advance(60000, changedAtBoundary ? &different : &before)) return false;
        const auto& outcome = evaluator.record();
        if (outcome.context.stable() == changedAtBoundary || !live.process(outcome)) return false;
        const auto accepted = live.engine().inspect(before.key(), OperatingProfile::Economy)->experiences;
        if (accepted != (changedAtBoundary ? 0u : 1u) ||
            live.engine().inspect(different.key(), OperatingProfile::Economy)->experiences != 0u ||
            live.engine().inspect(ContextKey(before.key().index, 1), OperatingProfile::Economy)) return false;
    }
    return true;
}
}

int main() {
    struct Case { const char* name; bool (*run)(); };
    const Case cases[] = {
        {"matched environments across real profile pauses, three activity bands and rollover", comparableEnvironments},
        {"incomplete, failed, truncated, mistimed and stale radio evidence", incompleteRadioAndFreshness},
        {"GNSS search, stale fix, host backlog, no data and recovery", gpsLossAndRecovery},
        {"radio and battery hysteresis, immediate known movement transitions", hysteresisAndMotion},
        {"pre-action context survives raw metric changes, closing drift prevents learning", frozenDecisionAndBoundary},
    };
    for (const auto& test : cases) {
        if (!test.run()) { fprintf(stderr, "FAIL: %s\n", test.name); return 1; }
        printf("PASS: %s\n", test.name);
    }
}

