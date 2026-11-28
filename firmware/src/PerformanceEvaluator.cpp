#include "PerformanceEvaluator.h"

namespace {
constexpr uint32_t gpsFreshMs = 5000, loopBudgetMs = 150, maximumEvidenceGapMs = 2000;
constexpr float workBudgetUs = 250000, sdBudgetUs = 200000, heapFloorBytes = 32768;

constexpr uint8_t part(RewardPart value) { return static_cast<uint8_t>(value); }
uint32_t smaller(uint32_t a, uint32_t b) { return a < b ? a : b; }

float unit(float value) {
    return value > 0 ? (value < 1 ? value : 1) : 0;
}

uint32_t freshFor(uint32_t age, uint32_t elapsed) {
    return age < gpsFreshMs ? smaller(elapsed, gpsFreshMs - age) : 0;
}

struct ModeSummary { uint8_t index = 0; uint16_t count = 0; bool mixed = false; };

ModeSummary summarize(const uint16_t* counts, uint8_t length) {
    ModeSummary summary;
    uint16_t total = 0, second = 0;
    for (uint8_t i = 0; i < length; ++i) {
        const auto count = counts[i];
        total += count;
        if (count > summary.count) {
            second = summary.count;
            summary.index = i;
            summary.count = count;
        } else if (count > second) second = count;
    }
    summary.mixed = second >= 3 && second * 4 >= total;
    return summary;
}

float normalizedMean(uint32_t sum, uint32_t count, float budget) {
    return 1 - unit(float(sum) / count / budget);
}

void evaluate(PerformanceEvaluation& output, const RewardConfig& config) {
    const auto& raw = output.raw;
    const auto duration = output.durationMs();
    const uint32_t presented = raw.recorded + raw.dropped + raw.unconfirmed;
    auto& reliability = output.scores[part(RewardPart::Reliability)];
    if (presented) reliability.set(float(raw.recorded) / presented);
    const bool fault = raw.sdErrors || output.reason == EvaluationEnd::Interrupted;
    if (fault && !reliability.valid) reliability.set(0);
    if (fault || (reliability.valid && reliability.value < config.minimumReliability)) {
        output.reliability = ReliabilityConstraint::Failed;
    } else if (presented >= config.minimumObservations) output.reliability = ReliabilityConstraint::Passed;

    // The board supplies battery level and voltage. Neither establishes energy use over this window.
    output.batteryConfidence = (unit(raw.percent.count / 6.0f) + unit(raw.millivolts.count / 6.0f)) / 2;
    if (raw.resultBatches && raw.scanCycles && raw.polls && duration) {
        float weighted = 0.40f * normalizedMean(raw.resultWorkUs, raw.resultBatches, workBudgetUs)
            + 0.20f * (1 - unit(float(raw.stallMs) / duration));
        float weight = 0.60f;
        if (raw.sdSyncs) {
            weighted += 0.25f * normalizedMean(raw.sdSyncUs, raw.sdSyncs, sdBudgetUs);
            weight += 0.25f;
        }
        if (raw.heapSamples && raw.maxHeap) {
            const float headroom = unit(raw.minHeap / heapFloorBytes);
            const float stability = float(raw.minHeap) / raw.maxHeap;
            weighted += 0.15f * (headroom + stability) / 2;
            weight += 0.15f;
        }
        output.scores[part(RewardPart::Processing)].set(unit(weighted / weight));
    }
    const auto minimumGpsLiveMs = smaller(duration / 4, 10000);
    if (raw.gpsSentences >= 3 && raw.gpsLiveMs && raw.gpsLiveMs >= minimumGpsLiveMs) {
        // Only GPS service delays observed with bytes awaiting parsing affect this score.
        // Coverage and checksum errors describe reception and are logged as context.
        output.scores[part(RewardPart::Gps)].set(1 - unit(float(raw.gpsStallMs) / raw.gpsLiveMs));
    }

    const float quality[rewardPartCount] = {
        unit(presented / 10.0f),
        0,
        unit(raw.scanCycles / 3.0f) * (raw.sdSyncs && raw.heapSamples ? 1.0f : 0.75f),
        unit(raw.gpsLiveMs / (duration ? float(duration) : 1.0f)) * unit(raw.gpsSentences / 10.0f),
    };
    float availableWeight = 0, value = 0;
    for (uint8_t i = 0; i < rewardPartCount; ++i) {
        if (!output.scores[i].valid || config.weights[i] <= 0) continue;
        output.contributors |= 1u << i;
        availableWeight += config.weights[i];
        value += config.weights[i] * output.scores[i].value;
        output.confidence += config.weights[i] * quality[i];
    }
    if (availableWeight > 0) {
        for (uint8_t i = 0; i < rewardPartCount; ++i)
            if (output.contributors & (1u << i)) output.effectiveWeights[i] = config.weights[i] / availableWeight;
    }
    output.confidence = unit(output.confidence);
    if (output.reliability == ReliabilityConstraint::Failed) output.reward.set(0);
    else if (output.fullWindow && availableWeight > 0 && reliability.valid) output.reward.set(unit(value / availableWeight));

    output.sufficientEvidence = output.fullWindow && presented >= config.minimumObservations &&
        raw.scanCycles >= config.minimumCycles && output.context.samples >= 3 &&
        raw.longestPollGapMs <= maximumEvidenceGapMs && output.confidence >= config.minimumConfidence;
    output.comparable = output.sufficientEvidence && output.context.changes == 0;
    output.suitableForLearning = output.comparable && output.reward.valid &&
        output.reliability == ReliabilityConstraint::Passed;
}
}

void BatterySamples::add(uint32_t value) {
    if (!count++) first = low = high = value;
    last = value;
    if (value < low) low = value;
    if (value > high) high = value;
}

PerformanceEvaluator::PerformanceEvaluator(const RewardConfig& requested) : config(requested) {
    if (config.windowMs < 5000 || config.windowMs > 600000) config.windowMs = RewardConfig{}.windowMs;
    if (!(config.minimumReliability > 0 && config.minimumReliability <= 1))
        config.minimumReliability = RewardConfig{}.minimumReliability;
    if (!(config.minimumConfidence > 0 && config.minimumConfidence <= 1))
        config.minimumConfidence = RewardConfig{}.minimumConfidence;
    if (!config.minimumObservations) config.minimumObservations = 1;
    if (!config.minimumCycles) config.minimumCycles = 1;
    float total = 0;
    for (auto& weight : config.weights) {
        if (!(weight >= 0 && weight <= 1000000)) weight = 0;
        total += weight;
    }
    if (!total) {
        const RewardConfig defaults;
        for (uint8_t i = 0; i < rewardPartCount; ++i) config.weights[i] = defaults.weights[i];
    } else {
        for (auto& weight : config.weights) weight /= total;
    }
}

void PerformanceEvaluator::beginSession(uint32_t now, OperatingProfile selected) {
    completed = 0;
    published = 0;
    result = latest = PerformanceEvaluation{};
    lastReward = EvaluationScore{};
    lastRewardConfidence = 0;
    lastRewardProfile = selected;
    fixAge = nmeaAge = UINT32_MAX;
    pollAt = gpsAt = now;
    active = true;
    open(now, selected);
}

void PerformanceEvaluator::open(uint32_t now, OperatingProfile selected) {
    start = contextAt = now;
    profile = selected;
    raw = PerformanceMeasurements{};
    context = ContextSamples{};
}

uint32_t PerformanceEvaluator::progressMs(uint32_t now) const {
    return active ? smaller(now - start, config.windowMs) : 0;
}

bool PerformanceEvaluator::advance(uint32_t now) {
    if (!active || now - start < config.windowMs) return false;
    const uint32_t boundary = start + config.windowMs;
    publish(boundary, EvaluationEnd::Duration);
    // After a long pause, skip wholly unobserved windows without manufacturing evidence.
    const uint32_t next = start + ((now - start) / config.windowMs) * config.windowMs;
    if (next != boundary) {
        fixAge = nmeaAge = UINT32_MAX;
        gpsAt = next;
    }
    open(next, profile);
    return true;
}

bool PerformanceEvaluator::cut(uint32_t now, EvaluationEnd reason, OperatingProfile next) {
    if (!active) return false;
    const bool emit = now != start || raw.sdErrors;
    if (emit) publish(now, reason);
    active = reason == EvaluationEnd::ProfileChange;
    if (active) open(now, next);
    return emit;
}

void PerformanceEvaluator::accountGps(uint32_t now) {
    const uint32_t interval = now - gpsAt;
    raw.gpsFixMs += freshFor(fixAge, interval);
    raw.gpsLiveMs += freshFor(nmeaAge, interval);
    fixAge = fixAge < gpsFreshMs && interval < gpsFreshMs - fixAge ? fixAge + interval : UINT32_MAX;
    nmeaAge = nmeaAge < gpsFreshMs && interval < gpsFreshMs - nmeaAge ? nmeaAge + interval : UINT32_MAX;
    gpsAt = now;
}

void PerformanceEvaluator::observeGps(uint32_t now, uint32_t fixAgeMs, uint32_t nmeaAgeMs,
                                      uint32_t sentences, uint32_t checksumErrors) {
    if (!active) return;
    accountGps(now);
    fixAge = fixAgeMs;
    nmeaAge = nmeaAgeMs;
    raw.gpsSentences += sentences;
    raw.gpsChecksumErrors += checksumErrors;
}

void PerformanceEvaluator::observeLoop(uint32_t now, bool gpsWaiting) {
    if (!active) return;
    const uint32_t gap = now - pollAt;
    pollAt = now;
    ++raw.polls;
    if (gap > raw.longestPollGapMs) raw.longestPollGapMs = gap;
    if (gap > loopBudgetMs) {
        const auto stall = smaller(gap - loopBudgetMs, config.windowMs);
        raw.stallMs += stall;
        if (gpsWaiting) raw.gpsStallMs += stall;
    }
}

void PerformanceEvaluator::observeContext(uint32_t now, const EnvironmentState& movement,
                                           const TelemetrySnapshot& telemetry, uint32_t heap) {
    if (!contextDue(now)) return;
    contextAt = now;
    ++context.count;
    const uint8_t half = now - start >= config.windowMs / 2;
    if (movement.mode != MovementMode::Unknown) ++context.movement[static_cast<uint8_t>(movement.mode)];
    if (movement.gpsValid) {
        ++context.speedCount[half];
        context.speedSum[half] += movement.speedMph;
    }
    if (telemetry.activity.valid) ++context.radio[static_cast<uint8_t>(telemetry.activity.value)];
    if (telemetry.physicalMotion.valid) ++context.imu[static_cast<uint8_t>(telemetry.physicalMotion.value)];
    ++context.gpsCount[half];
    if (fixAge < gpsFreshMs) ++context.gpsFix[half];
    context.battery = telemetry.batteryPercent;
    if (!raw.heapSamples++) raw.minHeap = raw.maxHeap = heap;
    if (heap < raw.minHeap) raw.minHeap = heap;
    if (heap > raw.maxHeap) raw.maxHeap = heap;
}

void PerformanceEvaluator::observeBattery(int percent, int millivolts) {
    if (!active) return;
    if (percent >= 0 && percent <= 100) raw.percent.add(percent);
    if (millivolts > 0) raw.millivolts.add(millivolts);
}

void PerformanceEvaluator::observeRecords(uint32_t committed, uint32_t dropped, uint32_t unconfirmed) {
    if (!active) return;
    raw.recorded += committed;
    raw.dropped += dropped;
    raw.unconfirmed += unconfirmed;
}

void PerformanceEvaluator::observeScanCycle(uint32_t ms) {
    if (active) { ++raw.scanCycles; raw.cycleMs += ms; }
}

void PerformanceEvaluator::observeScanFailure() {
    if (active) ++raw.scanFailures;
}

void PerformanceEvaluator::observeResultWork(uint32_t us) {
    if (active) { ++raw.resultBatches; raw.resultWorkUs += us; }
}

void PerformanceEvaluator::observeSdSync(uint32_t us) {
    if (active) { ++raw.sdSyncs; raw.sdSyncUs += us; }
}

void PerformanceEvaluator::observeSdError() {
    if (active) ++raw.sdErrors;
}

void PerformanceEvaluator::publish(uint32_t now, EvaluationEnd reason) {
    accountGps(now);
    result = PerformanceEvaluation{};
    if (published < UINT32_MAX) ++published;
    result.sequence = published;
    result.startMs = start;
    result.endMs = now;
    result.profile = profile;
    result.reason = reason;
    result.fullWindow = reason == EvaluationEnd::Duration;
    result.rewardVersion = config.version;
    result.raw = raw;
    auto& output = result.context;
    output.samples = context.count;
    output.batteryPercent = context.battery;
    const auto movement = summarize(context.movement, movementModeCount);
    const auto radio = summarize(context.radio, 3);
    const auto imu = summarize(context.imu, 2);
    if (movement.count) output.movement = static_cast<MovementMode>(movement.index);
    if (radio.count) output.activity.set(static_cast<RadioActivity>(radio.index), now);
    if (imu.count) output.imuMotion.set(static_cast<PhysicalMotion>(imu.index), now);
    const auto speedCount = context.speedCount[0] + context.speedCount[1];
    if (speedCount) output.meanSpeedMph.set((context.speedSum[0] + context.speedSum[1]) / speedCount, now);
    if (result.durationMs()) output.gpsFixFraction.set(unit(float(raw.gpsFixMs) / result.durationMs()), now);
    output.changes = (movement.mixed ? 1 : 0) | (radio.mixed ? 2 : 0) | (imu.mixed ? 4 : 0);
    if (context.gpsCount[0] >= 3 && context.gpsCount[1] >= 3) {
        const float difference = float(context.gpsFix[0]) / context.gpsCount[0] -
                                 float(context.gpsFix[1]) / context.gpsCount[1];
        if (difference > 0.50f || difference < -0.50f) output.changes |= 8;
    }
    if (context.speedCount[0] >= 3 && context.speedCount[1] >= 3) {
        const float difference = context.speedSum[0] / context.speedCount[0] -
                                 context.speedSum[1] / context.speedCount[1];
        if (difference > 6 || difference < -6) output.changes |= 16;
    }
    evaluate(result, config);
    if (result.reward.valid) {
        lastReward = result.reward;
        lastRewardConfidence = result.confidence;
        lastRewardProfile = result.profile;
    }
    if (result.fullWindow) {
        latest = result;
        ++completed;
    }
}

const char* evaluationEndName(EvaluationEnd reason) {
    switch (reason) {
        case EvaluationEnd::Duration: return "full";
        case EvaluationEnd::ProfileChange: return "profile_change";
        case EvaluationEnd::SessionEnd: return "session_end";
        case EvaluationEnd::Interrupted: return "interrupted";
    }
    return "N/A";
}

const char* reliabilityName(ReliabilityConstraint status) {
    switch (status) {
        case ReliabilityConstraint::Passed: return "PASS";
        case ReliabilityConstraint::Failed: return "FAIL";
        case ReliabilityConstraint::Unknown: return "N/A";
    }
    return "N/A";
}
