#pragma once
#include "WaddleLife.h"
#include "Movement.h"

namespace waddleLife {
enum class Eyes : uint8_t { Original, Bright, Relaxed, Closed, Concerned };
const char* moodName(Mood mood);
const char* moodMessage(Mood mood);
Eyes moodEyes(Mood mood);
void applyEyeOverlay(char* face, Eyes eyes);

struct MoodInput {
    int32_t food = 0;
    Age idle;
    uint32_t surveyingSeconds = 0, outings = 0;
    MovementMode movement = MovementMode::Unknown;
    bool surveying = false, gpsFix = false, charging = false, contextKnown = false, unfamiliar = false;
    bool pressure = false, warning = false, batteryLow = false;
};

struct Feelings {
    uint8_t happiness = 55, curiosity = 25, energy = 85, boredom = 0, stress = 0, satisfaction = 20;
};

class WaddleMood {
public:
    void tick(uint32_t now, const MoodInput& input);
    void react(uint32_t now, Mood mood);
    Mood current(uint32_t now) const;
    const Feelings& feelings() const { return levels; }
private:
    Feelings levels;
    Mood stable = Mood::Content, candidate = Mood::Content, reaction = Mood::Content;
    uint32_t lastTick = 0, since = 0, reactedAt = 0, gpsChanged = 0, restStarted = 0;
    uint16_t reactionMs = 0;
    uint8_t candidateTicks = 0, uncertainty = 0;
    bool initialized = false, fix = false, everFixed = false, warning = false;
};
}
