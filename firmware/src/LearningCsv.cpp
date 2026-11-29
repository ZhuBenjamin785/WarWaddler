#include "LiveLearning.h"
#include "CsvBuffer.h"

namespace waddleBrain {
namespace {
void appendContext(CsvBuffer& csv, ContextKey context) {
    if (context.valid()) csv.append(",%u", unsigned(context.index));
    else csv.append(",N/A");
}
}

const char learningCsvHeader[] =
    "session_id,evaluation_id,elapsed_ms,evaluation_start_ms,operating_profile,mode_at_end,"
    "start_context,evaluated_context,outcome,reason,window_end_reason,reward,confidence,reward_version,reliability_constraint,context_version,outcome_version,evaluation_outcome,failure_attribution,reward_composition_id,evaluator_config_id,session_token\n";

size_t formatLearningEvent(char* output, size_t capacity, const char* session, uint32_t sessionStart,
                           const LearningEvent& event) {
    CsvBuffer csv(output, capacity);
    csv.append("%s,%lu,%lu,%lu,%s,%s", session, static_cast<unsigned long>(event.evaluationId),
               static_cast<unsigned long>(event.endMs - sessionStart),
               static_cast<unsigned long>(event.startMs - sessionStart), profileName(event.profile),
               learningModeName(event.mode));
    appendContext(csv, event.startContext);
    appendContext(csv, event.evaluatedContext);
    const char* outcome = event.decision == LearningDecision::Accepted ? "accepted"
        : event.decision == LearningDecision::Negative ? "negative" : "rejected";
    csv.append(",%s,%s,%s", outcome, learningDecisionName(event.decision), evaluationEndName(event.endReason));
    if (event.reward.valid) csv.append(",%.5f", event.reward.value);
    else csv.append(",N/A");
    csv.append(",%.5f,%u,%s,%u,%u,%s,%s,%lu,%lu,%lu\n", event.confidence, unsigned(event.rewardVersion),
               reliabilityName(event.reliability), unsigned(contextClassificationVersion), unsigned(event.outcomeVersion),
               evaluationOutcomeName(event.evaluatedOutcome), failureAttributionName(event.attribution),
               static_cast<unsigned long>(event.compositionId), static_cast<unsigned long>(event.configurationId),
               static_cast<unsigned long>(event.sessionToken));
    return csv.size();
}
}
