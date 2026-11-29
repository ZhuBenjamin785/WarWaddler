#pragma once
#include "DuckCalendar.h"
#include <stddef.h>
#include <stdint.h>

namespace waddleLife {
constexpr size_t snapshotBytes = 172;
constexpr uint8_t allCosmetics = 7, personalityBit = 1, motionBit = 2, messagesBit = 4;
constexpr uint32_t mealIntervalMs = 300000;
enum class Mood : uint8_t {
    Content, Happy, Excited, Curious, Confident, Confused, Focused, Proud, Hungry, VeryHungry,
    Sleepy, Sleeping, Bored, Tired, Overwhelmed, Worried, Relieved, Adventurous, Grateful, Count
};
enum class Badge : uint8_t {
    FirstWaddle, LittleExplorer, TrailDuck, Adventurer, ExpeditionDuck, MarathonWaddler,
    TenOutings, FiftyOutings, TenHours, HundredHours, FirstLesson, HundredLessons,
    EstablishedPreference, AutonomousOuting, FirstMeal, TwentyFiveMeals, Count
};

struct History {
    uint64_t identity = 0, poweredSeconds = 0, surveySeconds = 0, distanceMm = 0;
    uint64_t walkingMm = 0, cyclingMm = 0, drivingMm = 0, restingMm = 0;
    uint64_t lastOutingPowered = 0, longestMm = 0;
    uint32_t adoptionUtc = 0, lastOutingUtc = 0, longestSeconds = 0;
    uint32_t completed = 0, meaningful = 0, interrupted = 0, fed = 0;
    uint32_t learned = 0, terminal = 0, probes = 0, transitions = 0, badges = 0;
    uint8_t options = allCosmetics;
    Badge lastBadge = Badge::Count;
};

struct Snapshot {
    History history;
    uint32_t generation = 0, capturedUtc = 0;
    int32_t food = 0;
    Mood mood = Mood::Content;
    char name[15]{};
};

struct Outing {
    uint32_t elapsedMs = 0;
    double meters = 0, walking = 0, cycling = 0, driving = 0, resting = 0;
    bool interrupted = false, savedEvidence = false;
};

struct Age {
    uint64_t seconds = 0;
    bool known = false, calendar = false;
};

bool encodeSnapshot(const Snapshot& value, uint8_t (&output)[snapshotBytes]);
bool decodeSnapshot(const uint8_t (&bytes)[snapshotBytes], Snapshot& value);
const Snapshot* newest(const Snapshot& a, const Snapshot& b);
const char* badgeName(Badge badge);
unsigned badgeCount(uint32_t mask);
unsigned lessonBadgeCount(uint32_t mask);

class Life {
public:
    void begin(uint32_t now, uint64_t identity, const Snapshot* previous = nullptr);
    void tick(uint32_t now, uint32_t estimate, bool fresh);
    void startOuting(uint32_t token);
    bool finish(uint32_t token, const Outing& outing, uint32_t utc);
    void learn(uint32_t token, uint32_t evaluation, bool accepted, bool terminal, bool automatic);
    void decision(uint32_t token, uint32_t id, bool automatic, bool exploring, bool established);
    void transition(uint32_t token, uint32_t id);
    bool mealAllowed(uint32_t now) const;
    void fed(uint32_t now);
    void toggle(uint8_t bit);
    void reset(uint32_t now);
    Age inactivity(uint32_t utc, bool fresh) const;
    Age age(uint32_t utc, bool fresh) const;
    const History& history() const { return state; }
    bool dirty() const { return dirtyState; }
    bool urgent() const { return urgentSave; }
    uint32_t generation() const { return savedGeneration; }
    void saved(uint32_t generation);
private:
    History state;
    uint32_t savedGeneration = 0, lastTick = 0, lastMeal = 0;
    uint32_t token = 0, lastToken = 0, lastEvaluation = 0, lastDecision[2]{}, lastTransition = 0;
    uint16_t leftoverMs = 0;
    bool dirtyState = false, urgentSave = false, mealCooldown = false, pendingOutingTime = false, autonomousOuting = false;
    void award(Badge badge, bool qualifies = true);
};
}
