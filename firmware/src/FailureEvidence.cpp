#include "FailureEvidence.h"

namespace waddleBrain {
namespace {
unsigned priority(const FailureObservation& event) {
    if (event.terminalProfileFault()) return 5;
    if (event.type == FailureType::StorageIo || event.type == FailureType::CardRemoved) return 4;
    if (event.type == FailureType::UserStop || event.type == FailureType::RadiosUnavailable) return 3;
    if (event.attribution == FailureAttribution::Unknown || event.attribution == FailureAttribution::Suspected) return 2;
    return event.type != FailureType::None;
}
}

bool FailureObservation::terminalProfileFault() const {
    return attribution == FailureAttribution::ConfirmedForProfile && evidence == FailureEvidence::Isolated &&
        !duringTransition && (type == FailureType::ProfileDeadline || type == FailureType::InternalQueue);
}

FailureObservation observeFailure(FailureType type, uint32_t at, uint32_t amount, bool transition) {
    FailureObservation event;
    event.type = type;
    event.atMs = at;
    event.amount = amount;
    event.duringTransition = transition;
    if (type == FailureType::None) return event;
    event.evidence = FailureEvidence::Observed;
    event.attribution = FailureAttribution::Unknown;
    switch (type) {
        case FailureType::CardRemoved: // Call only from a trusted, independent removal observation.
            event.attribution = FailureAttribution::External;
            event.evidence = FailureEvidence::Direct;
            break;
        case FailureType::GpsReception:
            event.attribution = FailureAttribution::Environmental;
            break;
        case FailureType::UserStop:
            event.attribution = FailureAttribution::User;
            event.evidence = FailureEvidence::Direct;
            break;
        case FailureType::GpsUnavailable:
        case FailureType::InsufficientEvidence:
            event.attribution = FailureAttribution::Insufficient;
            break;
        case FailureType::GpsService:
        case FailureType::RadioBuffer:
        case FailureType::IndexCapacity:
        case FailureType::StorageIo:
            event.evidence = FailureEvidence::Direct;
            break;
        default: break;
    }
    return event;
}

FailureObservation observeScopedFailure(FailureType type, uint32_t at, uint32_t amount, const ProfileWorkEvidence& work) {
    auto event = observeFailure(type, at, amount, work.duringTransition);
    event.detail = work.scheduleAgeMs;
    const bool ownedSchedule = work.activeIntervalMs && work.activeIntervalMs < work.baselineIntervalMs &&
        work.scheduleAgeMs >= work.activeIntervalMs && work.scheduleAgeMs < work.baselineIntervalMs;
    if (!ownedSchedule || work.duringTransition ||
        (type != FailureType::ProfileDeadline && type != FailureType::InternalQueue)) return event;
    event.attribution = FailureAttribution::Suspected;
    if (work.isolated && ((type == FailureType::ProfileDeadline && amount == work.durationMs &&
                           work.durationMs > criticalForegroundGapMs) ||
                          (type == FailureType::InternalQueue && amount && work.durationMs > criticalForegroundGapMs))) {
        event.attribution = FailureAttribution::ConfirmedForProfile;
        event.evidence = FailureEvidence::Isolated;
    }
    return event;
}

void FailureSummary::markSafety(FailureSafety action) {
    if (action > safety) safety = action;
}

void FailureSummary::record(const FailureObservation& observation, FailureSafety action) {
    markSafety(action);
    const unsigned index = unsigned(observation.type);
    if (!index || index > unsigned(FailureType::InternalQueue)) return;
    types |= 1u << (index - 1);
    if (count < UINT16_MAX) ++count;
    if (priority(observation) > priority(primary)) primary = observation;
}

const char* failureTypeName(FailureType type) {
    static constexpr const char* names[] = {
        "none", "storage_io", "card_removed", "radio_buffer", "index_capacity", "identifier", "wifi_scan",
        "ble_scan", "radios_unavailable", "gps_reception", "gps_unavailable", "gps_service", "foreground_gap",
        "profile_transition", "user_stop", "insufficient_evidence", "recording_loss", "profile_deadline", "internal_queue"
    };
    return unsigned(type) <= unsigned(FailureType::InternalQueue) ? names[unsigned(type)] : "unknown";
}
const char* failureAttributionName(FailureAttribution classification) {
    static constexpr const char* names[] = {"none", "confirmed_profile", "suspected_profile", "external",
        "environmental", "user", "insufficient", "unknown"};
    return unsigned(classification) <= unsigned(FailureAttribution::Unknown) ? names[unsigned(classification)] : "unknown";
}
const char* failureEvidenceName(FailureEvidence level) {
    static constexpr const char* names[] = {"none", "observed", "direct", "isolated"};
    return unsigned(level) <= unsigned(FailureEvidence::Isolated) ? names[unsigned(level)] : "none";
}
const char* failureSafetyName(FailureSafety safety) {
    static constexpr const char* names[] = {"none", "suspend_autonomy", "stop_recording", "stop_and_cooldown"};
    return unsigned(safety) <= unsigned(FailureSafety::StopAndCooldown) ? names[unsigned(safety)] : "none";
}
const char* evaluationOutcomeName(EvaluationOutcome outcome) {
    static constexpr const char* names[] = {"unscored", "complete_v2", "terminal_failure"};
    return unsigned(outcome) <= unsigned(EvaluationOutcome::TerminalFailure) ? names[unsigned(outcome)] : "unscored";
}
}
