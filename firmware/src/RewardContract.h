#pragma once

#include "EnvironmentContext.h"
#include "FailureEvidence.h"
#include "OperatingProfile.h"

enum class RewardPart : uint8_t { Reliability, Adequacy, Efficiency, Health, Count };
constexpr auto rewardPartCount = static_cast<uint8_t>(RewardPart::Count);
constexpr uint16_t rewardSchemaVersion = 2;
constexpr uint8_t fullRewardComposition = (1u << rewardPartCount) - 1;
constexpr uint16_t minimumMatchingContextSamples = 3;
constexpr uint8_t maximumContextDriftPercent = 25;

namespace rewardContract {
constexpr uint16_t scoringRuleRevision = 1, terminalRuleRevision = 1;
constexpr uint32_t windowMs = 60000, loopBudgetMs = 150;
constexpr uint16_t reliabilityBasis = 9800, confidenceBasis = 6000, minimumObservations = 5;
constexpr uint16_t opportunityIntervalMs[] = {9000, 8000}; // Wi-Fi and BLE
constexpr uint16_t coverageBasis = 9000, radioUtilizationBasis = 8000, lateServiceBasis = 500;
constexpr uint16_t displayReferenceFps = 20, minimumScoredPolls = 3, confidenceObservationScale = 2, speedShiftMph = 6;
constexpr uint32_t weightBasis[] = {3500, 3000, 2500, 1000};
constexpr float fraction(uint16_t basis) { return basis / 10000.0f; }
constexpr uint32_t hashWords(const uint32_t* words, const uint32_t* end, uint32_t value = 2166136261u) {
    return words == end ? value : hashWords(words + 1, end, (value ^ *words) * 16777619u);
}
constexpr uint32_t compositionId = hashWords(weightBasis, weightBasis + rewardPartCount);
constexpr uint32_t configurationWords[] = {
    scoringRuleRevision, compositionId, windowMs, reliabilityBasis, confidenceBasis, minimumObservations,
    loopBudgetMs, waddleBrain::criticalForegroundGapMs, opportunityIntervalMs[0], opportunityIntervalMs[1],
    coverageBasis, radioUtilizationBasis, displayReferenceFps, lateServiceBasis, minimumScoredPolls,
    minimumMatchingContextSamples, maximumContextDriftPercent, waddleBrain::contextSampleMs,
    confidenceObservationScale, speedShiftMph, operatingProfileConfigurationVersion, terminalRuleRevision
};
constexpr uint32_t configurationId = hashWords(configurationWords,
    configurationWords + sizeof(configurationWords) / sizeof(configurationWords[0]));
// Format 1 at these reward/context/outcome versions was shipped only with this configuration.
constexpr uint32_t stage8CConfigurationId = 3821574711u;
constexpr uint32_t stage8CCompositionId = 1313270797u;
static_assert(weightBasis[0] + weightBasis[1] + weightBasis[2] + weightBasis[3] == 10000, "Reward weights must sum to one");
}

constexpr float rewardWeights[rewardPartCount] = {
    rewardContract::fraction(rewardContract::weightBasis[0]), rewardContract::fraction(rewardContract::weightBasis[1]),
    rewardContract::fraction(rewardContract::weightBasis[2]), rewardContract::fraction(rewardContract::weightBasis[3])
};

