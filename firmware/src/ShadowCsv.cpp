#include "DecisionEvidenceCsv.h"
#include <math.h>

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
    "exploration_probability,validity,matched_at_decision,followed_manually,context_version,"
    WADDLE_DECISION_COLUMNS "policy_evidence,fallback_reason" WADDLE_ADAPTIVE_COLUMNS "\n";

void appendDecisionEvidence(CsvBuffer& csv, const ShadowDecision& proposal) {
    const auto& selected = proposal.recommendation;
    constexpr const char* probes[] = {"none", "random", "coverage", "uncertainty", "stale"};
    csv.append(",2,%u,%s", unsigned(selected.eligible), probes[unsigned(selected.probe)]);
    for (uint8_t i = 0; i < profileCount; ++i) {
        const auto& entry = proposal.estimates[i];
        csv.append(",%lu,%lu,%lu", static_cast<unsigned long>(entry.measured), static_cast<unsigned long>(entry.outings),
                   static_cast<unsigned long>(entry.largestOuting));
        const auto variance = entry.variance();
        if (variance >= 0) csv.append(",%.5f", sqrtf(variance));
        else csv.append(",N/A");
        csv.append(",%s", evidenceStrengthName(entry.strength()));
        if (entry.experiences) csv.append(",%.5f", entry.uncertainty());
        else csv.append(",N/A");
        if (selected.decisionScore[i] >= 0) csv.append(",%.5f,%.5f", selected.bonus[i], selected.decisionScore[i]);
        else csv.append(",N/A,N/A");
    }
    csv.append(",%s,%s", evidenceStrengthName(selected.strength),
               selected.isFallback() ? shadowReasonText(proposal.reason) : "N/A");
    for (uint8_t i = 0; i < profileCount; ++i) {
        const auto& entry = proposal.estimates[i];
        const auto& adaptive = entry.adaptive;
        if (adaptive.samples) {
            csv.append(",%.5f,%+.5f,%.3f", adaptive.mean, adaptive.mean - entry.estimatedReward, adaptive.effective());
            if (adaptive.samples > 1) csv.append(",%.5f", sqrtf(adaptive.variance()));
            else csv.append(",N/A");
            csv.append(",%u,%s,%.5f,observed", unsigned(adaptive.age),
                       evidenceStrengthName(adaptive.strength(false)), adaptive.uncertainty());
        } else {
            csv.append(",N/A,N/A,N/A,N/A,N/A,%s,N/A,%s", entry.experiences ? "Limited" : "Unknown",
                       entry.experiences ? "lifetime prior" : "unobserved");
        }
        if (selected.decisionUtility[i] >= 0) csv.append(",%.5f", selected.decisionUtility[i]);
        else csv.append(",N/A");
    }
    csv.append("\n");
}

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
    csv.append(",%.3f,%s,%u,%u,%u", decision.explorationProbability, shadowValidityName(decision.validity),
               unsigned(decision.matched), unsigned(decision.followed), unsigned(contextClassificationVersion));
    appendDecisionEvidence(csv, decision);
    return csv.size();
}
}
