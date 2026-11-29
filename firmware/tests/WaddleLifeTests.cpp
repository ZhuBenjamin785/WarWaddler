#include "DeviceSettings.h"
#include "DuckFood.h"
#include "MemoryBrainFiles.h"
#include "SurveyClock.h"
#include "WaddleLifeStore.h"
#include "WaddleMood.h"
#include <Preferences.h>
#include <TinyGPSPlus.h>
#include <esp_timer.h>
#include <assert.h>
#include <chrono>
#include <math.h>
#include <stdio.h>

using namespace waddleLife;

namespace {
constexpr uint32_t second = 1000;
Snapshot snapshot(const Life& life) {
    Snapshot record;
    record.history = life.history();
    record.generation = life.generation() ? life.generation() : 1;
    return record;
}

Outing walk(uint32_t ms, double meters = 10) {
    Outing outing;
    outing.elapsedMs = ms; outing.meters = outing.walking = meters; outing.savedEvidence = true;
    return outing;
}

void calendarAndFood() {
    assert(calendarUtc(2020, 1, 1, 0, 0, 0) == earliestUtc);
    assert(calendarUtc(2099, 12, 31, 23, 59, 59) == latestUtc);
    assert(calendarUtc(2024, 2, 29, 6, 0, 0) && !calendarUtc(2025, 2, 29, 6, 0, 0));
    assert(!calendarUtc(2026, 2, 30, 6, 0, 0) && !calendarUtc(2026, 3, 1, 6, 60, 0));
    DuckCalendar clock;
    assert(!clock.now(400000) && !clock.fresh(400000));
    const uint32_t beforeWrap = UINT32_MAX;
    assert(!clock.observe(earliestUtc + 100, beforeWrap) && !clock.now(beforeWrap));
    assert(clock.observe(earliestUtc + 101, 0) && clock.fresh(1));
    assert(clock.now(2) == earliestUtc + 103);
    assert(!clock.observe(earliestUtc + 60, 4) && !clock.fresh(4));
    assert(!clock.observe(earliestUtc + daySeconds, 6) && clock.now(6) == earliestUtc + 107);
    assert(clock.observe(earliestUtc + 108, 7) && clock.fresh(7) && !clock.fresh(68));

    Preferences old;
    old.begin("signalroute");
    const auto date = calendarUtc(2026, 11, 28, 12, 0, 0);
    const uint32_t oldFood[] = {20, 97, date - 10 * daySeconds, 0, 0};
    assert(old.putBytes("duck-food-v2", oldFood, sizeof(oldFood)) == sizeof(oldFood));
    surveyClock::begin();
    assert(surveyClock::foodPoints() == 20 && surveyClock::foodProgress() == 97);
    surveyClock::update();
    assert(!surveyClock::utcFresh() && surveyClock::foodPoints() == 20);
    TinyGPSPlus gps;
    surveyClock::sync(gps);
    lifeFixtures::microseconds() = 1000000;
    ++gps.time.s;
    gps.date.updated = true;
    surveyClock::sync(gps);
    assert(surveyClock::utcFresh() && surveyClock::foodPoints() == 6);
    surveyClock::markDetections(3, false);
    assert(surveyClock::foodPoints() == 7 && surveyClock::foodProgress() == 0);
    lifeFixtures::availableWriteBytes() = 0;
    assert(surveyClock::feedDuck() == surveyClock::Snack::StorageError && surveyClock::foodPoints() == 7);
    lifeFixtures::availableWriteBytes() = size_t(-1);
    for (int food = 8; food <= 12; ++food)
        assert(surveyClock::feedDuck() == surveyClock::Snack::Served && surveyClock::foodPoints() == food);
    assert(surveyClock::feedDuck() == surveyClock::Snack::Full);
    ++gps.date.d;
    lifeFixtures::microseconds() = 2000000;
    gps.date.updated = true;
    surveyClock::sync(gps);
    assert(!surveyClock::utcFresh() && surveyClock::foodPoints() == 12);
}

void activityAndEvents() {
    Life life;
    const uint32_t initial = UINT32_MAX - 2000;
    const uint32_t utc = earliestUtc + daySeconds * 10;
    life.begin(initial, 91);
    assert(life.history().identity == 91 && !life.age(utc, false).known && !life.inactivity(utc, false).known);
    life.tick(25000, utc, true);
    assert(life.history().poweredSeconds == 27 && life.history().adoptionUtc == utc);

    life.startOuting(1);
    assert(!life.finish(1, walk(3000), utc) && life.history().completed == 1 && !life.history().meaningful);
    assert(!life.inactivity(utc, true).known && !life.history().badges);
    life.startOuting(1);
    assert(!life.finish(1, walk(120000), utc));
    life.startOuting(2);
    auto failure = walk(120000, 20);
    failure.interrupted = true;
    assert(!life.finish(2, failure, utc) && life.history().interrupted == 1 && life.history().distanceMm == 10000);

    life.startOuting(3);
    life.learn(3, 1, true, false, true);
    life.learn(3, 1, true, false, true);
    life.learn(2, 2, true, false, true);
    life.learn(3, 2, false, false, true);
    life.learn(3, 3, true, true, true);
    life.decision(3, 1, false, true, false);
    life.decision(3, 1, false, true, false);
    life.decision(3, 1, true, false, true);
    life.transition(3, 1);
    life.transition(3, 1);
    assert(life.finish(3, walk(120000, 1020), utc) && !life.finish(3, walk(120000, 1020), utc));
    assert(life.history().meaningful == 1 && life.history().distanceMm == 1030000 && life.history().walkingMm == 1030000);
    assert(life.history().learned == 2 && life.history().terminal == 1 && life.history().probes == 1 &&
        life.history().transitions == 1 && lessonBadgeCount(life.history().badges) == 3);
    assert(life.history().longestMm == 1020000 && life.history().longestSeconds == 120);
    assert(life.inactivity(utc + daySeconds, true).calendar && life.inactivity(utc + daySeconds, true).seconds == daySeconds);

    life.startOuting(4);
    assert(life.finish(4, walk(100000, NAN), 0));
    assert(life.history().distanceMm == 1030000);
    assert(!life.inactivity(utc + daySeconds, false).calendar);
    life.tick(35000, utc + 10, true);
    assert(life.history().lastOutingUtc == utc);
    life.fed(35000);
    life.fed(35000);
    life.fed(35000 + mealIntervalMs - 1);
    assert(life.history().fed == 1);
    life.fed(35000 + mealIntervalMs);
    assert(life.history().fed == 2);

    auto previous = snapshot(life);
    const auto badge = previous.history.lastBadge;
    Life restored;
    restored.begin(0, 8, &previous);
    assert(restored.history().identity == 91 && restored.history().learned == 2 && !restored.mealAllowed(0));
    assert(!restored.inactivity(0, false).calendar && restored.history().lastBadge == badge);
    assert(restored.age(utc + daySeconds * 365, true).seconds == daySeconds * 365u);
    restored.toggle(motionBit);
    restored.reset(500);
    assert(restored.history().identity == 91 && restored.history().adoptionUtc == utc && restored.history().options == (allCosmetics ^ motionBit));
    assert(!restored.history().distanceMm && !restored.history().learned && !restored.history().badges);

    previous.history.completed = UINT32_MAX;
    previous.history.poweredSeconds = UINT64_MAX - 1;
    restored.begin(0, 1, &previous);
    restored.tick(3000, 0, false);
    restored.startOuting(11);
    assert(restored.finish(11, walk(120000), 0));
    assert(restored.history().completed == UINT32_MAX && restored.history().poweredSeconds == UINT64_MAX);
}

void storeAndIsolation() {
    Life life;
    loadLife(life, 0, 44);
    assert(life.history().identity == 44 && !life.history().fed && life.urgent());
    assert(deviceSettings::saveDuckName("Ducky"));
    life.fed(0);
    auto first = snapshot(life);
    strcpy(first.name, "Ducky");
    assert(saveLife(life, first) && life.generation() == 1);
    assert(deviceSettings::saveDuckName("Noodle"));
    life.fed(mealIntervalMs);
    auto second = snapshot(life);
    strcpy(second.name, "Noodle");
    lifeFixtures::availableWriteBytes() = 55;
    assert(!saveLife(life, second) && life.dirty());
    Life fallback;
    loadLife(fallback, 0, 2);
    assert(fallback.history().identity == 44 && fallback.generation() == 1 && fallback.history().fed == 1);
    char name[deviceSettings::duckNameCapacity];
    deviceSettings::loadDuckName(name);
    assert(!strcmp(name, "Noodle"));
    lifeFixtures::availableWriteBytes() = size_t(-1);
    assert(saveLife(life, second) && life.generation() == 2);
    loadLife(fallback, 0, 25);
    assert(fallback.history().fed == 2 && fallback.history().badges == first.history.badges);
    uint8_t bytes[snapshotBytes];
    assert(encodeSnapshot(second, bytes));
    Snapshot roundTrip;
    assert(decodeSnapshot(bytes, roundTrip) && !strcmp(roundTrip.name, "Noodle"));
    bytes[100] ^= 0x80;
    assert(!decodeSnapshot(bytes, roundTrip));
    second.capturedUtc = 12;
    assert(!encodeSnapshot(second, bytes));
    second.capturedUtc = 0;

    brainFixtures::MemoryCard disk;
    disk.writeBudget = 40;
    assert(strcmp(exportLife(disk, second), "Saved to /WaddleLife"));
    disk.writeBudget = SIZE_MAX;
    assert(!strcmp(exportLife(disk, second), "Saved to /WaddleLife"));
    assert(!disk.find("/WaddleLife/export.tmp") && disk.find("/WaddleLife/Duck000.wdl"));

    waddleBrain::BrainStorage brain;
    waddleBrain::LiveLearning model;
    using waddleBrain::BrainCommand;
    assert(brain.execute(BrainCommand::Save, false, true, 0, disk, model));
    assert(brain.execute(BrainCommand::Reset, false, true, 1, disk, model));
    assert(brain.execute(BrainCommand::Confirm, false, true, 2, disk, model));
    loadLife(fallback, 2, 8);
    assert(fallback.history().fed == 2 && fallback.history().identity == 44);
    const auto brainGeneration = brain.generation();
    fallback.reset(2);
    auto personalReset = snapshot(fallback);
    assert(saveLife(fallback, personalReset) && brain.generation() == brainGeneration &&
        waddleBrain::readBrain(disk, "/WaddleBrain/brain.bin", rewardSchemaVersion).generation == brainGeneration);
    assert(disk.find("/WaddleLife/Duck000.wdl"));
}

void advance(WaddleMood& mood, MoodInput& input, uint32_t& now, unsigned seconds) {
    for (unsigned i = 0; i < seconds; ++i) {
        mood.tick(now, input);
        now += second;
    }
}

void emotions() {
    WaddleMood mood;
    MoodInput input;
    uint32_t now = UINT32_MAX - 10000;
    advance(mood, input, now, 10);
    assert(mood.current(now) == Mood::Content);
    input.food = -3;
    advance(mood, input, now, 10);
    assert(mood.current(now) == Mood::Hungry);
    input.food = -8;
    advance(mood, input, now, 12);
    assert(mood.current(now) == Mood::VeryHungry);
    mood.react(now, Mood::Grateful);
    assert(mood.current(now) == Mood::Grateful);
    advance(mood, input, now, 7);
    assert(mood.current(now) == Mood::VeryHungry);
    input.food = 4;
    input.idle.known = true; input.idle.seconds = 6 * daySeconds;
    advance(mood, input, now, 45);
    assert(mood.current(now) == Mood::Bored);
    mood.react(now, Mood::Adventurous);
    assert(mood.current(now) == Mood::Adventurous);
    input.surveying = input.unfamiliar = input.contextKnown = true;
    advance(mood, input, now, 40);
    assert(mood.current(now) == Mood::Curious);
    input.unfamiliar = false;
    input.surveyingSeconds = 4200;
    advance(mood, input, now, 50);
    assert(mood.current(now) == Mood::Tired);
    input.surveying = false; input.idle.known = false;
    advance(mood, input, now, 60);
    assert(mood.feelings().energy > 75 && mood.current(now) == Mood::Content);
    input.surveying = input.pressure = true;
    input.surveyingSeconds = 0;
    advance(mood, input, now, 43);
    assert(mood.current(now) == Mood::Overwhelmed);
    input.warning = true;
    mood.react(now, Mood::Grateful);
    advance(mood, input, now, 1);
    assert(mood.current(now) == Mood::Worried);
    input.warning = input.pressure = false;
    advance(mood, input, now, 60);
    assert(mood.current(now) == Mood::Focused && mood.feelings().stress == 0);
    unsigned changed = 0;
    auto old = mood.current(now);
    for (unsigned i = 0; i < 40; ++i) {
        input.food = i % 2 ? 0 : -1;
        advance(mood, input, now, 1);
        if (mood.current(now) != old) ++changed;
        old = mood.current(now);
    }
    assert(changed < 2);
    input.surveying = false; input.charging = true;
    advance(mood, input, now, 8);
    assert(mood.current(now) == Mood::Sleeping);
}

void year() {
    Life life;
    uint32_t now = 0, expectedFed = 0, completed = 0, interrupted = 0;
    uint64_t expectedDistance = 0;
    const uint32_t utc = calendarUtc(2025, 1, 1, 0, 0, 0);
    life.begin(now, 123);
    WaddleMood mood;
    MoodInput input;
    using Clock = std::chrono::steady_clock;
    auto ns = 0.0;
    for (uint32_t day = 0; day < 365; ++day) {
        const auto date = utc + day * daySeconds;
        for (unsigned hour = 0; hour < 24; ++hour) {
            const bool utcKnown = day < 7 || day >= 35;
            life.tick(now, date + hour * 3600, utcKnown);
            input.idle = life.inactivity(date + hour * 3600, utcKnown);
            input.outings = life.history().meaningful;
            input.surveying = hour == 10 && day % 3 == 0 && (day < 7 || day >= 14);
            input.surveyingSeconds = input.surveying ? (day == 0 ? 7200 : 1800) : 0;
            input.pressure = input.surveying && day % 27 == 0;
            input.warning = input.surveying && day % 39 == 0;
            input.food = hour >= 9 ? 2 : -2;
            const auto start = Clock::now();
            mood.tick(now, input);
            ns += std::chrono::duration<double, std::nano>(Clock::now() - start).count();
            const auto& values = mood.feelings();
            assert(values.happiness <= 100 && values.curiosity <= 100 && values.energy <= 100 &&
                values.boredom <= 100 && values.stress <= 100 && values.satisfaction <= 100);
            if (input.surveying) {
                life.startOuting(day + 1);
                auto outing = walk(input.surveyingSeconds * second, 1500);
                outing.interrupted = input.warning && day;
                if (outing.interrupted) ++interrupted;
                else { ++completed; expectedDistance += 1500000; }
                life.finish(day + 1, outing, utcKnown ? date + hour * 3600 : 0);
            }
            if (hour == 9 && day % 2 == 0) {
                life.fed(now);
                ++expectedFed;
            }
            now += 3600000;
        }
        if (day % 5 == 4) {
            auto record = snapshot(life);
            uint8_t bytes[snapshotBytes];
            assert(encodeSnapshot(record, bytes) && decodeSnapshot(bytes, record));
            life.begin(now, 8, &record);
        }
    }
    assert(life.history().meaningful == completed && life.history().distanceMm == expectedDistance &&
        life.history().interrupted == interrupted && life.history().fed == expectedFed &&
        life.history().longestSeconds == 7200);
    assert(badgeCount(life.history().badges) >= 10);
    printf("Year replay: %lu completed, %lu interrupted, %lu feeds, %llu mm, %u milestones; %.0f ns per native mood tick.\n",
        (unsigned long)completed, (unsigned long)interrupted, (unsigned long)expectedFed,
        (unsigned long long)expectedDistance, badgeCount(life.history().badges), ns / (365 * 24));
}
}

int main() {
    calendarAndFood();
    activityAndEvents();
    storeAndIsolation();
    emotions();
    year();
    puts("WaddleMood, shared food clock, WaddleLife and recovery tests passed.");
}
