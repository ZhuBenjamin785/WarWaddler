#include "PerformanceEvaluator.h"

namespace {
using namespace rewardContract;
constexpr uint32_t gpsFreshMs = 5000;
constexpr auto maximumEvidenceGapMs = waddleBrain::criticalForegroundGapMs;
constexpr float minimumEfficiencyCoverage = fraction(coverageBasis);
constexpr float radioUtilizationShare = fraction(radioUtilizationBasis);
constexpr float lateServiceBudget = fraction(lateServiceBasis);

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
    summary.mixed = second >= minimumMatchingContextSamples && contextShareTooHigh(second, total);
    return summary;
}

void evaluate(PerformanceEvaluation& output, const RewardConfig& config) {
    if (output.failure.contains(waddleBrain::FailureType::IndexCapacity)) {
        output.rejection = EvaluationRejection::IndexCapacity;
        return;
    }
    const auto& raw = output.raw;
    const auto duration = output.durationMs();
    const uint32_t presented = raw.recorded + raw.dropped + raw.unconfirmed;
    auto& reliability = output.scores[part(RewardPart::Reliability)];
    if (presented) reliability.set(float(raw.recorded) / presented);
    const bool fault = raw.sdErrors || output.reason == EvaluationEnd::Interrupted;
    if (fault || (reliability.valid && reliability.value < config.minimumReliability)) {
        output.reliability = ReliabilityConstraint::Failed;
    } else if (presented >= config.minimumObservations) output.reliability = ReliabilityConstraint::Passed;

    output.batteryConfidence = (unit(raw.percent.count / 6.0f) + unit(raw.millivolts.count / 6.0f)) / 2;
    if (output.fullWindow && duration && raw.polls >= minimumScoredPolls) {
        const float wifiCoverage = 1 - unit(float(raw.surveyGapMs[unsigned(RadioSource::Wifi)]) / duration);
        const float bleCoverage = 1 - unit(float(raw.surveyGapMs[unsigned(RadioSource::Ble)]) / duration);
        const float adequacy = wifiCoverage < bleCoverage ? wifiCoverage : bleCoverage;
        output.scores[part(RewardPart::Adequacy)].set(adequacy);

        // Peripheral activity is a utilization proxy. Electrical power is unmeasured.
        const float radioDuty = unit(float(raw.radioBusyMs) / duration);
        const float displayDuty = unit(raw.displayFrames * 1000.0f / duration / displayReferenceFps);
        if (output.reliability != ReliabilityConstraint::Unknown) {
            output.efficiencyGate = output.reliability == ReliabilityConstraint::Passed && adequacy >= minimumEfficiencyCoverage;
            const float utilization = radioUtilizationShare * radioDuty + (1 - radioUtilizationShare) * displayDuty;
            output.scores[part(RewardPart::Efficiency)].set(output.efficiencyGate ? 1 - utilization : 0);
        }
        // UART backlog is a subset of excess loop delay. Keep it diagnostic only.
        output.scores[part(RewardPart::Health)].set(1 - unit(raw.stallMs / (duration * lateServiceBudget)));
    }

    for (uint8_t i = 0; i < rewardPartCount; ++i) {
        if (!output.scores[i].valid) continue;
        output.contributors |= 1u << i;
        output.effectiveWeights[i] = rewardWeights[i];
    }
    const bool complete = output.canonicalComposition();
    if (complete) output.confidence = unit(float(presented) / (confidenceObservationScale * config.minimumObservations));
    if (complete && output.reliability == ReliabilityConstraint::Failed) output.reward.set(0);
    else if (complete && output.reliability == ReliabilityConstraint::Passed) output.reward.set(unit(output.weightedReward()));

    output.sufficientEvidence = output.fullWindow && complete && presented >= config.minimumObservations &&
        output.context.samples >= minimumMatchingContextSamples && raw.longestPollGapMs <= maximumEvidenceGapMs &&
        output.confidence >= config.minimumConfidence;
    output.comparable = output.sufficientEvidence && output.context.changes == 0 && output.context.stable();
    output.suitableForLearning = output.comparable && output.reward.valid &&
        output.reliability == ReliabilityConstraint::Passed;
    if (output.fullWindow && complete && output.reward.valid)
        output.outcome = waddleBrain::EvaluationOutcome::CompleteReward;

    if (!output.fullWindow) output.rejection = EvaluationRejection::PartialWindow;
    if (output.reliability == ReliabilityConstraint::Failed) output.rejection = EvaluationRejection::RecordingFailure;
    else if (output.fullWindow) {
        if (presented < config.minimumObservations || (complete && output.confidence < config.minimumConfidence))
            output.rejection = EvaluationRejection::InsufficientRecords;
        else if (!complete) output.rejection = EvaluationRejection::MissingMeasurements;
        else if (raw.longestPollGapMs > maximumEvidenceGapMs) output.rejection = EvaluationRejection::LoopGap;
        else if (!output.comparable) output.rejection = EvaluationRejection::UnstableContext;
        else output.rejection = EvaluationRejection::None;
    }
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
}

uint32_t RewardConfig::compatibilityId() const {
    const RewardConfig canonical;
    return version == canonical.version && windowMs == canonical.windowMs &&
        minimumReliability == canonical.minimumReliability && minimumConfidence == canonical.minimumConfidence &&
        minimumObservations == canonical.minimumObservations ? rewardContract::configurationId : 0;
}

void PerformanceEvaluator::beginSession(uint32_t now, OperatingProfile selected, uint32_t token) {
    sessionToken = token;
    completed = 0;
    published = attempted = 0;
    result = latest = PerformanceEvaluation{};
    lastReward = EvaluationScore{};
    lastRewardConfidence = 0;
    lastRewardProfile = selected;
    fixAge = nmeaAge = UINT32_MAX;
    pollAt = gpsAt = surveyAt = now;
    radioBusy = hasObservedPoll = gpsStateObserved = false;
    for (auto& recent : recentOpportunity) recent = false;
    active = true;
    indexingDegraded = false;
    open(now, selected);
}

bool PerformanceEvaluation::canonicalComposition() const {
    if (rewardVersion != rewardSchemaVersion || contributors != fullRewardComposition) return false;
    for (uint8_t i = 0; i < rewardPartCount; ++i) {
        if (effectiveWeights[i] != rewardWeights[i] || !scores[i].valid ||
            !(scores[i].value >= 0 && scores[i].value <= 1)) return false;
    }
    return true;
}

float PerformanceEvaluation::weightedReward() const {
    float total = 0;
    for (uint8_t i = 0; i < rewardPartCount; ++i) total += rewardWeights[i] * scores[i].value;
    return total;
}

bool PerformanceEvaluation::attributedTerminal() const {
    return reason == EvaluationEnd::TerminalFailure && outcome == waddleBrain::EvaluationOutcome::TerminalFailure &&
        !fullWindow && failure.primary.terminalProfileFault() && profileIndex(profile) < profileCount;
}

bool PerformanceEvaluation::mayLearnTerminal() const {
    return attributedTerminal() && rewardVersion == rewardSchemaVersion && reward.valid && reward.value == 0 &&
        !failure.contains(waddleBrain::FailureType::IndexCapacity) && !contributors && !raw.sdErrors && !raw.unconfirmed && !context.changes && context.stable();
}

void PerformanceEvaluator::open(uint32_t now, OperatingProfile selected) {
    if (attempted < UINT32_MAX) ++attempted;
    start = contextAt = now;
    profile = selected;
    raw = PerformanceMeasurements{};
    context = ContextSamples{};
    perception = EvaluationContext{};
    incident = waddleBrain::FailureSummary{};
}

bool EvaluationContext::stable() const {
    const uint32_t bad = uint32_t(changed) + uncertain;
    return opening.valid() && closing.valid() && opening.index == closing.index &&
        matching >= minimumMatchingContextSamples && !contextShareTooHigh(bad, uint32_t(matching) + bad);
}

void PerformanceEvaluator::setOpeningContext(const waddleBrain::ContextSnapshot& snapshot) {
    perception.opening = perception.closing = snapshot.key();
    perception.openingReasons = perception.closingReasons = snapshot.reasons();
}

uint32_t PerformanceEvaluator::progressMs(uint32_t now) const {
    return active ? smaller(now - start, config.windowMs) : 0;
}

bool PerformanceEvaluator::advance(uint32_t now, const waddleBrain::ContextSnapshot* boundarySnapshot) {
    if (!active || now - start < config.windowMs) return false;
    const uint32_t boundary = start + config.windowMs;
    if (boundarySnapshot) {
        const auto closing = now - boundary <= waddleBrain::contextSampleMs
            ? *boundarySnapshot : waddleBrain::ContextSnapshot{};
        perception.closing = closing.key();
        perception.closingReasons = closing.reasons();
    }
    publish(boundary, EvaluationEnd::Duration);
    // After a long pause, skip wholly unobserved windows without manufacturing evidence.
    const uint32_t next = start + ((now - start) / config.windowMs) * config.windowMs;
    if (next != boundary) {
        fixAge = nmeaAge = UINT32_MAX;
        gpsAt = surveyAt = next;
    }
    open(next, profile);
    const uint32_t elapsed = pollAt - next;
    if (hasObservedPoll && elapsed < config.windowMs) {
        ++raw.polls;
        accountPollSlice(observedPollGap, 0, elapsed, gpsWaitingAtPoll);
    }
    return true;
}

bool PerformanceEvaluator::cut(uint32_t now, EvaluationEnd reason, OperatingProfile next) {
    if (!active) return false;
    const bool emit = now != start || raw.sdErrors || incident.count;
    if (emit) publish(now, reason);
    active = reason == EvaluationEnd::ProfileChange;
    if (active) {
        // Replace a just-opened empty window when the profile changes at its start.
        if (!emit && attempted && attempted < UINT32_MAX) --attempted;
        for (auto& recent : recentOpportunity) recent = false;
        open(now, next);
    }
    return emit;
}

void PerformanceEvaluator::recordFailure(const waddleBrain::FailureObservation& failure, waddleBrain::FailureSafety safety) {
    if (!active) return;
    if (failure.type == waddleBrain::FailureType::IndexCapacity) indexingDegraded = true;
    incident.record(failure, safety);
}

void PerformanceEvaluator::observeGpsStatus(uint32_t now, waddleBrain::GpsEvidence state, uint32_t pollGapMs) {
    using namespace waddleBrain;
    if (!active || (gpsStateObserved && state == gpsState)) return;
    gpsStateObserved = true;
    gpsState = state;
    switch (state) {
        case GpsEvidence::StaleFix: recordFailure(observeFailure(FailureType::GpsReception, now)); break;
        case GpsEvidence::HostDelay: recordFailure(observeFailure(FailureType::GpsService, now, pollGapMs)); break;
        case GpsEvidence::Searching:
        case GpsEvidence::NoReceiverData: recordFailure(observeFailure(FailureType::GpsUnavailable, now)); break;
        case GpsEvidence::FreshFix: break;
    }
}

bool PerformanceEvaluator::terminate(const waddleBrain::FailureObservation& failure,
                                     const waddleBrain::ContextSnapshot& beforeWork) {
    using namespace waddleBrain;
    const uint32_t elapsed = failure.atMs - beforeWork.observedAtMs;
    if (!active || !failure.terminalProfileFault() || beforeWork.observedAtMs - start >= config.windowMs ||
        elapsed > INT32_MAX || (failure.type == FailureType::ProfileDeadline && elapsed != failure.amount)) return false;
    recordFailure(failure, FailureSafety::StopRecording);
    perception.closing = beforeWork.key();
    perception.closingReasons = beforeWork.reasons();
    return cut(failure.atMs, EvaluationEnd::TerminalFailure, profile);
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

void PerformanceEvaluator::accountPollSlice(uint32_t gap, uint32_t afterWindow, uint32_t windowSpan,
                                            bool gpsWaiting) {
    if (gap <= afterWindow) return;
    const auto inWindow = smaller(gap - afterWindow, windowSpan);
    if (inWindow && gap > raw.longestPollGapMs) raw.longestPollGapMs = gap;
    if (gap - afterWindow > loopBudgetMs) {
        const auto stall = smaller(gap - afterWindow - loopBudgetMs, windowSpan);
        raw.stallMs += stall;
        if (gpsWaiting) raw.gpsStallMs += stall;
    }
}

void PerformanceEvaluator::observeLoop(uint32_t now, bool gpsWaiting) {
    if (!active) return;
    observedPollGap = now - pollAt;
    hasObservedPoll = true;
    gpsWaitingAtPoll = gpsWaiting;
    pollAt = now;
    const uint32_t elapsed = now - start;
    const uint32_t span = smaller(elapsed, config.windowMs);
    if (elapsed < config.windowMs) ++raw.polls;
    accountPollSlice(observedPollGap, elapsed - span, span, gpsWaiting);
}

void PerformanceEvaluator::observeContext(uint32_t now, const EnvironmentState& movement,
                                           const TelemetrySnapshot& telemetry, uint32_t heap,
                                           const waddleBrain::ContextSnapshot& snapshot) {
    if (!contextDue(now)) return;
    contextAt = now;
    ++context.count;
    const uint8_t half = now - start >= config.windowMs / 2;
    if (movement.mode != MovementMode::Unknown) ++context.movement[static_cast<uint8_t>(movement.mode)];
    if (movement.gpsValid) {
        ++context.speedCount[half];
        context.speedSum[half] += movement.speedMph;
    }
    if (snapshot.radio.valid()) ++context.radio[static_cast<uint8_t>(snapshot.radio.value)];
    if (telemetry.physicalMotion.valid) ++context.imu[static_cast<uint8_t>(telemetry.physicalMotion.value)];
    perception.closing = snapshot.key();
    perception.closingReasons = snapshot.reasons();
    if (!perception.closing.valid()) ++perception.uncertain;
    else if (perception.closing.index != perception.opening.index) ++perception.changed;
    else ++perception.matching;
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

void PerformanceEvaluator::accountSurvey(uint32_t now) {
    const uint32_t elapsed = now - surveyAt;
    if (elapsed > INT32_MAX) return;
    if (radioBusy) raw.radioBusyMs += elapsed;
    for (uint8_t i = 0; i < surveyRadioCount; ++i) {
        const uint32_t age = surveyAt - lastOpportunity[i];
        const uint32_t covered = recentOpportunity[i] && age < opportunityIntervalMs[i]
            ? smaller(elapsed, opportunityIntervalMs[i] - age) : 0;
        raw.surveyGapMs[i] += elapsed - covered;
        if (now - lastOpportunity[i] >= opportunityIntervalMs[i]) recentOpportunity[i] = false;
    }
    surveyAt = now;
}

void PerformanceEvaluator::startRadio(uint32_t now) {
    if (!active) return;
    accountSurvey(now);
    radioBusy = true;
}

void PerformanceEvaluator::endRadio(uint32_t now, RadioSource source, bool completed) {
    if (!active || !radioBusy) return;
    accountSurvey(now);
    radioBusy = false;
    if (completed) {
        const unsigned i = unsigned(source);
        recentOpportunity[i] = true;
        lastOpportunity[i] = now;
        ++raw.surveyOpportunities[i];
    }
}

void PerformanceEvaluator::observeDisplayFrame() {
    if (active) ++raw.displayFrames;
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
    // An evaluation can close between two foreground polls. Charge the elapsed delay
    // to this window and leave UART attribution to an observed poll.
    const uint32_t sincePoll = now - pollAt;
    if (sincePoll <= INT32_MAX) accountPollSlice(sincePoll, 0, now - start, false);
    accountGps(now);
    accountSurvey(now);
    result = PerformanceEvaluation{};
    result.sessionToken = sessionToken;
    if (published < UINT32_MAX) result.sequence = ++published;
    result.startMs = start;
    result.endMs = now;
    result.profile = profile;
    result.reason = reason;
    result.fullWindow = reason == EvaluationEnd::Duration;
    result.rewardVersion = config.version;
    result.outcomeVersion = waddleBrain::learningOutcomeVersion;
    result.compositionId = rewardContract::compositionId;
    result.configurationId = config.compatibilityId();
    result.raw = raw;
    result.failure = incident;
    if (indexingDegraded && !result.failure.contains(waddleBrain::FailureType::IndexCapacity))
        result.failure.record(waddleBrain::observeFailure(waddleBrain::FailureType::IndexCapacity, start));
    auto& output = result.context;
    output = perception;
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
    output.changes = (movement.mixed ? 1 : 0) | (imu.mixed ? 4 : 0);
    if (output.samples && output.closing.valid() && output.opening.valid() &&
        (output.closing.index != output.opening.index || contextShareTooHigh(output.changed, output.samples)))
        output.changes |= 2;  // Shared context changed. Raw GPS service remains a separate metric.
    if (context.speedCount[0] >= 3 && context.speedCount[1] >= 3) {
        const float difference = context.speedSum[0] / context.speedCount[0] -
                                 context.speedSum[1] / context.speedCount[1];
        if (difference > float(speedShiftMph) || difference < -float(speedShiftMph)) output.changes |= 16;
    }
    using namespace waddleBrain;
    if (reason == EvaluationEnd::TerminalFailure) {
        result.outcome = EvaluationOutcome::TerminalFailure;
        result.rejection = EvaluationRejection::TerminalFailure;
        result.reward.set(0);
        if (!result.mayLearnTerminal()) result.reward = EvaluationScore{};
    } else {
        evaluate(result, config);
        if (raw.longestPollGapMs > maximumEvidenceGapMs)
            result.failure.record(observeFailure(FailureType::ForegroundGap, now, raw.longestPollGapMs));
        if (result.reliability == ReliabilityConstraint::Failed && !raw.sdErrors && (raw.dropped || raw.unconfirmed))
            result.failure.record(observeFailure(FailureType::RecordingLoss, now, raw.dropped + raw.unconfirmed));
        if (result.fullWindow && (result.rejection == EvaluationRejection::InsufficientRecords ||
            result.rejection == EvaluationRejection::MissingMeasurements || result.rejection == EvaluationRejection::UnstableContext))
            result.failure.record(observeFailure(FailureType::InsufficientEvidence, now));
    }
    if (result.reward.valid) {
        lastReward = result.reward;
        lastRewardConfidence = result.confidence;
        lastRewardProfile = result.profile;
    }
    if (result.fullWindow) {
        latest = result;
        if (completed < UINT32_MAX) ++completed;
    }
}

const char* evaluationEndName(EvaluationEnd reason) {
    switch (reason) {
        case EvaluationEnd::Duration: return "full";
        case EvaluationEnd::ProfileChange: return "profile_change";
        case EvaluationEnd::SessionEnd: return "session_end";
        case EvaluationEnd::Interrupted: return "interrupted";
        case EvaluationEnd::TerminalFailure: return "terminal_failure";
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

const char* evaluationRejectionName(EvaluationRejection status) {
    switch (status) {
        case EvaluationRejection::None: return "eligible";
        case EvaluationRejection::PartialWindow: return "partial_window";
        case EvaluationRejection::RecordingFailure: return "recording_failure";
        case EvaluationRejection::InsufficientRecords: return "insufficient_records";
        case EvaluationRejection::MissingMeasurements: return "missing_measurements";
        case EvaluationRejection::LoopGap: return "loop_gap";
        case EvaluationRejection::UnstableContext: return "unstable_context";
        case EvaluationRejection::TerminalFailure: return "terminal_failure";
        case EvaluationRejection::IndexCapacity: return "index_capacity";
    }
    return "N/A";
}
