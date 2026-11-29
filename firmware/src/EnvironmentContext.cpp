#include "EnvironmentContext.h"

namespace waddleBrain {
namespace {
constexpr uint32_t radioStrideMs = 8000, radioHorizonMs = 40000, newestRadioMs = 18000;
constexpr uint32_t gpsHorizonMs = 20000, nmeaFreshMs = 2500, fixFreshMs = 5000, delayRecoveryMs = 5000;
constexpr uint32_t batteryFreshMs = 10000, movementFreshMs = 2500;
constexpr uint16_t radioLow = 60, radioHigh = 180, radioMargin = 12;
constexpr uint8_t gpsMinSamples = 6, gpsLow = 50, gpsHigh = 80, gpsMargin = 5;
constexpr uint8_t batteryLow = 25, batteryHigh = 61, batteryMargin = 2;
constexpr uint16_t wifiMinimumMs = 900, wifiMaximumMs = 3500, bleMinimumMs = 1750, bleMaximumMs = 2700;

Band classify(unsigned value, unsigned low, unsigned high, unsigned margin, bool known, Band previous) {
    if (known) {
        if (previous == Band::Low) low += margin;
        else low -= margin;
        if (previous == Band::High) high -= margin;
        else high += margin;
    }
    return value < low ? Band::Low : value < high ? Band::Moderate : Band::High;
}
}

ContextKey ContextSnapshot::key() const {
    if (version != contextClassificationVersion || !movement.valid() || !radio.valid() ||
        !battery.valid() || !gps.valid() || movement.value < MovementMode::Resting ||
        movement.value > MovementMode::Wardriving || unsigned(radio.value) >= radioCategories ||
        unsigned(battery.value) >= batteryCategories || unsigned(gps.value) >= gpsCategories) return {};
    const unsigned move = unsigned(movement.value) - unsigned(MovementMode::Resting);
    return ContextKey(((move * radioCategories + unsigned(radio.value)) * batteryCategories +
                       unsigned(battery.value)) * gpsCategories + unsigned(gps.value), version);
}

uint16_t ContextSnapshot::reasons() const {
    return unsigned(movement.evidence) | (unsigned(radio.evidence) << 4) |
        (unsigned(battery.evidence) << 8) | (unsigned(gps.evidence) << 12);
}

void EnvironmentalPerception::beginSession() {
    pairCount = pairNext = 0;
    roundOpen = radioBanded = false;
    lastRadioAttempt = Evidence::Insufficient;
}

void EnvironmentalPerception::observeMovement(const EnvironmentState& state) {
    movementAt = state.latestReliableMs;
    movement.value = state.mode;
    movement.evidence = state.gpsValid && state.mode != MovementMode::Unknown ? Evidence::Ready : Evidence::Unavailable;
    if (state.mode != MovementMode::Unknown && state.mode != lastKnownMovement) {
        if (lastKnownMovement != MovementMode::Unknown) {
            roundMotion = true;
            pairCount = pairNext = 0;
            radioBanded = false;
            lastRadioAttempt = Evidence::Motion;
        }
        lastKnownMovement = state.mode;
    }
    if (roundOpen && !state.gpsValid) roundMotion = true;
}

void EnvironmentalPerception::observeBattery(uint32_t now, int percent) {
    batteryAt = now;
    if (percent < 0 || percent > 100) { batteryKnown = false; return; }
    batteryBand = classify(percent, batteryLow, batteryHigh, batteryMargin, batteryKnown, batteryBand);
    batteryKnown = true;
}

void EnvironmentalPerception::observeGps(uint32_t now, uint32_t nmeaAgeMs, uint32_t fixAgeMs, bool delayedSerialService) {
    if (delayedSerialService) { delayedAt = now; delayed = true; }
    if (delayed && now - delayedAt >= delayRecoveryMs) delayed = false;
    gpsObserved = true;
    gpsAt = now;
    gpsState = delayed ? GpsEvidence::HostDelay : nmeaAgeMs > nmeaFreshMs ? GpsEvidence::NoReceiverData :
        fixAgeMs > fixFreshMs ? (fixAgeMs == UINT32_MAX ? GpsEvidence::Searching : GpsEvidence::StaleFix) : GpsEvidence::FreshFix;
    if (sampleStarted && now - sampleAt < contextSampleMs) return;
    sampleStarted = true;
    sampleAt = now;
    if (delayed || gpsState == GpsEvidence::NoReceiverData) return;
    if (gpsCount && now - fixes[(gpsNext + gpsCapacity - 1) % gpsCapacity].at >= gpsHorizonMs) {
        gpsCount = gpsNext = 0;
        gpsBanded = false;
    }
    fixes[gpsNext] = {now, gpsState == GpsEvidence::FreshFix};
    gpsNext = (gpsNext + 1) % gpsCapacity;
    if (gpsCount < gpsCapacity) ++gpsCount;
    uint8_t samples, valid;
    readGps(now, samples, valid);
    if (samples >= gpsMinSamples) {
        gpsBand = classify(unsigned(valid) * 100 / samples, gpsLow, gpsHigh, gpsMargin, gpsBanded, gpsBand);
        gpsBanded = true;
    }
}

void EnvironmentalPerception::beginRound() {
    roundOpen = true;
    roundMotion = !movement.valid();
    scanEvidence[0] = scanEvidence[1] = Evidence::Incomplete;
}

void EnvironmentalPerception::observeScan(RadioSource source, uint16_t count, uint32_t durationMs, bool truncated) {
    if (!roundOpen) return;
    const bool wifi = source == RadioSource::Wifi;
    const unsigned i = unsigned(source);
    counts[i] = count;
    scanEvidence[i] = truncated ? Evidence::Truncated :
        durationMs < (wifi ? wifiMinimumMs : bleMinimumMs) || durationMs > (wifi ? wifiMaximumMs : bleMaximumMs)
        ? Evidence::Duration : Evidence::Ready;
}

void EnvironmentalPerception::finishRound(uint32_t now) {
    if (!roundOpen) return;
    roundOpen = false;
    lastRadioAttempt = scanEvidence[0] != Evidence::Ready ? scanEvidence[0] : scanEvidence[1];
    if (lastRadioAttempt != Evidence::Ready) return;
    if (roundMotion) { lastRadioAttempt = Evidence::Motion; return; }
    if (pairCount) {
        const auto age = now - pairs[(pairNext + radioCapacity - 1) % radioCapacity].at;
        if (age < radioStrideMs) return;
        if (age > radioHorizonMs) {
            pairCount = pairNext = 0;
            radioBanded = false;
        }
    }
    pairs[pairNext] = {now, uint16_t(3 * counts[0] + 5 * counts[1])};
    pairNext = (pairNext + 1) % radioCapacity;
    if (pairCount < radioCapacity) ++pairCount;
    uint16_t value;
    uint32_t age;
    if (readRadio(now, value, age) == radioCapacity) {
        radioBand = classify(value, radioLow, radioHigh, radioMargin, radioBanded, radioBand);
        radioBanded = true;
    }
}

uint8_t EnvironmentalPerception::readRadio(uint32_t now, uint16_t& index, uint32_t& age) const {
    uint16_t sorted[radioCapacity]{};
    uint8_t found = 0;
    age = UINT32_MAX;
    for (unsigned i = 0; i < pairCount; ++i) {
        const auto elapsed = now - pairs[i].at;
        if (elapsed < age) age = elapsed;
        if (elapsed > radioHorizonMs) continue;
        unsigned position = found++;
        while (position && sorted[position - 1] > pairs[i].index) {
            sorted[position] = sorted[position - 1];
            --position;
        }
        sorted[position] = pairs[i].index;
    }
    index = sorted[found / 2];
    return found;
}

void EnvironmentalPerception::readGps(uint32_t now, uint8_t& samples, uint8_t& valid) const {
    samples = valid = 0;
    for (unsigned i = 0; i < gpsCount; ++i) {
        if (now - fixes[i].at >= gpsHorizonMs) continue;
        ++samples;
        if (fixes[i].hasFix) ++valid;
    }
}

ContextSnapshot EnvironmentalPerception::snapshot(uint32_t now) const {
    ContextSnapshot result;
    result.observedAtMs = now;
    result.movement = movement;
    result.movement.ageMs = now - movementAt;
    if (result.movement.valid() && result.movement.ageMs > movementFreshMs) result.movement.evidence = Evidence::Stale;
    result.battery.value = batteryBand;
    result.battery.ageMs = now - batteryAt;
    result.battery.evidence = !batteryKnown ? Evidence::Unavailable :
        result.battery.ageMs > batteryFreshMs ? Evidence::Stale : Evidence::Ready;
    result.radio.value = static_cast<RadioActivity>(radioBand);
    result.radioPairs = readRadio(now, result.radioIndex, result.radio.ageMs);
    result.lastRadioAttempt = lastRadioAttempt;
    result.radio.evidence = pairCount && result.radio.ageMs > newestRadioMs ? Evidence::Stale :
        result.radioPairs == radioCapacity ? Evidence::Ready : lastRadioAttempt == Evidence::Ready ?
            Evidence::Insufficient : lastRadioAttempt;
    result.gps.ageMs = gpsObserved ? now - gpsAt : UINT32_MAX;
    result.gpsState = result.gps.ageMs <= contextSampleMs ? gpsState : GpsEvidence::NoReceiverData;
    readGps(now, result.gpsSamples, result.gpsFixes);
    result.gps.value = gpsBand;
    result.gps.evidence = result.gpsState == GpsEvidence::HostDelay ? Evidence::HostDelay :
        result.gpsState == GpsEvidence::NoReceiverData ? Evidence::Unavailable :
        result.gpsSamples < gpsMinSamples ? Evidence::Insufficient : Evidence::Ready;
    return result;
}
}
