#pragma once

#include "PerformanceEvaluator.h"

namespace waddleBrain {
constexpr uint16_t contextClassificationVersion = 1, learningAlgorithmVersion = 1;
constexpr uint8_t movementCategories = 4, radioCategories = 3, batteryCategories = 3, gpsCategories = 3;
constexpr uint16_t contextCount = movementCategories * radioCategories * batteryCategories * gpsCategories;
constexpr uint16_t contextActionCount = contextCount * profileCount;
constexpr uint8_t allProfileActions = (1u << profileCount) - 1;
constexpr uint8_t profileAction(OperatingProfile profile) {
    return profileIndex(profile) < profileCount ? 1u << profileIndex(profile) : 0;
}

struct ContextInput {
    MovementMode movement = MovementMode::Unknown;
    Measurement<RadioActivity> radioActivity;
    Measurement<uint32_t> batteryPercent;
    Measurement<float> gpsFixFraction;  // A known receiver's valid-fix fraction, from 0 to 1.
};

struct ContextKey {
    constexpr ContextKey() : index(contextCount) {}
    explicit constexpr ContextKey(uint16_t index) : index(index) {}
    constexpr bool valid() const { return index < contextCount; }
    uint16_t index;
};

struct LearningConfig {
    uint16_t rewardVersion = RewardConfig{}.version;
    uint8_t lowBatteryBelow = 25, highBatteryAbove = 60;
    float moderateGpsFrom = 0.50f, goodGpsFrom = 0.80f;
    float epsilon = 0.20f;
    uint32_t minimumActionExperiences = 3;
    uint32_t fullConfidenceExperiences = 20;  // Per action.
    float fullConfidenceGap = 0.15f;
};

struct LearningEntry {
    float estimatedReward = 0;
    uint32_t experiences = 0;
    bool update(float normalizedReward);
};

struct ActionEstimate {
    LearningEntry estimate;
    bool sufficientlyExplored = false;
};

struct ContextEstimates {
    ActionEstimate actions[profileCount]{};
    uint64_t experiences = 0;
    float rewardGap = 0;  // Difference between the two highest sampled estimates.
    bool gapAvailable = false;
    float confidence = 0;  // Experience and separation indicator, not a probability.
    bool valid = false;
};

struct LearningStatistics {
    uint32_t experiences = 0, rejected = 0, reliabilityFailures = 0;
    uint16_t exploredContexts = 0, exploredActions = 0;
    uint32_t explorationRecommendations = 0, exploitationRecommendations = 0;
    float contextCoverage() const { return float(exploredContexts) / contextCount; }
    float actionCoverage() const { return float(exploredActions) / contextActionCount; }
};

enum class FailureAttribution : uint8_t { Unconfirmed, ConfirmedForProfile };
enum class ExperienceResult : uint8_t {
    Learned, ReliabilityFailureRecorded, IncompatibleReward, InvalidContext, InvalidProfile,
    Inconclusive, UnconfirmedFailure, InvalidReward, CounterSaturated
};

enum class RecommendationReason : uint8_t { InvalidContext, ColdStart, InsufficientEvidence, Exploration, Exploitation };

struct Recommendation {
    OperatingProfile profile = defaultProfile;
    RecommendationReason reason = RecommendationReason::ColdStart;
    float confidence = 0;
    bool isFallback() const {
        return reason != RecommendationReason::Exploration && reason != RecommendationReason::Exploitation;
    }
};

class LearningEngine {
public:
    explicit LearningEngine(const LearningConfig& config = {}, uint32_t seed = 1);

    const LearningConfig& configuration() const { return config; }
    ContextKey classify(const ContextInput& input) const;
    ContextKey classifyEvaluation(const PerformanceEvaluation& evaluation) const;
    ExperienceResult submit(const PerformanceEvaluation& evaluation,
                            FailureAttribution attribution = FailureAttribution::Unconfirmed);
    ContextEstimates estimates(ContextKey context) const;
    Recommendation recommend(ContextKey context, uint8_t eligible = allProfileActions, bool exploreCold = false);
    const LearningStatistics& statistics() const { return stats; }
    void reset();
    bool restore(const LearningEntry (&stored)[contextActionCount], const LearningStatistics& statistics);
    void seed(uint32_t state);

    const LearningEntry* inspect(ContextKey context, OperatingProfile action) const;
    const LearningEntry (&table() const)[contextActionCount] { return entries; }
    static constexpr size_t tableBytes() { return contextActionCount * sizeof(LearningEntry); }

private:
    LearningConfig config;
    LearningEntry entries[contextActionCount]{};
    LearningStatistics stats;
    uint32_t randomState = 1;

    ExperienceResult reject(ExperienceResult reason);
    uint32_t nextRandom();
    OperatingProfile explore(ContextKey context, uint8_t eligible);
};

static_assert(contextCount == 108 && contextActionCount == 324, "Unexpected bandit table dimensions");
static_assert(sizeof(LearningEntry) == 8 && LearningEngine::tableBytes() == 2592, "Bandit table must fit in 2.53 KiB");
}
