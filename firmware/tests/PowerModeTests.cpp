#include "PowerMode.h"
#include "DeviceSettings.h"
#include "AutonomousController.h"
#include "ContextFixtures.h"
#include "RouteTrack.h"
#include "SurveyClock.h"
#include "WaddleMood.h"
#include "WaddleLifeStore.h"
#include "esp_timer.h"
#include "TinyGPSPlus.h"
#include "Preferences.h"
#include <assert.h>
#include <stdio.h>

namespace {
using namespace devicePower;
using namespace waddleBrain;
using namespace waddleLife;

devicePower::Preferences idle(uint8_t timeout = defaultTimeout) {
    auto value = devicePower::Preferences::decode(uint8_t(timeoutCount + timeout));
    return value;
}

void switches() {
    Controller power;
    power.begin(0, deviceSettings::loadPower());
    assert(power.preferences().mode == Mode::Active && power.preferences().timeout == defaultTimeout);
    assert(power.poll(300001, false, false, false).forward && power.screenAwake());
    assert(deviceSettings::savePower(idle()));
    Controller reboot;
    reboot.begin(0, deviceSettings::loadPower());
    assert(reboot.preferences().mode == Mode::Idle && reboot.screenAwake());
    assert(!reboot.poll(29999, false, false, false).sleep);
    assert(reboot.poll(30000, false, false, false).sleep && !reboot.screenAwake());
    // Held keys of any physical type must not get forwarded after waking.
    auto input = reboot.poll(31000, true, false, false);
    assert(input.wake && !input.forward && reboot.screenAwake());
    assert(!reboot.poll(31500, true, false, false).forward);
    assert(!reboot.poll(31600, false, false, false).forward);
    assert(reboot.poll(31700, true, false, true).forward);
    for (uint8_t i = 0; i < timeoutCount; ++i) {
        Controller option;
        option.begin(UINT32_MAX - 1000, idle(i));
        if (timeouts[i]) {
            assert(!option.poll(UINT32_MAX - 1000 + timeouts[i] - 1, false, false, true).sleep);
            assert(option.poll(UINT32_MAX - 1000 + timeouts[i], false, false, true).sleep);
            assert(option.poll(UINT32_MAX - 1000 + timeouts[i] + 1, false, true, false).wake);
        } else assert(!option.poll(1000000, false, false, false).sleep);
    }
    for (const bool surveying : {false, true}) {
        Controller controller;
        controller.begin(0, idle(0));
        for (unsigned i = 0, start = 0; i < 30; ++i, start += 11000) {
            assert(controller.poll(start + 10000, false, false, surveying).sleep);
            assert(controller.poll(start + 10500, true, false, surveying).wake);
            controller.poll(start + 10999, false, false, surveying);
            if (i == 14) {
                controller.configure(start + 11000, {});
                assert(!controller.poll(start + 11000, false, false, surveying).sleep);
                controller.configure(start + 11000, idle(0));
            }
        }
        assert(controller.companion(surveying, false) == !surveying);
        assert(!controller.companion(surveying, true));
    }
    assert(deviceSettings::savePower(idle(5)) && deviceSettings::loadPower().timeout == 5);
    lifeFixtures::availableWriteBytes() = 0;
    assert(!deviceSettings::savePower({}) && deviceSettings::loadPower().mode == Mode::Idle);
    lifeFixtures::availableWriteBytes() = size_t(-1);
    ::Preferences corrupt;
    corrupt.begin("ww-settings");
    assert(corrupt.putUChar("power", 255));
    assert(deviceSettings::loadPower().mode == Mode::Active);
}

ContextSnapshot context() {
    contextFixtures::ContextInput input;
    input.movement = MovementMode::Warwalking;
    input.radioActivity.set(RadioActivity::Moderate, 0);
    input.batteryPercent.set(60, 0);
    input.gpsFixFraction.set(.90f, 0);
    return contextFixtures::snapshot(input);
}

PerformanceEvaluation sample(Controller& power, OperatingProfile profile, LearningMode mode, bool degraded) {
    const auto ctx = context();
    LearningMode modes[] = {LearningMode::Manual, LearningMode::Learning, LearningMode::Shadow, LearningMode::Autonomous};
    LiveLearning learning;
    assert(learning.mode() == LearningMode::Manual);
    for (auto candidate : modes) {
        if (candidate == mode) break;
        learning.toggle();
    }
    assert(learning.mode() == mode);
    OperatingProfiles profiles;
    profiles.restore(profile, 0);
    PerformanceEvaluator evaluator;
    evaluator.beginSession(0, profiles.current());
    evaluator.setOpeningContext(ctx);
    learning.beginSession(0, ctx.key(), profile);
    const bool idleRun = power.preferences().mode == Mode::Idle;
    EnvironmentState movement;
    TelemetrySnapshot telemetry;
    constexpr uint32_t window = rewardContract::windowMs;
    for (uint32_t now = 0; now < window; now += 50) {
        power.poll(now, false, false, true);
        evaluator.observeLoop(now, true);
        if (now % 100 == 0) {
            power.displayFrame(true);
            evaluator.observeDisplayFrame();
        }
        if (now % 1000 == 0 && now) evaluator.observeContext(now, movement, telemetry, 60000, ctx);
        if (now % 10000 == 1000) evaluator.observeRecords(12, 0);
        const auto phase = now % 6000;
        if (phase == 0) evaluator.startRadio(now);
        if (phase == 1500) { evaluator.endRadio(now, RadioSource::Wifi, true); evaluator.startRadio(now); }
        if (phase == 3500) evaluator.endRadio(now, RadioSource::Ble, true);
        if (degraded && now == 49000) evaluator.recordFailure(observeFailure(FailureType::IndexCapacity, now, 1));
        if (idleRun && now == 30000) power.configure(now, {});
        if (idleRun && now == 35000) power.configure(now, idle(0));
        assert(learning.mode() == mode && profiles.current() == profile);
    }
    assert(evaluator.advance(window, &ctx));
    const auto result = evaluator.record();
    learning.process(result);
    if (degraded) {
        assert(!result.reward.valid && result.rejection == EvaluationRejection::IndexCapacity);
        assert(learning.totals().accepted() == 0);
    } else {
        assert(result.suitableForLearning);
        assert(learning.totals().accepted() == (mode == LearningMode::Manual ? 0u : 1u));
    }
    return result;
}

void rewardsAndFallback() {
    for (unsigned p = 0; p < profileCount; ++p)
        for (unsigned m = 0; m <= unsigned(LearningMode::Autonomous); ++m) {
            Controller active, sleeping;
            active.begin(0, {});
            sleeping.begin(0, idle(0));
            auto a = sample(active, static_cast<OperatingProfile>(p), static_cast<LearningMode>(m), false);
            auto b = sample(sleeping, static_cast<OperatingProfile>(p), static_cast<LearningMode>(m), false);
            assert(!sleeping.screenAwake() && sleeping.statistics().draws < active.statistics().draws);
            assert(a.raw.displayFrames == b.raw.displayFrames && a.raw.radioBusyMs == b.raw.radioBusyMs &&
                a.score(RewardPart::Efficiency).value == b.score(RewardPart::Efficiency).value &&
                a.reward.value == b.reward.value);
        }
    Controller sleeping;
    sleeping.begin(0, idle(0));
    sample(sleeping, OperatingProfile::Performance, LearningMode::Autonomous, true);
    LiveLearning learning;
    learning.toggle(); learning.toggle();
    ShadowAdvisor advisor;
    advisor.beginSession(0);
    assert(!sleeping.screenAwake() && advisor.openWindow(60000, 60500, context().key(),
        OperatingProfile::Performance, learning));
    char event[1024];
    assert(formatShadowEvent(event, sizeof(event), "R0000001", 0, 60500, ShadowEvent::Decision,
        advisor.eventDecision(), OperatingProfile::Performance));
    AutonomousController autoMode;
    autoMode.enable();
    autoMode.beginSession(0, 0);
    PerformanceEvaluation bad;
    bad.sequence = 1; bad.endMs = 50000; bad.profile = OperatingProfile::Performance;
    contextFixtures::terminalOutcome(bad);
    assert(!sleeping.screenAwake() && autoMode.observeFailure(bad) &&
           autoMode.needsSafetyFallback(55000, OperatingProfile::Performance));
    ShadowDecision fallback;
    fallback.windowStartMs = fallback.issuedAtMs = 55000;
    fallback.activeAtIssue = OperatingProfile::Performance;
    assert(autoMode.consider(fallback, 55000, allProfileActions, false, true) && autoMode.pending());
    OperatingProfiles profiles;
    profiles.restore(OperatingProfile::Performance, 0);
    autoMode.requestResult(profiles.request(autoMode.decision().requested));
    assert(autoMode.validatePending(55010, ContextKey{}, profiles.requested(), allProfileActions) &&
        profiles.applyPending(55010, true));
    autoMode.transitionApplied(55010, profiles.current(), 55010);
    assert(profiles.current() == defaultProfile && autoMode.decision().outcome == AutoOutcome::Applied);
    autoMode.signalRecordingFault();
    assert(autoMode.faulted() && !autoMode.needsSafetyFallback(55011, OperatingProfile::Performance));
}

struct Result { Usage usage; uint32_t fixes, writes; };

Result day(devicePower::Preferences options, bool persistence) {
    Controller power;
    power.begin(0, options);
    GpsService receiver;
    receiver.begin(0);
    RouteTrack route;
    Life life;
    WaddleMood mood;
    life.begin(0, 81);
    auto* csv = tmpfile();
    assert(csv);
    const uint32_t duration = 24u * 3600u * 1000u;
    uint32_t token = 0, writes = 0, fixes = 0;
    bool outing = false, sawSleeping = false, sawLowBatteryMood = false;
    int32_t foodBefore = 0;
    if (persistence) {
        surveyClock::begin();
        foodBefore = surveyClock::foodPoints();
    }
    for (uint32_t now = 0; now <= duration; now += 50) {
        const bool next = now % 3600000 >= 20 * 60000;
        if (next && !outing) { route.reset(); life.startOuting(++token); }
        if (!next && outing) {
            Outing summary;
            summary.elapsedMs = 40 * 60000;
            summary.savedEvidence = route.size() > 1;
            summary.meters = route.distanceMeters();
            assert(fflush(csv) == 0 && life.finish(token, summary, 0));
        }
        outing = next;
        const bool input = now % 900000 == 0;
        power.poll(now, input, false, outing);
        const bool sentenceDue = now && now % 1000 == 0;
        assert(!receiver.startPoll(now, sentenceDue, gpsSerialDelayMs));
        if (sentenceDue) {
            receiver.locationReceived(false);
            assert(receiver.trusted());
            ++fixes;
            if (outing && route.observe(now % 3600000 - 20 * 60000,
                40.0, -72.0 + ((now % 3600000 - 20 * 60000) / 1000) * .00005, 0)) {
                assert(fprintf(csv, "%lu,40,%.6f\n", static_cast<unsigned long>(now), -72.0 + route.distanceMeters() / 1000000) > 0);
                ++writes;
            }
            life.tick(now, 0, false);
            MoodInput context;
            context.surveying = outing; context.gpsFix = true;
            context.batteryLow = now >= duration - 3600000;
            mood.tick(now, context);
            sawSleeping |= !outing && mood.current(now) == Mood::Sleeping;
            sawLowBatteryMood |= !outing && context.batteryLow && mood.current(now) == Mood::Sleepy;
            if (persistence) {
                lifeFixtures::microseconds() = now * int64_t(1000);
                surveyClock::update();
                if (now % 3600000 == 3500000) surveyClock::markDetections(100, false);
            }
        }
        if (now % (outing ? 100 : 500) == 0) power.displayFrame(true);
    }
    assert(fclose(csv) == 0 && life.history().poweredSeconds == 86400 && life.history().completed == 24);
    assert(sawSleeping && sawLowBatteryMood);
    if (persistence) {
        assert(surveyClock::checkpoint() && surveyClock::foodPoints() > foodBefore);
        Snapshot snapshot;
        snapshot.history = life.history();
        snapshot.mood = mood.current(duration);
        assert(saveLife(life, snapshot));
        Life restored;
        loadLife(restored, duration, 99);
        assert(restored.history().identity == 81 && restored.history().completed == 24);
    }
    return {power.statistics(), fixes, writes};
}

void gpsAndDay() {
    GpsService receiver;
    receiver.begin(0);
    assert(receiver.trusted() && receiver.startPoll(200, true, gpsSerialDelayMs));
    receiver.locationReceived(true);
    assert(!receiver.trusted());
    auto delayed = receiver.diagnostics();
    assert(delayed.delayed && delayed.gap == 200);
    assert(!receiver.startPoll(220, true, gpsSerialDelayMs));
    receiver.locationReceived(false);
    assert(receiver.trusted() && !receiver.diagnostics().delayed);
    const auto active = day({}, false), idleDay = day(idle(), true);
    assert(active.fixes == 86400 && active.fixes == idleDay.fixes && active.writes > 0 &&
           active.writes == idleDay.writes && idleDay.usage.asleepMs > 83000000);
    assert(active.usage.draws == idleDay.usage.draws + idleDay.usage.hiddenFrames);
    printf("24-hour simulated day per mode: %lu fixes, %lu CSV route rows, Active %lu draws, Idle %lu draws, "
           "%llu screen-off seconds.\n", static_cast<unsigned long>(active.fixes), static_cast<unsigned long>(active.writes),
           static_cast<unsigned long>(active.usage.draws), static_cast<unsigned long>(idleDay.usage.draws),
           static_cast<unsigned long long>(idleDay.usage.asleepMs / 1000));
}
}

int main() {
    switches();
    rewardsAndFallback();
    gpsAndDay();
    puts("Power startup, persistence, timeout, wake guard, all profiles/modes, safety, GPS and companion continuity passed.");
}

