#pragma once
#include "CsvBuffer.h"
#include "ShadowAdvisor.h"

#define WADDLE_EVIDENCE_COLUMNS(prefix) \
    prefix "_measured," prefix "_outings," prefix "_largest_outing," prefix "_utility_sd," \
    prefix "_strength," prefix "_uncertainty," prefix "_bonus," prefix "_decision_score,"

#define WADDLE_DECISION_COLUMNS \
    "evidence_version,eligible_profile_mask,probe_kind," \
    WADDLE_EVIDENCE_COLUMNS("economy") WADDLE_EVIDENCE_COLUMNS("balanced") WADDLE_EVIDENCE_COLUMNS("performance")

#define WADDLE_RECENT_COLUMNS(prefix) \
    "," prefix "_adaptive_utility," prefix "_utility_delta," prefix "_recent_effective," prefix "_recent_sd," \
    prefix "_evidence_age," prefix "_recent_strength," prefix "_recent_radius," prefix "_adaptive_origin," prefix "_policy_utility"

#define WADDLE_ADAPTIVE_COLUMNS \
    WADDLE_RECENT_COLUMNS("economy") WADDLE_RECENT_COLUMNS("balanced") WADDLE_RECENT_COLUMNS("performance")

namespace waddleBrain {
void appendDecisionEvidence(CsvBuffer& csv, const ShadowDecision& proposal);
}

