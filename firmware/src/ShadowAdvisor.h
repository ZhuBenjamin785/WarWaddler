#pragma once

#include "LiveLearning.h"

namespace waddleBrain {
enum class ShadowConfidence : uint8_t { Untrained, Low, Moderate, High };
enum class ShadowReason : uint8_t {
    UndertrainedAction, Exploration, HighestSupportedReward, SimilarSupportedRewards,
    InsufficientExperiences, ContextUnavailable, ColdStart, StaleEvidence
};
enum class ShadowValidity : uint8_t { Current, Stale, Disabled, Closed };
enum class ShadowEvent : uint8_t { Decision, ContextStale, Followed, ModeExit, EvaluationClosed };

struct ShadowConfig {
    float similarRewardGap = 0.05f;
};

struct ShadowDecision {
    uint32_t id = 0, windowStartMs = 0, issuedAtMs = 0, evaluationId = 0;
    ContextKey context;
    OperatingProfile activeAtIssue = defaultProfile;
    Recommendation recommendation;
    LearningEntry estimates[profileCount]{};
    ShadowReason reason = ShadowReason::ContextUnavailable;
    ShadowConfidence confidence = ShadowConfidence::Untrained;
    ShadowValidity validity = ShadowValidity::Closed;
    float explorationProbability = 0;
    bool matched = false, followed = false;

    LearningEntry recommendedEstimate() const {
        return profileIndex(recommendation.profile) < profileCount
            ? estimates[profileIndex(recommendation.profile)] : LearningEntry{};
    }
};

ShadowDecision makeProfileRecommendation(uint32_t start, uint32_t now, ContextKey context, OperatingProfile active,
                                         LiveLearning& learning, uint8_t eligible = allProfileActions,
                                         const ShadowConfig& config = {});

struct ShadowCounts {
    uint32_t total = 0, exploration = 0, exploitation = 0, fallback = 0;
    uint32_t matched = 0, differed = 0, invalidated = 0, followed = 0;
};

class ShadowAdvisor {
public:
    explicit ShadowAdvisor(const ShadowConfig& config = {});
    void beginSession(uint32_t start);
    void endSession();
    bool openWindow(uint32_t windowStart, uint32_t now, ContextKey context, OperatingProfile active, LiveLearning& learning);
    bool observeContext(ContextKey context);
    bool manualTransition(OperatingProfile previous, OperatingProfile next, ContextKey context);
    bool leaveShadowMode();
    bool closeWindow(uint32_t start, uint32_t evaluationId, bool environmentChanged);

    bool activeSession() const { return sessionActive; }
    const ShadowDecision* current() const { return windowOpen ? &decision : nullptr; }
    const ShadowDecision& eventDecision() const { return decision; }
    const ShadowCounts& sessionCounts() const { return session; }
    const ShadowCounts& lifetimeCounts() const { return lifetime; }

private:
    ShadowConfig config;
    ShadowDecision decision;
    ShadowCounts session, lifetime;
    uint32_t sessionStart = 0;
    uint8_t changedSamples = 0;
    bool sessionActive = false, windowOpen = false;

    void markStale();
    void count(uint32_t ShadowCounts::*field);
};

const char* shadowReasonText(ShadowReason reason);
const char* shadowConfidenceName(ShadowConfidence confidence);
const char* shadowValidityName(ShadowValidity validity);
extern const char shadowCsvHeader[];
size_t formatShadowEvent(char* output, size_t capacity, const char* session, uint32_t sessionStart,
                         uint32_t eventMs, ShadowEvent event, const ShadowDecision& decision,
                         OperatingProfile activeProfile);
}
