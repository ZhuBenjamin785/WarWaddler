#pragma once

#include "PerformanceEvaluator.h"

namespace waddleBrain {
// This header field versions compatibility of the learned outcome semantics.
constexpr uint16_t learningAlgorithmVersion = learningOutcomeVersion;
constexpr uint16_t contextActionCount = contextCount * profileCount;
constexpr uint8_t allProfileActions = (1u << profileCount) - 1;
constexpr uint8_t profileAction(OperatingProfile profile) {
    return profileIndex(profile) < profileCount ? 1u << profileIndex(profile) : 0;
}

constexpr float adaptiveLearningRate = .12f;
constexpr uint16_t reexploreAfter = 60, restoredEvidenceAge = 16;

struct LearningConfig {
    float epsilon = 0.20f;
    uint32_t minimumActionExperiences = 3;
#ifdef WADDLEBRAIN_NATIVE_TESTS
    float learningRate = adaptiveLearningRate;
    uint16_t staleAfter = reexploreAfter;
    bool lifetimePolicy = false, boost = false;
#endif
};

enum class EvidenceStrength : uint8_t { Unknown, Limited, Developing, Established };
const char* evidenceStrengthName(EvidenceStrength value);

struct AdaptiveEvidence {
    float mean = 0, moment = 0, weightSquares = 0, outingSquares = 0;
    float outingWeight = 0;
    uint16_t age = 0;
    uint8_t samples = 0;

    void update(float utility, bool newOuting, float alpha = adaptiveLearningRate);
    void advance(uint32_t opportunities);
    bool valid(uint32_t measured) const;
    float variance() const;
    float effective() const;
    float uncertainty() const;
    EvidenceStrength strength(bool prior) const;
};

struct LearningEntry {
    float estimatedReward = 0;
    uint32_t experiences = 0;
    float measuredMean = 0, m2 = 0;  // All outcomes since format 3 measurement began.
    uint32_t measured = 0, outings = 0, largestOuting = 0, currentOuting = 0;
    AdaptiveEvidence adaptive;
    bool update(float normalizedReward, float alpha = adaptiveLearningRate);
    bool valid() const;
    float variance() const;
    float uncertainty() const;
    EvidenceStrength strength() const;
    float decisionUtility(uint32_t minimum = 3) const;
    bool decisionReady(uint32_t minimum = 3) const;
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

enum class ExperienceResult : uint8_t {
    Learned, ReliabilityFailureRecorded, IncompatibleReward, InvalidContext, InvalidProfile,
    Inconclusive, UnconfirmedFailure, InvalidReward, CounterSaturated, IncompatibleComposition,
    IncompatibleConfiguration, IncompatibleOutcome, Incomplete, ContextChanged, ExternalFailure
};

ExperienceResult validateLearningExperience(const PerformanceEvaluation& evaluation, ContextKey frozen);

enum class RecommendationReason : uint8_t { InvalidContext, ColdStart, InsufficientEvidence, Exploration, Exploitation };

enum class ExplorationKind : uint8_t { None, Random, Coverage, Uncertainty, Stale };

struct Recommendation {
    OperatingProfile profile = defaultProfile;
    RecommendationReason reason = RecommendationReason::ColdStart;
    float confidence = 0;
    float explorationProbability = 0;
    EvidenceStrength strength = EvidenceStrength::Unknown;
    ExplorationKind probe = ExplorationKind::None;
    uint8_t eligible = 0;
    float bonus[profileCount]{};
    float decisionScore[profileCount]{-1, -1, -1};
    float decisionUtility[profileCount]{-1, -1, -1};
    bool isFallback() const {
        return reason != RecommendationReason::Exploration && reason != RecommendationReason::Exploitation;
    }
};

class LearningEngine {
public:
    explicit LearningEngine(const LearningConfig& config = {}, uint32_t seed = 1);

    const LearningConfig& configuration() const { return config; }
    ContextEstimates estimates(ContextKey context, uint8_t eligible = allProfileActions) const;
    Recommendation recommend(ContextKey context, uint8_t eligible = allProfileActions);
    void noteActivity(ContextKey context, uint32_t now);
    const LearningStatistics& statistics() const { return stats; }
    void reset();
    void seed(uint32_t state);

    const LearningEntry* inspect(ContextKey context, OperatingProfile action) const;
    const LearningEntry (&table() const)[contextActionCount] { return entries; }
    static constexpr size_t tableBytes() { return contextActionCount * sizeof(LearningEntry); }

private:
    friend class LiveLearning;
#ifdef WADDLEBRAIN_NATIVE_TESTS
    friend struct LearningEngineTestAccess;
#endif
    ExperienceResult submit(const PerformanceEvaluation& evaluation, ContextKey frozen);
    bool restore(const LearningEntry (&stored)[contextActionCount], const LearningStatistics& statistics);

    LearningConfig config;
    LearningEntry entries[contextActionCount]{};
    LearningStatistics stats;
    uint32_t randomState = 1;
    struct ContextClock {
        uint32_t at = 0;
        uint8_t recheck = 0;
        bool seen = false;
    };
    ContextClock clocks[contextCount]{};

    ExperienceResult reject(ExperienceResult reason);
    uint32_t nextRandom();
    void beginOuting();
#ifdef WADDLEBRAIN_NATIVE_TESTS
    Recommendation recommendLifetime(ContextKey context, uint8_t eligible);
#endif
};

static_assert(contextCount == 108 && contextActionCount == 324, "Unexpected bandit table dimensions");
static_assert(sizeof(LearningEntry) == 56 && LearningEngine::tableBytes() == 18144, "Bandit state must remain bounded");
}
