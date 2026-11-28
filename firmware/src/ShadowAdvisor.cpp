#include "ShadowAdvisor.h"

namespace waddleBrain {
namespace {
bool unitRange(float value) { return value >= 0 && value <= 1; }

ShadowConfidence confidenceFor(const ContextEstimates& state, const Recommendation& selected,
                               const LearningConfig& learning, const ShadowConfig& config) {
    const auto& action = state.actions[profileIndex(selected.profile)];
    if (!state.valid || !action.estimate.experiences) return ShadowConfidence::Untrained;
    if (selected.reason != RecommendationReason::Exploitation || !action.sufficientlyExplored)
        return ShadowConfidence::Low;

    const float coverage = float(state.experiences) / (float(learning.fullConfidenceExperiences) * profileCount);
    const float evidence = state.confidence * (coverage < 1 ? coverage : 1);
    if (evidence >= config.highConfidence) return ShadowConfidence::High;
    if (evidence >= config.moderateConfidence) return ShadowConfidence::Moderate;
    return ShadowConfidence::Low;
}

ShadowReason reasonFor(const ContextEstimates& state, const Recommendation& selected, float similarGap, uint8_t eligible) {
    if (selected.reason == RecommendationReason::InvalidContext) return ShadowReason::ContextUnavailable;
    if (selected.isFallback()) return ShadowReason::InsufficientExperiences;
    const auto& known = state.actions[profileIndex(selected.profile)];
    if (selected.reason == RecommendationReason::Exploration)
        return known.sufficientlyExplored ? ShadowReason::Exploration : ShadowReason::UndertrainedAction;

    for (uint8_t i = 0; i < profileCount; ++i) {
        if ((eligible & (1u << i)) && i != profileIndex(selected.profile) && state.actions[i].sufficientlyExplored &&
            known.estimate.estimatedReward - state.actions[i].estimate.estimatedReward <= similarGap)
            return ShadowReason::SimilarSupportedRewards;
    }
    return ShadowReason::HighestSupportedReward;
}
}

ShadowAdvisor::ShadowAdvisor(const ShadowConfig& requested) : config(requested) {
    const ShadowConfig defaults;
    if (!(config.moderateConfidence > 0) || !unitRange(config.highConfidence) ||
        config.highConfidence <= config.moderateConfidence) {
        config.moderateConfidence = defaults.moderateConfidence;
        config.highConfidence = defaults.highConfidence;
    }
    if (!unitRange(config.similarRewardGap)) config.similarRewardGap = defaults.similarRewardGap;
}

void ShadowAdvisor::count(uint32_t ShadowCounts::*field) {
    if (session.*field < UINT32_MAX) ++(session.*field);
    if (lifetime.*field < UINT32_MAX) ++(lifetime.*field);
}

void ShadowAdvisor::beginSession(uint32_t start) {
    session = ShadowCounts{};
    decision = ShadowDecision{};
    sessionStart = start;
    windowOpen = false;
    sessionActive = true;
}

void ShadowAdvisor::endSession() {
    sessionActive = windowOpen = false;
}

bool ShadowAdvisor::openWindow(uint32_t windowStart, uint32_t now, ContextKey context, OperatingProfile active,
                               LiveLearning& learning) {
    if (!sessionActive || windowOpen || learning.mode() != LearningMode::Shadow || session.total == UINT32_MAX ||
        (decision.id && windowStart - sessionStart <= decision.windowStartMs - sessionStart)) return false;
    decision = makeProfileRecommendation(windowStart, now, context, active, learning, allProfileActions, config);
    count(&ShadowCounts::total);
    decision.id = session.total;
    count(decision.matched ? &ShadowCounts::matched : &ShadowCounts::differed);
    if (decision.recommendation.reason == RecommendationReason::Exploration) count(&ShadowCounts::exploration);
    else if (decision.recommendation.reason == RecommendationReason::Exploitation) count(&ShadowCounts::exploitation);
    else count(&ShadowCounts::fallback);
    changedSamples = 0;
    windowOpen = true;
    return true;
}

ShadowDecision makeProfileRecommendation(uint32_t start, uint32_t now, ContextKey context, OperatingProfile active,
                                         LiveLearning& learning, uint8_t eligible, const ShadowConfig& config) {
    const auto state = learning.engine().estimates(context);
    const auto choice = learning.recommendForDecision(context, eligible);
    const auto& rules = learning.engine().configuration();
    ShadowDecision result;
    result.windowStartMs = start;
    result.issuedAtMs = now;
    result.context = context;
    result.activeAtIssue = active;
    result.recommendation = choice;
    result.reason = reasonFor(state, choice, config.similarRewardGap, eligible);
    result.confidence = confidenceFor(state, choice, rules, config);
    result.validity = ShadowValidity::Current;
    result.explorationProbability = rules.epsilon;
    for (uint8_t i = 0; i < profileCount; ++i) result.estimates[i] = state.actions[i].estimate;
    result.matched = active == choice.profile;
    return result;
}

void ShadowAdvisor::markStale() {
    if (decision.validity == ShadowValidity::Current) {
        decision.validity = ShadowValidity::Stale;
        count(&ShadowCounts::invalidated);
    }
}

bool ShadowAdvisor::observeContext(ContextKey context) {
    if (!windowOpen || decision.validity != ShadowValidity::Current) return false;
    const bool same = context.index == decision.context.index || (!context.valid() && !decision.context.valid());
    if (same) changedSamples = 0;
    else if (++changedSamples >= 3) {
        markStale();
        return true;
    }
    return false;
}

bool ShadowAdvisor::manualTransition(OperatingProfile previous, OperatingProfile next, ContextKey context) {
    if (!windowOpen || decision.validity != ShadowValidity::Current || previous == next ||
        next != decision.recommendation.profile || decision.matched || decision.followed) return false;
    if (context.index != decision.context.index && (context.valid() || decision.context.valid())) return false;
    decision.followed = true;
    count(&ShadowCounts::followed);
    return true;
}

bool ShadowAdvisor::leaveShadowMode() {
    if (!windowOpen || decision.validity != ShadowValidity::Current) return false;
    decision.validity = ShadowValidity::Disabled;
    return true;
}

bool ShadowAdvisor::closeWindow(uint32_t start, uint32_t evaluationId, bool environmentChanged) {
    if (!windowOpen || start != decision.windowStartMs) return false;
    if (environmentChanged) markStale();
    if (decision.validity == ShadowValidity::Current) decision.validity = ShadowValidity::Closed;
    decision.evaluationId = evaluationId;
    windowOpen = false;
    return true;
}

const char* shadowReasonText(ShadowReason reason) {
    switch (reason) {
        case ShadowReason::UndertrainedAction: return "Exploring an undertrained profile";
        case ShadowReason::Exploration: return "Exploring a sampled profile";
        case ShadowReason::HighestSupportedReward: return "Highest supported reward";
        case ShadowReason::SimilarSupportedRewards: return "Similar supported rewards";
        case ShadowReason::InsufficientExperiences: return "Insufficient learning experiences";
        case ShadowReason::ContextUnavailable: return "Environmental context unavailable";
    }
    return "N/A";
}

const char* shadowConfidenceName(ShadowConfidence confidence) {
    switch (confidence) {
        case ShadowConfidence::Untrained: return "Untrained";
        case ShadowConfidence::Low: return "Low";
        case ShadowConfidence::Moderate: return "Moderate";
        case ShadowConfidence::High: return "High";
    }
    return "N/A";
}

const char* shadowValidityName(ShadowValidity validity) {
    switch (validity) {
        case ShadowValidity::Current: return "current";
        case ShadowValidity::Stale: return "stale";
        case ShadowValidity::Disabled: return "disabled";
        case ShadowValidity::Closed: return "closed";
    }
    return "N/A";
}
}
