#include "Movement.h"

namespace {
uint8_t index(MovementMode mode) {
    return static_cast<uint8_t>(mode);
}

uint32_t lesser(uint32_t a, uint32_t b) {
    return a < b ? a : b;
}

constexpr const char* names[] = { "Unknown", "Resting", "Warwalking", "Warcycling", "Wardriving" };
static_assert(sizeof(names) / sizeof(names[0]) == movementModeCount, "Each movement mode needs a name");
}

const char* movementModeName(MovementMode mode) {
    return names[index(mode)];
}

void MovementTracker::changeMode(MovementMode mode, uint32_t time) {
    environment.mode = mode;
    environment.modeDurationMs = 0;
    modeSince = time;
    candidate = mode;
}

void MovementTracker::update(uint32_t now) {
    if (!clockStarted) {
        previousUpdate = modeSince = now;
        clockStarted = true;
    }
    const uint32_t elapsed = now - previousUpdate;
    const uint32_t oldAge = previousUpdate - environment.latestReliableMs;
    const uint32_t age = now - environment.latestReliableMs;
    const bool modeExpired = environment.mode != MovementMode::Unknown && age >= config.modeHoldMs;
    const uint32_t inOldMode = modeExpired
        ? lesser(elapsed, oldAge < config.modeHoldMs ? config.modeHoldMs - oldAge : 0)
        : elapsed;
    if (running) {
        session.durationMs[index(environment.mode)] += inOldMode;
        session.durationMs[index(MovementMode::Unknown)] += elapsed - inOldMode;
        if (session.hasSpeed && environment.gpsValid &&
            environment.speedMph >= config.restingBelowMph && oldAge < config.fixAgeMs) {
            const auto moving = lesser(elapsed, config.fixAgeMs - oldAge);
            session.movingMs += moving;
            session.movingMphMs += double(environment.speedMph) * moving;
        }
    }
    if (modeExpired) changeMode(MovementMode::Unknown, previousUpdate + inOldMode);
    if (environment.gpsValid && age >= config.fixAgeMs) {
        environment.gpsValid = false;
        environment.speedMph = environment.smoothedMph = 0;
        used = 0;
        candidate = environment.mode;
    }
    if (used && now - samples[first].time >= windowMs) {
        do {
            first = (first + 1) % capacity;
            --used;
        } while (used && now - samples[first].time >= windowMs);
        refreshAverage();
    }
    environment.modeDurationMs = now - modeSince;
    previousUpdate = now;
}

void MovementTracker::refreshAverage() {
    float sum = 0;
    for (uint8_t i = 0; i < used; ++i) sum += samples[(first + i) % capacity].mph;
    environment.smoothedMph = used ? sum / used : 0;
}

MovementMode MovementTracker::classify(float mph) const {
    const float thresholds[] = { config.restingBelowMph, config.walkingThroughMph, config.cyclingThroughMph };
    const float margins[] = { config.restingHysteresisMph, config.walkingHysteresisMph, config.cyclingHysteresisMph };
    const uint8_t current = index(environment.mode);
    for (uint8_t i = 0; i < 3; ++i) {
        const uint8_t lower = i + index(MovementMode::Resting);
        const float margin = current == 0 ? 0 : current <= lower ? margins[i] : -margins[i];
        const float threshold = thresholds[i] + margin;
        if (i == 0 ? mph < threshold : mph <= threshold) return static_cast<MovementMode>(lower);
    }
    return MovementMode::Wardriving;
}

void MovementTracker::observeSpeed(uint32_t now, float mph) {
    update(now);
    // This comparison also rejects NaN and infinity.
    if (!(mph >= 0 && mph <= config.maximumMph)) return;
    if (mph < config.stationaryDeadbandMph) mph = 0;
    const auto sinceSample = now - environment.latestReliableMs;
    if (environment.gpsValid) {
        const float change = mph - environment.speedMph;
        const float limit = config.speedChangeToleranceMph +
            config.maximumAccelerationMphPerSecond * (sinceSample / 1000.0f);
        if (change < -limit || change > limit) return;
    }
    if (running) {
        session.hasSpeed = true;
        if (mph > session.maximumMph) session.maximumMph = mph;
    }
    environment.speedMph = mph;
    environment.latestReliableMs = now;
    environment.gpsValid = true;
    if (used && now - samples[(first + used - 1) % capacity].time < sampleIntervalMs) return;

    samples[(first + used) % capacity] = { now, mph };
    ++used;
    refreshAverage();

    const auto next = classify(environment.smoothedMph);
    // During a stop or restart, older samples may briefly average to a lower
    // moving mode. A transition needs current readings in the new mode as well.
    if (next != classify(mph)) {
        candidate = environment.mode;
        return;
    }
    if (next != candidate) {
        candidate = next;
        candidateSince = now;
    }
    if (next == environment.mode) return;
    const auto required = environment.mode == MovementMode::Unknown ? config.acquireMs
        : next == MovementMode::Resting ? config.stopMs : config.transitionMs;
    if (used >= 2 && now - candidateSince >= required) changeMode(next, now);
}

void MovementTracker::suspendGps(uint32_t now) {
    update(now);
    used = 0;
    environment.gpsValid = false;
    environment.speedMph = environment.smoothedMph = 0;
    if (environment.mode != MovementMode::Unknown) changeMode(MovementMode::Unknown, now);
    candidate = MovementMode::Unknown;
}

void MovementTracker::beginSession(uint32_t now) {
    update(now);
    session = MovementStatistics{};
    running = true;
}

void MovementTracker::endSession(uint32_t now) {
    update(now);
    running = false;
}

void MovementTracker::addDistance(double meters) {
    if (running && meters > 0) session.distanceMeters[index(environment.mode)] += meters;
}

void NmeaSurveyFields::feed(char character) {
    if (character == '$') {
        field = digits = integerDigits = 0;
        decimal = fieldSevenValid = fieldSevenInteger = fieldEightValid = false;
        wellFormed = true;
    } else if ((character == ',' || character == '*') && field <= 8) {
        if (field == 7) {
            fieldSevenValid = digits && wellFormed;
            fieldSevenInteger = !decimal;
        } else if (field == 8) fieldEightValid = digits && wellFormed;
        field = character == '*' ? 9 : field + 1;
        digits = integerDigits = 0;
        decimal = false;
        wellFormed = true;
    } else if (field >= 7 && field <= 8 && wellFormed) {
        if (character >= '0' && character <= '9') {
            ++digits;
            if (!decimal) ++integerDigits;
            wellFormed = digits <= 9 && integerDigits <= 3;
        } else if (character == '.' && !decimal) {
            decimal = true;
        } else {
            wellFormed = false;
        }
    }
}
