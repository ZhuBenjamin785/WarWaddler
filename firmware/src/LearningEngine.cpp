#include "LearningEngine.h"

namespace waddleBrain {
namespace {
constexpr OperatingProfile tieOrder[] = {OperatingProfile::Balanced, OperatingProfile::Economy, OperatingProfile::Performance};
static_assert(sizeof(tieOrder) / sizeof(tieOrder[0]) == profileCount, "Tie order needs every profile");

uint16_t tableIndex(ContextKey context, OperatingProfile action) {
    return context.index * profileCount + profileIndex(action);
}

bool normalized(float value) { return value >= 0 && value <= 1; }
float limitToOne(float value) { return value < 1 ? value : 1; }

void increment(uint32_t& count) {
    if (count != UINT32_MAX) ++count;
}
}

bool LearningEntry::update(float normalizedReward) {
    if (experiences == UINT32_MAX || !normalized(normalizedReward)) return false;
    ++experiences;
    estimatedReward += (normalizedReward - estimatedReward) / static_cast<float>(experiences);
    return true;
}

LearningEngine::LearningEngine(const LearningConfig& requested, uint32_t randomSeed) : config(requested) {
    const LearningConfig defaults;
    if (!config.rewardVersion) config.rewardVersion = defaults.rewardVersion;
    if (!config.lowBatteryBelow || config.lowBatteryBelow >= config.highBatteryAbove || config.highBatteryAbove >= 100) {
        config.lowBatteryBelow = defaults.lowBatteryBelow;
        config.highBatteryAbove = defaults.highBatteryAbove;
    }
    if (!(config.moderateGpsFrom > 0) || !normalized(config.goodGpsFrom) ||
        config.moderateGpsFrom >= config.goodGpsFrom) {
        config.moderateGpsFrom = defaults.moderateGpsFrom;
        config.goodGpsFrom = defaults.goodGpsFrom;
    }
    if (!normalized(config.epsilon)) config.epsilon = defaults.epsilon;
    if (!config.minimumActionExperiences) config.minimumActionExperiences = defaults.minimumActionExperiences;
    if (config.fullConfidenceExperiences < config.minimumActionExperiences)
        config.fullConfidenceExperiences = config.minimumActionExperiences;
    if (!(config.fullConfidenceGap > 0 && config.fullConfidenceGap <= 1))
        config.fullConfidenceGap = defaults.fullConfidenceGap;
    seed(randomSeed);
}

ContextKey LearningEngine::classify(const ContextInput& input) const {
    uint8_t movement = 0;
    switch (input.movement) {
        case MovementMode::Resting: movement = 0; break;
        case MovementMode::Warwalking: movement = 1; break;
        case MovementMode::Warcycling: movement = 2; break;
        case MovementMode::Wardriving: movement = 3; break;
        default: return ContextKey{};
    }
    const auto radio = static_cast<uint32_t>(input.radioActivity.value);
    if (!input.radioActivity.valid || radio >= radioCategories ||
        !input.batteryPercent.valid || input.batteryPercent.value > 100 ||
        !input.gpsFixFraction.valid || !normalized(input.gpsFixFraction.value)) return ContextKey{};

    const uint8_t battery = input.batteryPercent.value < config.lowBatteryBelow ? 0
        : input.batteryPercent.value <= config.highBatteryAbove ? 1 : 2;
    const uint8_t gps = input.gpsFixFraction.value < config.moderateGpsFrom ? 0
        : input.gpsFixFraction.value < config.goodGpsFrom ? 1 : 2;
    return ContextKey((((movement * radioCategories) + radio) * batteryCategories + battery) * gpsCategories + gps);
}

ExperienceResult LearningEngine::reject(ExperienceResult reason) {
    increment(stats.rejected);
    return reason;
}

ContextKey LearningEngine::classifyEvaluation(const PerformanceEvaluation& evaluation) const {
    ContextInput input;
    input.movement = evaluation.context.movement;
    input.radioActivity = evaluation.context.activity;
    input.batteryPercent = evaluation.context.batteryPercent;
    input.gpsFixFraction = evaluation.context.gpsFixFraction;
    // A zero fix fraction can also mean there was no receiver data in the window.
    input.gpsFixFraction.valid &= evaluation.raw.gpsSentences >= 3 && evaluation.raw.gpsLiveMs > 0;
    return classify(input);
}

ExperienceResult LearningEngine::submit(const PerformanceEvaluation& evaluation, FailureAttribution attribution) {
    if (evaluation.rewardVersion != config.rewardVersion) return reject(ExperienceResult::IncompatibleReward);
    if (profileIndex(evaluation.profile) >= profileCount) return reject(ExperienceResult::InvalidProfile);
    if (!evaluation.fullWindow || evaluation.reason != EvaluationEnd::Duration || !evaluation.sufficientEvidence ||
        !evaluation.comparable || evaluation.context.changes) return reject(ExperienceResult::Inconclusive);

    const auto context = classifyEvaluation(evaluation);
    if (!context.valid()) return reject(ExperienceResult::InvalidContext);

    const bool failure = evaluation.reliability == ReliabilityConstraint::Failed;
    if (failure) {
        if (attribution != FailureAttribution::ConfirmedForProfile) return reject(ExperienceResult::UnconfirmedFailure);
        if (!evaluation.reward.valid || evaluation.reward.value != 0 || evaluation.suitableForLearning)
            return reject(ExperienceResult::InvalidReward);
    } else {
        if (evaluation.reliability != ReliabilityConstraint::Passed || !evaluation.suitableForLearning ||
            evaluation.raw.sdErrors)
            return reject(ExperienceResult::Inconclusive);
        if (!evaluation.reward.valid || !normalized(evaluation.reward.value)) return reject(ExperienceResult::InvalidReward);
    }

    auto& entry = entries[tableIndex(context, evaluation.profile)];
    const bool firstForAction = !entry.experiences;
    bool firstForContext = firstForAction;
    if (firstForAction) {
        for (uint8_t i = 0; i < profileCount; ++i)
            if (entries[context.index * profileCount + i].experiences) firstForContext = false;
    }
    if (!entry.update(evaluation.reward.value)) return reject(ExperienceResult::CounterSaturated);
    if (firstForAction) ++stats.exploredActions;
    if (firstForContext) ++stats.exploredContexts;
    increment(stats.experiences);
    if (!failure) return ExperienceResult::Learned;
    increment(stats.reliabilityFailures);
    return ExperienceResult::ReliabilityFailureRecorded;
}

const LearningEntry* LearningEngine::inspect(ContextKey context, OperatingProfile action) const {
    return context.valid() && profileIndex(action) < profileCount ? &entries[tableIndex(context, action)] : nullptr;
}

ContextEstimates LearningEngine::estimates(ContextKey context) const {
    ContextEstimates result;
    if (!context.valid()) return result;
    result.valid = true;
    float highest = -1, second = -1;
    uint32_t smallestCount = UINT32_MAX;
    for (uint8_t i = 0; i < profileCount; ++i) {
        const auto& entry = entries[context.index * profileCount + i];
        auto& action = result.actions[i];
        action.estimate = entry;
        action.sufficientlyExplored = entry.experiences >= config.minimumActionExperiences;
        result.experiences += entry.experiences;
        if (entry.experiences < smallestCount) smallestCount = entry.experiences;
        if (!entry.experiences) continue;
        if (entry.estimatedReward > highest) {
            second = highest;
            highest = entry.estimatedReward;
        } else if (entry.estimatedReward > second) second = entry.estimatedReward;
    }
    result.gapAvailable = second >= 0;
    if (result.gapAvailable) result.rewardGap = highest - second;
    if (smallestCount >= config.minimumActionExperiences) {
        result.confidence = limitToOne(float(smallestCount) / config.fullConfidenceExperiences) *
            limitToOne(result.rewardGap / config.fullConfidenceGap);
    }
    return result;
}

void LearningEngine::seed(uint32_t state) {
    randomState = state ? state : 1;
}

uint32_t LearningEngine::nextRandom() {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return randomState;
}

OperatingProfile LearningEngine::explore(ContextKey context, uint8_t eligible) {
    uint8_t candidates[profileCount]{}, count = 0;
    uint32_t fewest = config.minimumActionExperiences;
    for (uint8_t i = 0; i < profileCount; ++i) {
        if (!(eligible & (1u << i))) continue;
        const auto samples = entries[context.index * profileCount + i].experiences;
        if (samples < fewest) {
            fewest = samples;
            count = 0;
        }
        if (fewest >= config.minimumActionExperiences || samples == fewest) candidates[count++] = i;
    }
    return static_cast<OperatingProfile>(candidates[nextRandom() % count]);
}

Recommendation LearningEngine::recommend(ContextKey context, uint8_t eligible, bool exploreCold) {
    Recommendation result;
    if (!context.valid()) {
        result.reason = RecommendationReason::InvalidContext;
        return result;
    }
    const auto state = estimates(context);
    eligible &= allProfileActions;
    if (!eligible || (!state.experiences && !exploreCold)) return result;
    const float roll = float(nextRandom() >> 8) / 16777216.0f;
    if (roll < config.epsilon) {
        result.profile = explore(context, eligible);
        result.reason = RecommendationReason::Exploration;
        increment(stats.explorationRecommendations);
        return result;
    }
    float best = -1;
    for (const auto action : tieOrder) {
        const auto& estimate = state.actions[profileIndex(action)];
        if ((eligible & profileAction(action)) && estimate.sufficientlyExplored && estimate.estimate.estimatedReward > best) {
            best = estimate.estimate.estimatedReward;
            result.profile = action;
        }
    }
    if (best < 0) {
        result.reason = RecommendationReason::InsufficientEvidence;
        return result;
    }
    result.reason = RecommendationReason::Exploitation;
    result.confidence = state.confidence;
    increment(stats.exploitationRecommendations);
    return result;
}

void LearningEngine::reset() {
    for (auto& entry : entries) entry = LearningEntry{};
    stats = LearningStatistics{};
}

bool LearningEngine::restore(const LearningEntry (&stored)[contextActionCount], const LearningStatistics& statistics) {
    uint64_t total = 0;
    uint16_t contexts = 0, actions = 0;
    for (uint16_t i = 0; i < contextActionCount; ++i) {
        const auto& entry = stored[i];
        if (!normalized(entry.estimatedReward) || (!entry.experiences && entry.estimatedReward != 0)) return false;
        total += entry.experiences;
        if (entry.experiences) ++actions;
        if (i % profileCount == profileCount - 1 &&
            (entry.experiences || stored[i - 1].experiences || stored[i - 2].experiences)) ++contexts;
    }
    if (statistics.experiences != (total > UINT32_MAX ? UINT32_MAX : total) ||
        statistics.reliabilityFailures > statistics.experiences ||
        contexts != statistics.exploredContexts || actions != statistics.exploredActions) return false;
    for (uint16_t i = 0; i < contextActionCount; ++i) entries[i] = stored[i];
    stats = statistics;
    return true;
}
}
