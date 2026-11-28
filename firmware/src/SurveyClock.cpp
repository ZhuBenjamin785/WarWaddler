#include "SurveyClock.h"
#include "DuckFood.h"
#include <Preferences.h>
#include <TinyGPSPlus.h>
#include <esp_timer.h>
#include <string.h>
#include <time.h>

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
uint32_t anchorUtc, anchorUptime, savedAt;
uint32_t undatedBoundary;
uint32_t firstUndatedActivity;
bool sawUndatedActivity;

uint32_t uptimeSeconds() { return static_cast<uint32_t>(esp_timer_get_time() / 1000000); }

uint32_t utcNow() {
    return anchorUtc ? anchorUtc + (uptimeSeconds() - anchorUptime) : 0;
}

bool settleTimed(uint32_t now) {
    if (food.idleBoundaryUtc == 0) return false;
    const uint32_t days = duckFood::daysBetween(food.idleBoundaryUtc, now);
    if (!days) return false;
    food.points = duckFood::afterDecay(food.points, days);
    food.idleBoundaryUtc += days * duckFood::secondsPerDay;
    return true;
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
    setenv("TZ", "UTC0", 1);
    tzset();
}

void checkpoint() {
    if (!storageReady || (hasSavedFood && memcmp(&saved, &food, sizeof(food)) == 0)) return;
    if (settings.putBytes(foodKey, &food, sizeof(food)) == sizeof(food)) {
        saved = food;
        hasSavedFood = true;
        savedAt = uptimeSeconds();
    }
}

void update() {
    const uint32_t now = utcNow();
    if (now ? settleTimed(now) : settleUndated(uptimeSeconds())) checkpoint();
}

void sync(TinyGPSPlus& gps) {
    if (!gps.date.isUpdated() || !gps.date.isValid() || !gps.time.isValid() || gps.time.age() > 2500) return;
    tm utc{};
    utc.tm_year = int(gps.date.year()) - 1900;
    utc.tm_mon = int(gps.date.month()) - 1;
    utc.tm_mday = gps.date.day();
    utc.tm_hour = gps.time.hour();
    utc.tm_min = gps.time.minute();
    utc.tm_sec = gps.time.second();
    if (utc.tm_year < 120 || utc.tm_mon < 0 || utc.tm_mon > 11 || utc.tm_mday < 1 || utc.tm_mday > 31)
        return;
    const time_t timestamp = mktime(&utc);
    if (timestamp < 1577836800) return;
    anchorUtc = static_cast<uint32_t>(timestamp);
    anchorUptime = uptimeSeconds();
    if (food.undatedActivity) {
        settleUndated(anchorUptime);
        // Use this boot as the time anchor if earlier undated activity predates it.
        const uint32_t firstActivity = anchorUtc - (anchorUptime - firstUndatedActivity);
        settleTimed(firstActivity);
        food.points = duckFood::add(food.points, food.undatedPoints);
        food.idleBoundaryUtc = anchorUtc - (anchorUptime - undatedBoundary);
        food.undatedPoints = 0;
        food.undatedActivity = 0;
        checkpoint();
    } else if (!food.idleBoundaryUtc) {
        food.idleBoundaryUtc = anchorUtc - anchorUptime;
        checkpoint();
    }
    update();
}

void markDetections(uint32_t count, bool firstInSurvey) {
    update();
    const uint64_t total = uint64_t(food.progress) + count;
    const uint32_t earned = duckFood::earned(total);
    food.progress = duckFood::progress(total);
    const uint32_t now = utcNow(), uptime = uptimeSeconds();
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
    if (firstInSurvey || earned || uptime - savedAt >= saveInterval) checkpoint();
}

int32_t foodPoints() { return duckFood::add(food.points, food.undatedPoints); }
uint32_t foodProgress() { return food.progress; }
}
