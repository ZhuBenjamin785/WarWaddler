#include "AutonomousController.h"
#include "DecisionEvidenceCsv.h"

namespace waddleBrain {
const char autonomousCsvHeader[] =
    "session_id,decision_id,event,elapsed_ms,context,previous_profile,recommended_profile,controller_outcome,"
    "selection_type,reason,confidence,economy_reward,economy_count,balanced_reward,balanced_count,"
    "performance_reward,performance_count,dwell_remaining_ms,restricted_profile_mask,requested_profile,"
    "actual_profile,manual_override,safety_fallback,evaluation_id,context_version,exploration_probability,"
    WADDLE_DECISION_COLUMNS "policy_evidence,fallback_reason" WADDLE_ADAPTIVE_COLUMNS "\n";

size_t formatAutonomousEvent(char* output, size_t capacity, const char* session, uint32_t sessionStart,
                             uint32_t now, const char* event, const AutonomousDecision& decision) {
    CsvBuffer csv(output, capacity);
    const auto& proposal = decision.proposal;
    csv.append("%s,%lu,%s,%lu", session, static_cast<unsigned long>(proposal.id), event,
               static_cast<unsigned long>(now - sessionStart));
    if (proposal.context.valid()) csv.append(",%u", unsigned(proposal.context.index));
    else csv.append(",N/A");
    const auto reason = proposal.recommendation.reason;
    const char* selection = reason == RecommendationReason::Exploration ? "exploration"
        : reason == RecommendationReason::Exploitation ? "exploitation" : "fallback";
    csv.append(",%s,%s,%s,%s,%s,%s", profileName(proposal.activeAtIssue),
               decision.hasRecommendation ? profileName(proposal.recommendation.profile) : "N/A",
               autonomousOutcomeName(decision.outcome), decision.hasRecommendation ? selection : "N/A",
               autonomousReasonText(decision.reason),
               decision.hasRecommendation ? shadowConfidenceName(proposal.confidence) : "N/A");
    for (const auto& estimate : proposal.estimates) {
        if (estimate.experiences) csv.append(",%.5f", estimate.estimatedReward);
        else csv.append(",UNTRAINED");
        csv.append(",%lu", static_cast<unsigned long>(estimate.experiences));
    }
    csv.append(",%lu,%u,%s,%s,%u,%u", static_cast<unsigned long>(decision.dwellRemainingMs),
               unsigned(decision.restricted), profileName(decision.requested), profileName(decision.actual),
               unsigned(decision.reason == AutoReason::ManualOverride), unsigned(decision.safetyFallback));
    if (proposal.evaluationId) csv.append(",%lu", static_cast<unsigned long>(proposal.evaluationId));
    else csv.append(",N/A");
    csv.append(",%u,%.3f", unsigned(contextClassificationVersion), proposal.explorationProbability);
    appendDecisionEvidence(csv, proposal);
    return csv.size();
}
}
