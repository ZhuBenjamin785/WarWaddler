#include "ShadowAdvisor.h"
#include "CsvBuffer.h"

namespace waddleBrain {
namespace {
const char* eventName(ShadowEvent event) {
    switch (event) {
        case ShadowEvent::Decision: return "decision";
        case ShadowEvent::ContextStale: return "context_stale";
        case ShadowEvent::Followed: return "followed";
        case ShadowEvent::ModeExit: return "mode_exit";
        case ShadowEvent::EvaluationClosed: return "evaluation_closed";
    }
    return "unknown";
}

const char* selectionName(RecommendationReason reason) {
    if (reason == RecommendationReason::Exploration) return "exploration";
    if (reason == RecommendationReason::Exploitation) return "exploitation";
    return "fallback";
}
}

const char shadowCsvHeader[] =
    "session_id,decision_id,event,elapsed_ms,window_start_ms,evaluation_id,context,"
    "active_profile,active_at_decision,recommended_profile,selection_type,selection_reason,confidence,"
    "economy_reward,economy_count,balanced_reward,balanced_count,performance_reward,performance_count,"
    "exploration_probability,validity,matched_at_decision,followed_manually\n";

size_t formatShadowEvent(char* output, size_t capacity, const char* session, uint32_t sessionStart,
                         uint32_t eventMs, ShadowEvent event, const ShadowDecision& decision,
                         OperatingProfile activeProfile) {
    CsvBuffer csv(output, capacity);
    csv.append("%s,%lu,%s,%lu,%lu", session, static_cast<unsigned long>(decision.id), eventName(event),
               static_cast<unsigned long>(eventMs - sessionStart),
               static_cast<unsigned long>(decision.windowStartMs - sessionStart));
    if (decision.evaluationId) csv.append(",%lu", static_cast<unsigned long>(decision.evaluationId));
    else csv.append(",N/A");
    if (decision.context.valid()) csv.append(",%u", unsigned(decision.context.index));
    else csv.append(",N/A");
    csv.append(",%s,%s,%s,%s,%s,%s", profileName(activeProfile), profileName(decision.activeAtIssue),
               profileName(decision.recommendation.profile), selectionName(decision.recommendation.reason),
               shadowReasonText(decision.reason), shadowConfidenceName(decision.confidence));
    for (const auto& estimate : decision.estimates) {
        if (estimate.experiences) csv.append(",%.5f", estimate.estimatedReward);
        else csv.append(",UNTRAINED");
        csv.append(",%lu", static_cast<unsigned long>(estimate.experiences));
    }
    csv.append(",%.3f,%s,%u,%u\n", decision.explorationProbability, shadowValidityName(decision.validity),
               unsigned(decision.matched), unsigned(decision.followed));
    return csv.size();
}
}
