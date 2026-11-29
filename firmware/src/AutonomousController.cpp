#include "AutonomousController.h"

namespace waddleBrain {
AutonomousController::AutonomousController(const AutonomousConfig& requested) : config(requested) {
    const AutonomousConfig defaults;
    if (!config.dwellMs) config.dwellMs = defaults.dwellMs;
    if (!config.requestTimeoutMs) config.requestTimeoutMs = defaults.requestTimeoutMs;
    if (!config.recentFailureMs) config.recentFailureMs = defaults.recentFailureMs;
    if (config.recoveryMs < config.recentFailureMs) config.recoveryMs = config.recentFailureMs;
    if (!config.repeatedFailures) config.repeatedFailures = defaults.repeatedFailures;
    if (!(config.minimumImprovement >= 0 && config.minimumImprovement <= 1))
        config.minimumImprovement = defaults.minimumImprovement;
}

void AutonomousController::beginSession(uint32_t now, uint32_t profileSince) {
    current = AutonomousDecision{};
    statistics = AutonomousCounts{};
    sessionStart = now;
    lastTransition = profileSince;
    nextId = lastFailureId = 0;
    sawWindow = recordingFault = safetyAttempted = false;
    activeSession = true;
}

void AutonomousController::endSession() {
    if (pending()) {
        current.outcome = AutoOutcome::Cancelled;
        current.reason = AutoReason::SessionEnded;
    }
    activeSession = false;
}

uint32_t AutonomousController::dwellRemaining(uint32_t now) const {
    const auto elapsed = now - lastTransition;
    return elapsed >= config.dwellMs ? 0 : config.dwellMs - elapsed;
}

uint8_t AutonomousController::restrictedProfiles(uint32_t now) const {
    uint8_t mask = 0;
    for (uint8_t i = 0; i < profileCount; ++i) {
        const auto& failure = failures[i];
        const uint32_t duration = failure.count >= config.repeatedFailures ? config.recoveryMs : config.recentFailureMs;
        if (failure.count && now - failure.at < duration) mask |= 1u << i;
    }
    return mask;
}

void AutonomousController::expireFailureHistory(uint32_t now) {
    for (auto& failure : failures) {
        if (failure.count && now - failure.at >= config.recoveryMs) failure = Failure{};
    }
}

bool AutonomousController::observeFailure(const PerformanceEvaluation& evaluation) {
    if (!activeSession || !evaluation.attributedTerminal() || evaluation.raw.sdErrors ||
        evaluation.sequence <= lastFailureId) return false;
    lastFailureId = evaluation.sequence;
    auto& failure = failures[profileIndex(evaluation.profile)];
    if (evaluation.endMs - failure.at >= config.recoveryMs) failure.count = 0;
    if (failure.count < UINT8_MAX) ++failure.count;
    failure.at = evaluation.endMs;
    safetyAttempted = false;
    return true;
}

bool AutonomousController::needsSafetyFallback(uint32_t now, OperatingProfile active) const {
    return running() && !recordingFault && !pending() && !safetyAttempted &&
        (restrictedProfiles(now) & profileAction(active));
}

void AutonomousController::block(AutoReason reason) {
    current.outcome = AutoOutcome::Blocked;
    current.reason = reason;
    ++statistics.blocked;
}

bool AutonomousController::consider(const ShadowDecision& proposal, uint32_t now, uint8_t available, bool manualPending,
                                     bool safetyOnly) {
    if (!running() || recordingFault || pending() || nextId == UINT32_MAX) return false;
    if (safetyOnly && !needsSafetyFallback(now, proposal.activeAtIssue)) return false;
    if (!safetyOnly && sawWindow && proposal.windowStartMs - sessionStart <= lastWindow - sessionStart) return false;
    lastWindow = proposal.windowStartMs;
    sawWindow = true;

    current = AutonomousDecision{};
    current.proposal = proposal;
    current.hasRecommendation = true;
    current.proposal.id = ++nextId;
    current.actual = proposal.activeAtIssue;
    current.evaluationWindow = proposal.windowStartMs;
    current.dwellRemainingMs = dwellRemaining(now);
    current.restricted = restrictedProfiles(now);
    ++statistics.decisions;
    if (manualPending) {
        block(AutoReason::Busy);
        return true;
    }
    const uint8_t eligible = available & ~current.restricted & allProfileActions;
    current.safetyFallback = (current.restricted & profileAction(current.actual)) != 0;
    auto target = proposal.recommendation.profile;
    if (current.safetyFallback) {
        safetyAttempted = true;
        // The conservative preset is a candidate only if it is available and unrestricted.
        target = defaultProfile;
        if (!(eligible & profileAction(target))) {
            current.outcome = AutoOutcome::ManualControl;
            current.reason = AutoReason::NoSafeProfile;
            enabled = false;
            ++statistics.blocked;
            return true;
        }
    } else if (proposal.validity != ShadowValidity::Current || now - proposal.issuedAtMs >= config.requestTimeoutMs ||
               (!proposal.context.valid() && (!proposal.recommendation.isFallback() || target != defaultProfile))) {
        block(AutoReason::Stale);
        return true;
    }
    if (!(eligible & profileAction(target))) {
        block(eligible ? AutoReason::Restricted : AutoReason::NoSafeProfile);
        if (!eligible) {
            current.outcome = AutoOutcome::ManualControl;
            enabled = false;
        }
        return true;
    }
    if (target == current.actual) {
        current.reason = AutoReason::AlreadyActive;
        return true;
    }
    if (!current.safetyFallback && current.dwellRemainingMs) {
        block(AutoReason::Dwell);
        return true;
    }
    if (!current.safetyFallback && proposal.recommendation.reason == RecommendationReason::Exploitation) {
        const auto utilityFor = [&](OperatingProfile profile) -> float {
            const auto index = profileIndex(profile);
            if (index >= profileCount) return -1;
            const float policyUtility = proposal.recommendation.decisionUtility[index];
            const auto& history = proposal.estimates[index];
            if (policyUtility >= 0) return policyUtility;
            return history.experiences ? history.estimatedReward : -1;
        };
        const float targetUtility = utilityFor(target);
        const float actualUtility = utilityFor(current.actual);
        if (targetUtility < 0 || (actualUtility >= 0 && !(targetUtility - actualUtility > config.minimumImprovement))) {
            block(AutoReason::InsufficientImprovement);
            return true;
        }
    }
    current.requested = target;
    current.outcome = AutoOutcome::Queued;
    current.reason = current.safetyFallback ? AutoReason::ReliabilityFallback
        : proposal.recommendation.reason == RecommendationReason::Exploration ? AutoReason::Exploring
        : proposal.recommendation.reason == RecommendationReason::Exploitation ? AutoReason::Exploiting
        : AutoReason::ConservativeFallback;
    return true;
}

void AutonomousController::requestResult(bool accepted) {
    if (pending() && !accepted) block(AutoReason::RequestRejected);
}

bool AutonomousController::validatePending(uint32_t now, ContextKey context, OperatingProfile requested,
                                           uint8_t available) {
    if (!pending()) return false;
    current.restricted = restrictedProfiles(now);
    if (!running() || recordingFault) block(recordingFault ? AutoReason::RecordingFault : AutoReason::ModeExit);
    else if (requested != current.requested) block(AutoReason::RequestRejected);
    else if (!(profileAction(requested) & available & ~current.restricted)) block(AutoReason::Restricted);
    else if (now - current.proposal.issuedAtMs >= config.requestTimeoutMs) block(AutoReason::RequestExpired);
    else if (!current.safetyFallback && context.index != current.proposal.context.index &&
             (context.valid() || current.proposal.context.valid())) block(AutoReason::Stale);
    else return true;
    return false;
}

void AutonomousController::transitionApplied(uint32_t now, OperatingProfile actual, uint32_t newWindow) {
    if (!pending()) return;
    current.actual = actual;
    if (actual != current.requested) {
        block(AutoReason::RequestRejected);
        return;
    }
    noteActualTransition(now);
    current.evaluationWindow = newWindow;
    current.proposal.evaluationId = 0;
    current.outcome = AutoOutcome::Applied;
    current.reason = AutoReason::TransitionApplied;
    ++statistics.applied;
}

bool AutonomousController::linkEvaluation(uint32_t start, uint32_t id) {
    if (!current.proposal.id || current.proposal.evaluationId || pending() || start != current.evaluationWindow) return false;
    current.proposal.evaluationId = id;
    return true;
}

bool AutonomousController::leave(uint32_t now, OperatingProfile active, AutoReason why) {
    if (!enabled) return false;
    if (why != AutoReason::SessionEnded) enabled = false;
    if (why == AutoReason::ManualOverride) ++statistics.overrides;
    const bool queued = pending();
    if (!activeSession || (why == AutoReason::SessionEnded && !queued)) return false;
    if (!current.proposal.id || (!queued && why != AutoReason::SessionEnded)) {
        current = AutonomousDecision{};
        current.proposal.id = ++nextId;
        current.proposal.issuedAtMs = now;
        current.proposal.windowStartMs = now;
        current.proposal.activeAtIssue = active;
        current.evaluationWindow = now;
    }
    current.actual = active;
    current.outcome = queued ? AutoOutcome::Cancelled : AutoOutcome::ManualControl;
    current.reason = why;
    return true;
}

const char* autonomousReasonText(AutoReason reason) {
    switch (reason) {
        case AutoReason::Waiting: return "Waiting for next window";
        case AutoReason::Exploring: return "Exploring a profile";
        case AutoReason::Exploiting: return "Highest supported reward";
        case AutoReason::ConservativeFallback: return "Conservative Balanced fallback";
        case AutoReason::AlreadyActive: return "Suggested profile already active";
        case AutoReason::Dwell: return "Holding profile for dwell time";
        case AutoReason::InsufficientImprovement: return "Expected gain below threshold";
        case AutoReason::Restricted: return "Profile temporarily restricted";
        case AutoReason::Stale: return "Recommendation context changed";
        case AutoReason::Busy: return "Manual request pending";
        case AutoReason::RequestRejected: return "Transition request rejected";
        case AutoReason::RequestExpired: return "Safe boundary wait expired";
        case AutoReason::TransitionApplied: return "Transition successfully applied";
        case AutoReason::ManualOverride: return "Manual override";
        case AutoReason::ModeExit: return "Autonomous mode exited";
        case AutoReason::SessionEnded: return "Waddle ended";
        case AutoReason::RecordingFault: return "Recording fault: manual control";
        case AutoReason::ServiceDeadline: return "Profile service deadline: manual control";
        case AutoReason::NoSafeProfile: return "No safe automatic profile";
        case AutoReason::ReliabilityFallback: return "Recording reliability protection";
    }
    return "N/A";
}

const char* autonomousOutcomeName(AutoOutcome outcome) {
    switch (outcome) {
        case AutoOutcome::Held: return "held";
        case AutoOutcome::Queued: return "queued";
        case AutoOutcome::Applied: return "applied";
        case AutoOutcome::Blocked: return "blocked";
        case AutoOutcome::Cancelled: return "cancelled";
        case AutoOutcome::ManualControl: return "manual_control";
    }
    return "N/A";
}
}
