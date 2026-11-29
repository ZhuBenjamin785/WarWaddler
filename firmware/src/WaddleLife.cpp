#include "WaddleLife.h"
#include <math.h>
#include <string.h>

namespace waddleLife {
namespace {
constexpr uint32_t badgeMask = (1u << unsigned(Badge::Count)) - 1;
const char* const badges[] = {"First Waddle", "Little Explorer", "Trail Duck", "Adventurer", "Expedition Duck",
    "Marathon Waddler", "Ten Outings", "Fifty Outings", "Ten Survey Hours", "Hundred Survey Hours",
    "First Lesson", "Hundred Lessons", "Established Preference", "Autonomous Outing", "First Meal", "Twenty-Five Meals"};

void count(uint32_t& value) { if (value < UINT32_MAX) ++value; }
void add(uint64_t& value, uint64_t amount) { value += amount > UINT64_MAX - value ? UINT64_MAX - value : amount; }
bool later(uint32_t id, uint32_t last) { return id && id > last; }
bool nameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == ' ' || c == '-' || c == '\'' || c == '.';
}

uint64_t millimeters(double distance, uint32_t elapsed) {
    if (!(distance >= 0 && distance <= double(elapsed) * .080 + 2.0)) return 0;
    return uint64_t(distance * 1000 + .5);
}

uint64_t get(const uint8_t* source, unsigned length) {
    uint64_t value = 0;
    for (unsigned i = 0; i < length; ++i) value |= uint64_t(source[i]) << (i * 8);
    return value;
}

void put(uint8_t* destination, uint64_t value, unsigned length) {
    for (unsigned i = 0; i < length; ++i) destination[i] = uint8_t(value >> (i * 8));
}

uint32_t checksum(const uint8_t (&data)[snapshotBytes]) {
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < snapshotBytes; ++i) {
        if (i >= 12 && i < 16) continue;
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return crc ^ UINT32_MAX;
}

bool valid(const Snapshot& value) {
    const auto& h = value.history;
    uint64_t remaining = h.distanceMm;
    const uint64_t categories[] = {h.walkingMm, h.cyclingMm, h.drivingMm, h.restingMm};
    for (uint64_t category : categories) {
        if (category > remaining) return false;
        remaining -= category;
    }
    return value.generation && h.identity && unsigned(value.mood) < unsigned(Mood::Count) &&
        !(h.options & ~allCosmetics) && !(h.badges & ~badgeMask) &&
        (h.lastBadge == Badge::Count || (unsigned(h.lastBadge) < unsigned(Badge::Count) &&
          (h.badges & (1u << unsigned(h.lastBadge))))) && h.meaningful <= h.completed &&
        h.lastOutingPowered <= h.poweredSeconds && h.longestMm <= h.distanceMm && h.longestSeconds <= h.surveySeconds &&
        (!h.adoptionUtc || validUtc(h.adoptionUtc)) && (!h.lastOutingUtc || (h.meaningful && validUtc(h.lastOutingUtc))) &&
        (!value.capturedUtc || validUtc(value.capturedUtc));
}
}

bool encodeSnapshot(const Snapshot& value, uint8_t (&output)[snapshotBytes]) {
    if (!valid(value)) return false;
    unsigned nameLength = 0;
    while (nameLength < sizeof(value.name) && value.name[nameLength]) {
        if (!nameChar(value.name[nameLength])) return false;
        ++nameLength;
    }
    if (nameLength == sizeof(value.name)) return false;
    memset(output, 0, sizeof(output));
    memcpy(output, "WWLF", 4);
    put(output + 4, 1, 2); put(output + 6, snapshotBytes, 2); put(output + 8, value.generation, 4);
    const auto& h = value.history;
    const uint64_t longFields[] = {h.identity, h.poweredSeconds, h.surveySeconds, h.distanceMm, h.walkingMm,
        h.cyclingMm, h.drivingMm, h.restingMm, h.lastOutingPowered, h.longestMm};
    const uint32_t fields[] = {h.adoptionUtc, h.lastOutingUtc, h.longestSeconds, h.completed, h.meaningful,
        h.interrupted, h.fed, h.learned, h.terminal, h.probes, h.transitions, h.badges, value.capturedUtc, uint32_t(value.food)};
    for (unsigned i = 0; i < 10; ++i) put(output + 16 + i * 8, longFields[i], 8);
    for (unsigned i = 0; i < 14; ++i) put(output + 96 + i * 4, fields[i], 4);
    output[152] = uint8_t(value.mood); output[153] = h.options; output[154] = uint8_t(h.lastBadge); output[155] = nameLength;
    memcpy(output + 156, value.name, nameLength);
    put(output + 12, checksum(output), 4);
    return true;
}

bool decodeSnapshot(const uint8_t (&data)[snapshotBytes], Snapshot& value) {
    if (memcmp(data, "WWLF", 4) || get(data + 4, 2) != 1 || get(data + 6, 2) != snapshotBytes ||
        get(data + 12, 4) != checksum(data) || data[155] > 14 || data[170] || data[171]) return false;
    Snapshot decoded;
    decoded.generation = get(data + 8, 4);
    auto& h = decoded.history;
    uint64_t* longFields[] = {&h.identity, &h.poweredSeconds, &h.surveySeconds, &h.distanceMm, &h.walkingMm,
        &h.cyclingMm, &h.drivingMm, &h.restingMm, &h.lastOutingPowered, &h.longestMm};
    uint32_t* fields[] = {&h.adoptionUtc, &h.lastOutingUtc, &h.longestSeconds, &h.completed, &h.meaningful,
        &h.interrupted, &h.fed, &h.learned, &h.terminal, &h.probes, &h.transitions, &h.badges, &decoded.capturedUtc};
    for (unsigned i = 0; i < 10; ++i) *longFields[i] = get(data + 16 + i * 8, 8);
    for (unsigned i = 0; i < 13; ++i) *fields[i] = get(data + 96 + i * 4, 4);
    const uint32_t food = get(data + 148, 4);
    memcpy(&decoded.food, &food, sizeof(food));
    decoded.mood = static_cast<Mood>(data[152]); h.options = data[153]; h.lastBadge = static_cast<Badge>(data[154]);
    for (unsigned i = 0; i < 14; ++i) {
        if (i < data[155] ? !nameChar(char(data[156 + i])) : data[156 + i] != 0) return false;
        decoded.name[i] = char(data[156 + i]);
    }
    if (!valid(decoded)) return false;
    value = decoded;
    return true;
}

const Snapshot* newest(const Snapshot& a, const Snapshot& b) {
    if (!a.generation && !b.generation) return nullptr;
    return a.generation >= b.generation ? &a : &b;
}

const char* badgeName(Badge badge) {
    return unsigned(badge) < unsigned(Badge::Count) ? badges[unsigned(badge)] : "None yet";
}
unsigned badgeCount(uint32_t mask) {
    unsigned count = 0;
    for (mask &= badgeMask; mask; mask &= mask - 1) ++count;
    return count;
}
unsigned lessonBadgeCount(uint32_t mask) { return badgeCount(mask & (15u << unsigned(Badge::FirstLesson))); }

void Life::begin(uint32_t now, uint64_t identity, const Snapshot* previous) {
    *this = Life{};
    lastTick = now;
    if (previous) {
        state = previous->history;
        savedGeneration = previous->generation;
        lastMeal = now;
        mealCooldown = state.fed != 0;
    } else {
        state.identity = identity ? identity : 1;
        dirtyState = urgentSave = true;
    }
}

void Life::tick(uint32_t now, uint32_t estimate, bool fresh) {
    const uint64_t span = uint64_t(now - lastTick) + leftoverMs;
    lastTick = now;
    leftoverMs = span % 1000;
    if (span >= 1000) {
        add(state.poweredSeconds, span / 1000);
        dirtyState = true;
    }
    if (!fresh || !validUtc(estimate)) return;
    if (!state.adoptionUtc) {
        state.adoptionUtc = estimate;
        dirtyState = urgentSave = true;
    }
    const uint64_t since = state.poweredSeconds - state.lastOutingPowered;
    if (pendingOutingTime && since <= estimate && validUtc(estimate - uint32_t(since))) {
        state.lastOutingUtc = estimate - uint32_t(since);
        pendingOutingTime = false;
        dirtyState = true;
    }
}

void Life::startOuting(uint32_t next) {
    if (token || !next || next == lastToken) return;
    token = next;
    lastEvaluation = lastDecision[0] = lastDecision[1] = lastTransition = 0;
    autonomousOuting = false;
}

bool Life::finish(uint32_t id, const Outing& outing, uint32_t utc) {
    if (!token || id != token) return false;
    lastToken = token;
    token = 0;
    if (outing.interrupted) {
        count(state.interrupted);
        dirtyState = urgentSave = true;
        return false;
    }
    if (!outing.savedEvidence || !outing.elapsedMs || outing.elapsedMs > INT32_MAX) return false;
    const uint32_t seconds = outing.elapsedMs / 1000;
    const uint64_t distance = millimeters(outing.meters, outing.elapsedMs);
    const uint64_t byMode[] = {millimeters(outing.walking, outing.elapsedMs), millimeters(outing.cycling, outing.elapsedMs),
        millimeters(outing.driving, outing.elapsedMs), millimeters(outing.resting, outing.elapsedMs)};
    const uint64_t classified = byMode[0] + byMode[1] + byMode[2] + byMode[3];
    const uint64_t available = UINT64_MAX - state.distanceMm;
    if (classified <= distance + 4) {
        uint64_t remaining = distance < available ? distance : available;
        uint64_t* totals[] = {&state.walkingMm, &state.cyclingMm, &state.drivingMm, &state.restingMm};
        for (unsigned i = 0; i < 4; ++i) {
            const auto credited = byMode[i] < remaining ? byMode[i] : remaining;
            add(*totals[i], credited);
            remaining -= credited;
        }
    }
    count(state.completed);
    add(state.surveySeconds, seconds);
    add(state.distanceMm, distance);
    if (seconds > state.longestSeconds) state.longestSeconds = seconds;
    if (distance > state.longestMm) state.longestMm = distance;
    dirtyState = urgentSave = true;
    const bool meaningful = seconds >= 60;
    if (meaningful) {
        count(state.meaningful);
        state.lastOutingPowered = state.poweredSeconds;
        state.lastOutingUtc = validUtc(utc) ? utc : 0;
        pendingOutingTime = !state.lastOutingUtc;
        award(Badge::FirstWaddle);
        award(Badge::TenOutings, state.meaningful >= 10);
        award(Badge::FiftyOutings, state.meaningful >= 50);
        award(Badge::AutonomousOuting, autonomousOuting);
        award(Badge::MarathonWaddler, seconds >= 7200);
    }
    award(Badge::LittleExplorer, state.distanceMm >= 1000000);
    award(Badge::TrailDuck, state.distanceMm >= 10000000);
    award(Badge::Adventurer, state.distanceMm >= 50000000);
    award(Badge::ExpeditionDuck, state.distanceMm >= 100000000);
    award(Badge::TenHours, state.surveySeconds >= 36000);
    award(Badge::HundredHours, state.surveySeconds >= 360000);
    return meaningful;
}

void Life::learn(uint32_t id, uint32_t evaluation, bool accepted, bool terminal, bool automatic) {
    if (!token || token != id || !later(evaluation, lastEvaluation)) return;
    lastEvaluation = evaluation;
    if (terminal) count(state.terminal);
    if (accepted) {
        count(state.learned);
        autonomousOuting |= automatic;
        award(Badge::FirstLesson);
        award(Badge::HundredLessons, state.learned >= 100);
    }
    dirtyState |= accepted || terminal;
}

void Life::decision(uint32_t id, uint32_t number, bool automatic, bool exploring, bool established) {
    auto& last = lastDecision[automatic];
    if (!token || token != id || !later(number, last)) return;
    last = number;
    if (exploring) { count(state.probes); dirtyState = true; }
    award(Badge::EstablishedPreference, established);
}

void Life::transition(uint32_t id, uint32_t number) {
    if (!token || token != id || !later(number, lastTransition)) return;
    lastTransition = number;
    count(state.transitions);
    autonomousOuting = dirtyState = true;
}

bool Life::mealAllowed(uint32_t now) const {
    return !mealCooldown || now - lastMeal >= mealIntervalMs;
}

void Life::fed(uint32_t now) {
    if (!mealAllowed(now)) return;
    mealCooldown = true;
    lastMeal = now;
    count(state.fed);
    dirtyState = urgentSave = true;
    award(Badge::FirstMeal);
    award(Badge::TwentyFiveMeals, state.fed >= 25);
}

void Life::toggle(uint8_t bit) {
    state.options ^= bit & allCosmetics;
    dirtyState = urgentSave = true;
}

void Life::reset(uint32_t now) {
    const auto old = state;
    state = History{};
    state.identity = old.identity;
    state.adoptionUtc = old.adoptionUtc;
    state.options = old.options;
    lastTick = now;
    leftoverMs = 0;
    pendingOutingTime = false;
    dirtyState = urgentSave = true;
}

Age Life::inactivity(uint32_t utc, bool fresh) const {
    Age result;
    result.known = state.meaningful != 0;
    result.calendar = result.known && fresh && state.lastOutingUtc && utc >= state.lastOutingUtc;
    if (result.known) result.seconds = result.calendar ? utc - state.lastOutingUtc : state.poweredSeconds - state.lastOutingPowered;
    return result;
}

Age Life::age(uint32_t utc, bool fresh) const {
    Age result;
    if (fresh && state.adoptionUtc && utc >= state.adoptionUtc) {
        result.known = result.calendar = true;
        result.seconds = utc - state.adoptionUtc;
    }
    return result;
}

void Life::saved(uint32_t generation) {
    savedGeneration = generation;
    dirtyState = urgentSave = false;
}

void Life::award(Badge badge, bool qualifies) {
    const auto mask = uint32_t(1) << unsigned(badge);
    if (!qualifies || (state.badges & mask)) return;
    state.badges |= mask;
    state.lastBadge = badge;
    dirtyState = urgentSave = true;
}
}
