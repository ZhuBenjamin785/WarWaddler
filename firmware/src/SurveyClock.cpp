#include "SurveyClock.h"
#include "DuckFood.h"
#include "DuckCalendar.h"
#include <Preferences.h>
#include <TinyGPSPlus.h>
#include <esp_timer.h>
#include <string.h>

namespace surveyClock {
namespace {
constexpr uint32_t saveInterval = 300;
constexpr uint32_t previousDetectionsPerPoint = 500;
constexpr char foodKey[] = "duck-food-v2";
constexpr char legacyFoodKey[] = "duck-food-v1";

struct FoodRecord {
    int32_t points;
    uint32_t progress;
    uint32_t idleBoundaryUtc;
    int32_t undatedPoints;
    uint32_t undatedActivity;
};

struct LegacyFoodRecord {
    uint32_t points;
    uint32_t progress;
    uint32_t idleBoundaryUtc;
    uint32_t undatedPoints;
    uint32_t undatedActivity;
};

Preferences settings;
FoodRecord food{}, saved{};
bool storageReady, hasSavedFood;
uint32_t savedAt;
waddleLife::DuckCalendar calendar;
uint32_t undatedBoundary;
uint32_t firstUndatedActivity;
bool sawUndatedActivity;

uint32_t uptimeSeconds() { return static_cast<uint32_t>(esp_timer_get_time() / 1000000); }

uint32_t utcNow() {
    return calendar.now(uptimeSeconds());
}

bool settleTimed(uint32_t now, uint32_t limit = UINT32_MAX) {
    if (food.idleBoundaryUtc == 0) return false;
    const uint32_t days = duckFood::daysBetween(food.idleBoundaryUtc, now);
    if (!days) return false;
    food.points = duckFood::afterDecay(food.points, days < limit ? days : limit);
    food.idleBoundaryUtc += days * duckFood::secondsPerDay;
    return true;
}

void credit(int32_t earned, uint32_t now, uint32_t uptime) {
    if (now) {
        food.points = duckFood::add(food.points, earned);
        food.idleBoundaryUtc = now;
    } else {
        if (!sawUndatedActivity) {
            firstUndatedActivity = uptime;
            sawUndatedActivity = true;
        }
        food.undatedActivity = 1;
        food.undatedPoints = duckFood::add(food.undatedPoints, earned);
        undatedBoundary = uptime;
    }
}

bool settleUndated(uint32_t now) {
    const uint32_t days = duckFood::daysBetween(undatedBoundary, now);
    if (!days) return false;
    const uint32_t elapsed = days * duckFood::secondsPerDay;
    if (food.undatedActivity || !food.idleBoundaryUtc) {
        food.undatedActivity = 1;
        food.undatedPoints = duckFood::afterDecay(food.undatedPoints, days);
    } else {
        food.points = duckFood::afterDecay(food.points, days);
        food.idleBoundaryUtc += elapsed;
    }
    undatedBoundary += elapsed;
    return true;
}
}

void begin() {
    storageReady = settings.begin("signalroute");
    if (storageReady) {
        const size_t currentSize = settings.getBytesLength(foodKey);
        if (currentSize == sizeof(food) &&
            settings.getBytes(foodKey, &food, sizeof(food)) == sizeof(food) &&
            food.progress < duckFood::detectionsPerPoint) {
            saved = food;
            hasSavedFood = true;
        } else {
            food = {};
            LegacyFoodRecord previous{};
            if (currentSize == 0 && settings.getBytesLength(legacyFoodKey) == sizeof(previous) &&
                settings.getBytes(legacyFoodKey, &previous, sizeof(previous)) == sizeof(previous) &&
                previous.progress < previousDetectionsPerPoint) {
                food = {duckFood::balance(previous.points), duckFood::progress(previous.progress),
                        previous.idleBoundaryUtc, duckFood::balance(previous.undatedPoints), previous.undatedActivity};
                // Credit banked detections from the old 500-signal rate once.
                auto& points = food.undatedActivity ? food.undatedPoints : food.points;
                points = duckFood::add(points, duckFood::earned(previous.progress));
                checkpoint();
            }
        }
    }
    if (!waddleLife::validUtc(food.idleBoundaryUtc)) food.idleBoundaryUtc = 0;
}

bool checkpoint() {
    if (!storageReady) return false;
    if (hasSavedFood && memcmp(&saved, &food, sizeof(food)) == 0) return true;
    if (settings.putBytes(foodKey, &food, sizeof(food)) == sizeof(food)) {
        saved = food;
        hasSavedFood = true;
        savedAt = uptimeSeconds();
        return true;
    }
    return false;
}

void update() {
    const uint32_t now = utcNow();
    if (now ? settleTimed(now) : settleUndated(uptimeSeconds())) checkpoint();
}

void sync(TinyGPSPlus& gps) {
    if (!gps.date.isUpdated() || !gps.date.isValid() || gps.date.age() > 2500 ||
        !gps.time.isValid() || gps.time.age() > 2500) return;
    const uint32_t uptime = uptimeSeconds();
    const bool previouslyAnchored = calendar.now(uptime) != 0;
    const auto candidate = waddleLife::calendarUtc(gps.date.year(), gps.date.month(), gps.date.day(),
        gps.time.hour(), gps.time.minute(), gps.time.second());
    if (!calendar.observe(candidate, uptime) || previouslyAnchored) return;
    const auto anchor = calendar.now(uptime);
    const uint32_t elapsedBeforeSync = uptime < anchor - waddleLife::earliestUtc ? uptime : anchor - waddleLife::earliestUtc;
    constexpr uint32_t maxOfflineDays = 7;
    if (food.undatedActivity) {
        settleUndated(uptime);
        const auto sinceFirst = uptime - firstUndatedActivity;
        settleTimed(anchor - (sinceFirst < elapsedBeforeSync ? sinceFirst : elapsedBeforeSync), maxOfflineDays);
        food.points = duckFood::add(food.points, food.undatedPoints);
        const auto sinceBoundary = uptime - undatedBoundary;
        food.idleBoundaryUtc = anchor - (sinceBoundary < elapsedBeforeSync ? sinceBoundary : elapsedBeforeSync);
        food.undatedPoints = 0;
        food.undatedActivity = 0;
    } else if (!food.idleBoundaryUtc || food.idleBoundaryUtc > anchor) {
        food.idleBoundaryUtc = anchor - elapsedBeforeSync;
    }
    settleTimed(anchor, maxOfflineDays);
    checkpoint();
}

void markDetections(uint32_t count, bool firstInSurvey) {
    update();
    const uint64_t total = uint64_t(food.progress) + count;
    const uint32_t earned = duckFood::earned(total);
    food.progress = duckFood::progress(total);
    const uint32_t uptime = uptimeSeconds();
    credit(earned, utcNow(), uptime);
    if (firstInSurvey || earned || uptime - savedAt >= saveInterval) checkpoint();
}

Snack feedDuck() {
    update();
    if (foodPoints() >= 12) return Snack::Full;
    const auto before = food;
    const auto boundary = undatedBoundary, first = firstUndatedActivity;
    const bool activity = sawUndatedActivity;
    credit(1, utcNow(), uptimeSeconds());
    if (checkpoint()) return Snack::Served;
    food = before;
    undatedBoundary = boundary;
    firstUndatedActivity = first;
    sawUndatedActivity = activity;
    return Snack::StorageError;
}

uint32_t utcSeconds() { return utcNow(); }
bool utcFresh() { return calendar.fresh(uptimeSeconds()); }
int32_t foodPoints() { return duckFood::add(food.points, food.undatedPoints); }
uint32_t foodProgress() { return food.progress; }
}
