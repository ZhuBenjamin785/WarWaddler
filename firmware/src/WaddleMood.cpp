#include "WaddleMood.h"

namespace waddleLife {
namespace {
struct MoodArt { const char* name; const char* message; Eyes eyes; };
constexpr MoodArt labels[] = {
    {"Content", "Life is good.", Eyes::Original}, {"Happy", "Glad to be here.", Eyes::Bright},
    {"Excited", "Adventure time!", Eyes::Bright}, {"Curious", "Something new.", Eyes::Bright},
    {"Confident", "Feeling prepared.", Eyes::Original}, {"Confused", "Still figuring it out.", Eyes::Concerned},
    {"Focused", "Waddling along.", Eyes::Original}, {"Proud", "We did it!", Eyes::Bright},
    {"Hungry", "Snack time?", Eyes::Concerned}, {"Very hungry", "Could use a bite.", Eyes::Concerned},
    {"Sleepy", "Time to rest.", Eyes::Relaxed}, {"Sleeping", "Zzz", Eyes::Closed},
    {"Bored", "Ready when you are.", Eyes::Relaxed}, {"Tired", "What a waddle.", Eyes::Relaxed},
    {"Overwhelmed", "Taking it steady.", Eyes::Concerned}, {"Worried", "Let's be careful.", Eyes::Concerned},
    {"Relieved", "That's better.", Eyes::Relaxed}, {"Adventurous", "Off we go!", Eyes::Bright},
    {"Grateful", "Thank you!", Eyes::Bright}
};
static_assert(sizeof(labels) / sizeof(*labels) == unsigned(Mood::Count), "Mood catalogue mismatch");

const MoodArt& art(Mood mood) { return labels[unsigned(mood) < unsigned(Mood::Count) ? unsigned(mood) : 0]; }

unsigned rank(Mood mood) {
    switch (mood) {
        case Mood::Worried: return 5;
        case Mood::Grateful: return 4;
        case Mood::Proud: case Mood::Relieved: return 3;
        case Mood::Excited: case Mood::Adventurous: return 2;
        default: return 1;
    }
}

uint8_t approach(uint8_t value, int target, unsigned step) {
    const int delta = target - value;
    return delta > int(step) ? value + step : delta < -int(step) ? value - step : target;
}
}

const char* moodName(Mood mood) { return art(mood).name; }
const char* moodMessage(Mood mood) { return art(mood).message; }
Eyes moodEyes(Mood mood) { return art(mood).eyes; }

void applyEyeOverlay(char* face, Eyes eyes) {
    // Only the reserved eye slots b/c/d/e/g/h/i are touched. 'f' is shared with the bill.
    switch (eyes) {
        case Eyes::Original: break;
        case Eyes::Bright: face['c' - 'a'] = '2'; face['g' - 'a'] = '2'; face['i' - 'a'] = '2'; break;
        case Eyes::Relaxed:
            face['b' - 'a'] = '2'; face['c' - 'a'] = '2';
            face['d' - 'a'] = '1'; face['e' - 'a'] = '1'; break;
        case Eyes::Closed:
            face['b' - 'a'] = '2'; face['c' - 'a'] = '2'; face['d' - 'a'] = '2'; face['e' - 'a'] = '2';
            face['g' - 'a'] = '2'; face['h' - 'a'] = '1'; face['i' - 'a'] = '1'; break;
        case Eyes::Concerned:
            face['b' - 'a'] = '1'; face['c' - 'a'] = '2';
            face['h' - 'a'] = '1'; face['i' - 'a'] = '2'; break;
    }
}

void WaddleMood::react(uint32_t now, Mood mood) {
    if (reactionMs && now - reactedAt < reactionMs && (reaction == mood || rank(reaction) > rank(mood))) return;
    reaction = mood;
    reactedAt = now;
    reactionMs = mood == Mood::Worried ? 12000 : mood == Mood::Proud ? 9000 : mood == Mood::Grateful ? 6500 : 5000;
    if (mood == Mood::Proud || mood == Mood::Grateful) {
        levels.satisfaction = 90;
        levels.happiness = approach(levels.happiness, 100, 12);
    }
}

Mood WaddleMood::current(uint32_t now) const {
    if (warning) return Mood::Worried;
    if (reactionMs && now - reactedAt < reactionMs) return reaction;
    return stable;
}

void WaddleMood::tick(uint32_t now, const MoodInput& in) {
    if (initialized && now - lastTick < 1000) return;
    if (!initialized) {
        fix = everFixed = in.gpsFix;
        gpsChanged = restStarted = since = now;
    }
    const unsigned seconds = initialized ? (now - lastTick) / 1000 : 1;
    const unsigned step = seconds > 10 ? 10 : seconds;
    initialized = true;
    lastTick = now;
    if (reactionMs && now - reactedAt >= reactionMs) reactionMs = 0;

    if (in.gpsFix != fix) {
        if (in.gpsFix && (in.surveying || everFixed) && (!everFixed || now - gpsChanged >= 10000))
            react(now, everFixed ? Mood::Relieved : Mood::Happy);
        everFixed |= in.gpsFix;
        fix = in.gpsFix;
        gpsChanged = now;
    }
    if (warning && !in.warning && !in.pressure) react(now, Mood::Relieved);
    warning = in.warning;
    if (in.surveying) restStarted = now;

    const bool hungry = in.food < 0, veryHungry = in.food <= -6;
    const unsigned hours = in.idle.known ? (in.idle.seconds / 3600 > 72 ? 72 : unsigned(in.idle.seconds / 3600)) : 0;
    const unsigned effort = in.surveying ? (in.surveyingSeconds / 25 > 72 ? 72 : in.surveyingSeconds / 25) : 0;
    const unsigned familiarity = in.outings > 25 ? 25 : in.outings;
    levels.happiness = approach(levels.happiness, hungry ? 42 : 58 + (in.food >= 6 ? 19 : 0), step);
    levels.curiosity = approach(levels.curiosity, in.surveying && in.unfamiliar ? 88 - familiarity : 24, step * 2);
    levels.energy = approach(levels.energy, (hungry ? 79 : 96) - int(effort), step * 2);
    levels.boredom = approach(levels.boredom, in.surveying || hours < 24 ? 0 : 25 + (hours - 24), step * 2);
    levels.stress = approach(levels.stress, in.warning ? 100 : in.pressure ? 88 : 0, in.warning ? 18 : step * 2);
    levels.satisfaction = approach(levels.satisfaction, 20, step * 2);
    uncertainty = approach(uncertainty, in.surveying && !in.contextKnown ? 100 : 0, step * 3);

    Mood desired = Mood::Content;
    if (levels.stress > (stable == Mood::Overwhelmed ? 50 : 70)) desired = Mood::Overwhelmed;
    else if (in.charging || (!in.surveying && now - restStarted >= 900000)) desired = Mood::Sleeping;
    else if (veryHungry) desired = Mood::VeryHungry;
    else if (hungry) desired = Mood::Hungry;
    else if (in.surveying && levels.energy < (stable == Mood::Tired ? 45 : 35)) desired = Mood::Tired;
    else if (in.surveying && uncertainty > (stable == Mood::Confused ? 46 : 75)) desired = Mood::Confused;
    else if (in.surveying && levels.curiosity >= (stable == Mood::Curious ? 48 : 57)) desired = Mood::Curious;
    else if (in.surveying && in.surveyingSeconds >= 180 &&
        (in.movement == MovementMode::Warwalking || in.movement == MovementMode::Warcycling ||
         in.movement == MovementMode::Wardriving)) desired = Mood::Adventurous;
    else if (in.surveying) desired = Mood::Focused;
    else if (levels.boredom > (stable == Mood::Bored ? 49 : 62)) desired = Mood::Bored;
    else if (in.batteryLow || now - restStarted >= 420000) desired = Mood::Sleepy;
    else if (levels.happiness >= 72 || levels.satisfaction >= 55) desired = Mood::Happy;

    if (candidate != desired) { candidate = desired; candidateTicks = 1; }
    else if (candidateTicks < 3) ++candidateTicks;
    if (desired != stable && candidateTicks >= 3 && now - since >= 5000) {
        stable = desired;
        since = now;
    }
}
}
