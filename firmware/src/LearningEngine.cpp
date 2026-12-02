#include "LearningEngine.h"
#include <math.h>

namespace waddleBrain {
namespace {
constexpr OperatingProfile tieOrder[] = {OperatingProfile::Balanced, OperatingProfile::Economy, OperatingProfile::Performance};
static_assert(sizeof(tieOrder) / sizeof(tieOrder[0]) == profileCount, "Tie order needs every profile");

uint16_t tableIndex(ContextKey context, OperatingProfile action) {
    return context.index * profileCount + profileIndex(action);
}

bool normalized(float value) { return value >= 0 && value <= 1; }

void increment(uint32_t& count) {
    if (count != UINT32_MAX) ++count;
}

} // namespace

ExperienceResult validateLearningExperience(const PerformanceEvaluation& evaluation, ContextKey frozen) {
    if (evaluation.rewardVersion != rewardSchemaVersion) return ExperienceResult::IncompatibleReward;
    if (evaluation.outcomeVersion != learningOutcomeVersion) return ExperienceResult::IncompatibleOutcome;
    if (evaluation.compositionId != rewardContract::compositionId) return ExperienceResult::IncompatibleComposition;
    if (evaluation.configurationId != rewardContract::configurationId) return ExperienceResult::IncompatibleConfiguration;
    if (!OperatingProfiles::valid(evaluation.profile)) return ExperienceResult::InvalidProfile;
    if (evaluation.failure.contains(FailureType::IndexCapacity)) return ExperienceResult::Inconclusive;

    const auto& context = evaluation.context;
    const bool terminal = evaluation.outcome == EvaluationOutcome::TerminalFailure;
    if (evaluation.failure.primary.attribution == FailureAttribution::External) return ExperienceResult::ExternalFailure;
    if (!terminal && (!evaluation.fullWindow || evaluation.reason != EvaluationEnd::Duration)) return ExperienceResult::Incomplete;
    if (context.changes) return ExperienceResult::ContextChanged;
    const uint32_t samples = uint32_t(context.matching) + context.changed + context.uncertain;
    if (!frozen.valid() || !context.opening.valid() || !context.closing.valid() ||
        context.opening.index != frozen.index || contextShareTooHigh(context.uncertain, samples))
        return ExperienceResult::InvalidContext;
    if (context.closing.index != frozen.index || contextShareTooHigh(context.changed, samples))
        return ExperienceResult::ContextChanged;
    if (!context.stable()) return ExperienceResult::Inconclusive;

    if (terminal) {
        const auto& incident = evaluation.failure.primary;
        if (!evaluation.attributedTerminal() || incident.atMs != evaluation.endMs ||
            !evaluation.durationMs() || evaluation.durationMs() > INT32_MAX || !incident.amount)
            return ExperienceResult::UnconfirmedFailure;
        if (incident.type == FailureType::ProfileDeadline) {
            const auto& profiles = OperatingProfiles::available();
            if (incident.amount <= criticalForegroundGapMs || incident.amount > evaluation.durationMs() ||
                incident.detail < profiles[profileIndex(evaluation.profile)].dashboardMs ||
                incident.detail >= profiles[profileIndex(defaultProfile)].dashboardMs)
                return ExperienceResult::UnconfirmedFailure;
        }
        if (!evaluation.reward.valid || evaluation.reward.value != 0 || evaluation.contributors)
            return ExperienceResult::InvalidReward;
        for (uint8_t i = 0; i < rewardPartCount; ++i)
            if (evaluation.scores[i].valid || evaluation.effectiveWeights[i] != 0)
                return ExperienceResult::IncompatibleComposition;
        if (!evaluation.mayLearnTerminal()) return ExperienceResult::Inconclusive;
        return ExperienceResult::ReliabilityFailureRecorded;
    }

    if (!evaluation.canonicalComposition()) return ExperienceResult::IncompatibleComposition;
    if (evaluation.reliability == ReliabilityConstraint::Failed) return ExperienceResult::UnconfirmedFailure;
    if (evaluation.outcome != EvaluationOutcome::CompleteReward || evaluation.reliability != ReliabilityConstraint::Passed ||
        !evaluation.sufficientEvidence || !evaluation.comparable || !evaluation.suitableForLearning || evaluation.raw.sdErrors ||
        evaluation.durationMs() != rewardContract::windowMs ||
        !(evaluation.confidence >= rewardContract::fraction(rewardContract::confidenceBasis) && evaluation.confidence <= 1))
        return ExperienceResult::Inconclusive;
    if (!evaluation.reward.valid || !normalized(evaluation.reward.value)) return ExperienceResult::InvalidReward;
    const float error = evaluation.reward.value - evaluation.weightedReward();
    if (error < -0.000001f || error > 0.000001f) return ExperienceResult::InvalidReward;
    return ExperienceResult::Learned;
}

LearningEngine::LearningEngine(const LearningConfig& requested, uint32_t randomSeed) : config(requested) {
    const LearningConfig defaults;
    if (!normalized(config.epsilon)) config.epsilon = defaults.epsilon;
    if (!config.minimumActionExperiences) config.minimumActionExperiences = defaults.minimumActionExperiences;
#ifdef WADDLEBRAIN_NATIVE_TESTS
    if (!(config.learningRate >= .005f && config.learningRate <= .5f)) config.learningRate = adaptiveLearningRate;
#endif
    seed(randomSeed);
}

ExperienceResult LearningEngine::reject(ExperienceResult reason) {
    increment(stats.rejected);
    return reason;
}

ExperienceResult LearningEngine::submit(const PerformanceEvaluation& evaluation, ContextKey frozen) {
    const auto result = validateLearningExperience(evaluation, frozen);
    const bool failure = result == ExperienceResult::ReliabilityFailureRecorded;
    if (!failure && result != ExperienceResult::Learned) return reject(result);

    auto& entry = entries[tableIndex(frozen, evaluation.profile)];
    const bool firstForAction = !entry.experiences;
    bool firstForContext = firstForAction;
    if (firstForAction) {
        for (uint8_t i = 0; i < profileCount; ++i)
            if (entries[frozen.index * profileCount + i].experiences) firstForContext = false;
    }
    if (entry.experiences == UINT32_MAX) return reject(ExperienceResult::CounterSaturated);
    noteActivity(frozen, evaluation.endMs);
    float alpha = adaptiveLearningRate;
#ifdef WADDLEBRAIN_NATIVE_TESTS
    alpha = config.learningRate;
    if (config.boost && entry.adaptive.samples >= 6 &&
        fabsf(entry.adaptive.mean - entry.estimatedReward) >= .14f)
        alpha = fminf(.25f, alpha * 2);
#endif
    if (!entry.update(evaluation.reward.value, alpha)) return reject(ExperienceResult::CounterSaturated);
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

namespace {
EvidenceStrength superiority(const ContextEstimates& state, OperatingProfile selected, uint8_t eligible) {
    const auto& winner = state.actions[profileIndex(selected)].estimate;
    const auto evidence = winner.strength();
    if (evidence <= EvidenceStrength::Limited) return evidence;
    bool alternative = false;
    bool separates = evidence == EvidenceStrength::Established;
    for (uint8_t i = 0; i < profileCount; ++i) {
        if (!(eligible & (1u << i)) || i == profileIndex(selected)) continue;
        alternative = true;
        const auto& rival = state.actions[i].estimate;
        if (rival.strength() <= EvidenceStrength::Limited) return EvidenceStrength::Limited;
        separates &= rival.strength() == EvidenceStrength::Established &&
            winner.estimatedReward - winner.uncertainty() > rival.estimatedReward + rival.uncertainty();
    }
    if (!alternative) return EvidenceStrength::Limited;
    return separates ? EvidenceStrength::Established : EvidenceStrength::Developing;
}

float indicator(EvidenceStrength evidence) {
    constexpr float levels[] = {0, .25f, .55f, .85f};
    return levels[unsigned(evidence)];
}
}

ContextEstimates LearningEngine::estimates(ContextKey context, uint8_t eligible) const {
    ContextEstimates result;
    if (!context.valid()) return result;
    result.valid = true;
    float highest = -1, second = -1;
    auto lead = defaultProfile;
    for (const auto profile : tieOrder) {
        const uint8_t i = profileIndex(profile);
        const auto& entry = entries[tableIndex(context, profile)];
        auto& action = result.actions[i];
        action.estimate = entry;
        action.sufficientlyExplored = entry.experiences >= config.minimumActionExperiences;
        if (!(eligible & (1u << i))) continue;
        result.experiences += entry.experiences;
        if (!entry.experiences) continue;
        if (entry.estimatedReward > highest) {
            second = highest;
            highest = entry.estimatedReward;
            lead = profile;
        } else if (entry.estimatedReward > second) second = entry.estimatedReward;
    }
    result.gapAvailable = second >= 0;
    if (result.gapAvailable) result.rewardGap = highest - second;
    if (highest >= 0) result.confidence = indicator(superiority(result, lead, eligible));
    return result;
}

void LearningEngine::beginOuting() {
    for (auto& entry : entries) {
        entry.currentOuting = 0;
        entry.adaptive.outingWeight = 0;
    }
}

void LearningEngine::noteActivity(ContextKey context, uint32_t now) {
    if (!context.valid()) return;
    auto& clock = clocks[context.index];
    if (clock.seen) {
        const uint32_t elapsed = now - clock.at;
        if (elapsed > INT32_MAX) return;
        constexpr uint32_t gapMs = 30 * 60 * 1000;
        const auto missed = elapsed / gapMs;
        if (missed)
            for (const auto profile : tieOrder)
                entries[tableIndex(context, profile)].adaptive.advance(missed);
    }
    clock.at = now;
    clock.seen = true;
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

Recommendation LearningEngine::recommend(ContextKey context, uint8_t eligible) {
#ifdef WADDLEBRAIN_NATIVE_TESTS
    if (config.lifetimePolicy) return recommendLifetime(context, eligible);
#endif
    Recommendation result;
    result.eligible = eligible & allProfileActions;
    if (!(result.eligible & profileAction(defaultProfile))) result.profile = OperatingProfile::Count;
    if (!context.valid()) {
        result.reason = RecommendationReason::InvalidContext;
        return result;
    }
    if (!result.eligible) return result;

    const LearningEntry* arms[profileCount]{};
    uint8_t candidates[profileCount]{}, under[profileCount]{}, count = 0, underCount = 0;
    uint32_t fewest = config.minimumActionExperiences;
    float best = -1, recentSupport = 0;
    bool known = false;
    auto& clock = clocks[context.index];
    if (clock.recheck) --clock.recheck;
    for (const auto profile : tieOrder) {
        const auto i = profileIndex(profile);
        if (!(result.eligible & (1u << i))) continue;
        auto& arm = entries[tableIndex(context, profile)];
        arm.adaptive.advance(1);
        arms[i] = &arm;
        candidates[count++] = i;
        known |= arm.experiences != 0;
        result.decisionUtility[i] = arm.decisionUtility(config.minimumActionExperiences);
        if (arm.decisionReady(config.minimumActionExperiences) && result.decisionUtility[i] > best) {
            best = result.decisionUtility[i];
            result.profile = profile;
        }
        recentSupport += arm.adaptive.effective();
        const auto samples = arm.adaptive.samples;
        if (samples < fewest) {
            fewest = samples;
            underCount = 0;
        }
        if (fewest < config.minimumActionExperiences && samples == fewest) under[underCount++] = i;
    }
    if (!known) return result;

    if (count > 1 && config.epsilon > 0) {
        uint16_t stale = reexploreAfter;
#ifdef WADDLEBRAIN_NATIVE_TESTS
        stale = config.staleAfter;
#endif
        uint8_t chosen = profileCount, challenger = profileCount, due = profileCount;
        uint16_t oldest = stale ? stale - 1 : UINT16_MAX;
        float bonuses[profileCount]{}, scores[profileCount]{-1, -1, -1}, highest = -1;
        if (!underCount) {
            for (uint8_t k = 0; k < count; ++k) {
                const auto i = candidates[k];
                if (i == profileIndex(result.profile)) continue;
                const auto& arm = *arms[i];
                if (stale && !clock.recheck &&
                    (arm.adaptive.age > oldest || (due < profileCount && arm.adaptive.age == oldest && (nextRandom() & 1)))) {
                    due = i;
                    oldest = arm.adaptive.age;
                }
                const float bonus = .40f * arm.adaptive.uncertainty();
                const float score = result.decisionUtility[i] + bonus;
                if (arm.adaptive.samples >= 6 && score < best - .04f) continue;
                bonuses[i] = bonus;
                scores[i] = score;
                if (score > highest) {
                    highest = score;
                    challenger = i;
                }
            }
        }
        const float base = fmaxf(config.epsilon * .20f, config.epsilon / (1 + recentSupport / 12));
        const float randomProbability = base * .25f;
        result.explorationProbability = underCount ? fminf(1, fmaxf(base, config.epsilon * 2.4f))
            : challenger < profileCount ? base : randomProbability;
        if (due < profileCount) {
            chosen = due;
            result.explorationProbability = 1;
            result.probe = ExplorationKind::Stale;
            clock.recheck = 8;
        } else {
            const float roll = float(nextRandom() >> 8) / 16777216.0f;
            if (roll < randomProbability) {
                chosen = candidates[nextRandom() % count];
                result.probe = ExplorationKind::Random;
            } else if (roll < result.explorationProbability) {
                if (underCount) {
                    chosen = under[nextRandom() % underCount];
                    result.probe = ExplorationKind::Coverage;
                } else {
                    chosen = challenger;
                    result.probe = ExplorationKind::Uncertainty;
                    for (uint8_t i = 0; i < profileCount; ++i) {
                        result.bonus[i] = bonuses[i];
                        result.decisionScore[i] = scores[i];
                    }
                }
            }
        }
        if (chosen < profileCount) {
            result.profile = static_cast<OperatingProfile>(chosen);
            result.reason = RecommendationReason::Exploration;
            result.strength = arms[chosen]->experiences ? EvidenceStrength::Limited : EvidenceStrength::Unknown;
            result.confidence = indicator(result.strength);
            increment(stats.explorationRecommendations);
            return result;
        }
    }
    if (best < 0) {
        result.reason = RecommendationReason::InsufficientEvidence;
        result.strength = EvidenceStrength::Limited;
        return result;
    }

    const auto& winner = arms[profileIndex(result.profile)]->adaptive;
    const auto winnerStrength = winner.strength(true);
    const float lower = best - winner.uncertainty();
    result.strength = count > 1 ? winnerStrength : EvidenceStrength::Limited;
    for (uint8_t k = 0; k < count; ++k) {
        const auto i = candidates[k];
        const auto& rival = *arms[i];
        if (rival.decisionReady(config.minimumActionExperiences)) result.decisionScore[i] = result.decisionUtility[i];
        if (i == profileIndex(result.profile)) continue;
        const auto strength = rival.adaptive.strength(rival.experiences != 0);
        if (strength <= EvidenceStrength::Limited) result.strength = EvidenceStrength::Limited;
        else if (result.strength == EvidenceStrength::Established &&
                 (strength != EvidenceStrength::Established ||
                  lower <= result.decisionUtility[i] + rival.adaptive.uncertainty()))
            result.strength = EvidenceStrength::Developing;
    }
    result.reason = RecommendationReason::Exploitation;
    result.confidence = indicator(result.strength);
    increment(stats.exploitationRecommendations);
    return result;
}

#ifdef WADDLEBRAIN_NATIVE_TESTS
// Frozen Stage 8E selector for the native comparison harness.
Recommendation LearningEngine::recommendLifetime(ContextKey context, uint8_t eligible) {
    Recommendation result;
    result.eligible = eligible & allProfileActions;
    if (!(result.eligible & profileAction(defaultProfile))) result.profile = OperatingProfile::Count;
    if (!context.valid()) {
        result.reason = RecommendationReason::InvalidContext;
        return result;
    }
    const auto state = estimates(context, result.eligible);
    if (!result.eligible || !state.experiences) return result;

    uint8_t candidates[profileCount]{}, count = 0;
    uint64_t measured = 0;
    float best = -1;
    for (const auto action : tieOrder) {
        const auto i = profileIndex(action);
        if (!(result.eligible & (1u << i))) continue;
        candidates[count++] = i;
        const auto& entry = state.actions[i].estimate;
        result.decisionUtility[i] = entry.experiences ? entry.estimatedReward : -1;
        const uint64_t outingBudget = uint64_t(entry.outings) * 6;
        measured += entry.measured < outingBudget ? entry.measured : outingBudget;
        if (state.actions[i].sufficientlyExplored && entry.estimatedReward > best) {
            best = entry.estimatedReward;
            result.profile = action;
        }
    }

    if (count > 1 && config.epsilon > 0) {
        uint32_t fewest = config.minimumActionExperiences;
        uint8_t under[profileCount]{}, underCount = 0;
        for (uint8_t k = 0; k < count; ++k) {
            const auto i = candidates[k];
            const auto samples = state.actions[i].estimate.measured;
            if (samples < fewest) {
                fewest = samples;
                underCount = 0;
            }
            if (fewest < config.minimumActionExperiences && samples == fewest) under[underCount++] = i;
        }

        const float adaptive = fmaxf(config.epsilon * .20f, config.epsilon / (1 + float(measured) / 30.0f));
        const float randomProbability = adaptive * .25f;
        float bonuses[profileCount]{}, scores[profileCount]{-1, -1, -1};
        uint8_t challenger = profileCount;
        float highestChallenger = -1;
        if (!underCount) {
            const auto incumbent = profileIndex(result.profile);
            for (uint8_t k = 0; k < count; ++k) {
                const auto i = candidates[k];
                if (best >= 0 && i == incumbent) continue;
                const auto& action = state.actions[i].estimate;
                const float bonus = .40f * action.uncertainty();
                const float score = action.estimatedReward + bonus;
                if (action.outings >= 4 && score < best - .04f) continue;
                bonuses[i] = bonus;
                scores[i] = score;
                if (score > highestChallenger) {
                    highestChallenger = score;
                    challenger = i;
                }
            }
        }

        result.explorationProbability = underCount ? fmaxf(adaptive, config.epsilon * 2.4f)
            : challenger < profileCount ? adaptive : randomProbability;
        result.explorationProbability = fminf(1, result.explorationProbability);
        const float roll = float(nextRandom() >> 8) / 16777216.0f;
        if (roll < result.explorationProbability) {
            uint8_t picked;
            if (roll < randomProbability) {
                picked = candidates[nextRandom() % count];
                result.probe = ExplorationKind::Random;
            } else if (underCount) {
                picked = under[nextRandom() % underCount];
                result.probe = ExplorationKind::Coverage;
            } else {
                picked = challenger;
                result.probe = ExplorationKind::Uncertainty;
                for (uint8_t i = 0; i < profileCount; ++i) {
                    result.bonus[i] = bonuses[i];
                    result.decisionScore[i] = scores[i];
                }
            }
            result.profile = static_cast<OperatingProfile>(picked);
            result.reason = RecommendationReason::Exploration;
            result.strength = state.actions[picked].estimate.experiences ? EvidenceStrength::Limited : EvidenceStrength::Unknown;
            result.confidence = indicator(result.strength);
            increment(stats.explorationRecommendations);
            return result;
        }
    }
    if (best < 0) {
        result.reason = RecommendationReason::InsufficientEvidence;
        result.strength = EvidenceStrength::Limited;
        return result;
    }
    for (uint8_t k = 0; k < count; ++k) {
        const auto i = candidates[k];
        if (state.actions[i].sufficientlyExplored) result.decisionScore[i] = state.actions[i].estimate.estimatedReward;
    }
    result.reason = RecommendationReason::Exploitation;
    result.strength = superiority(state, result.profile, result.eligible);
    result.confidence = indicator(result.strength);
    increment(stats.exploitationRecommendations);
    return result;
}
#endif

void LearningEngine::reset() {
    for (auto& entry : entries) entry = LearningEntry{};
    for (auto& clock : clocks) clock = ContextClock{};
    stats = LearningStatistics{};
}

bool LearningEngine::restore(const LearningEntry (&stored)[contextActionCount], const LearningStatistics& statistics) {
    uint64_t total = 0;
    uint16_t contexts = 0, actions = 0;
    for (uint16_t i = 0; i < contextActionCount; ++i) {
        const auto& entry = stored[i];
        if (!entry.valid()) return false;
        total += entry.experiences;
        if (entry.experiences) ++actions;
        if (i % profileCount == profileCount - 1 &&
            (entry.experiences || stored[i - 1].experiences || stored[i - 2].experiences)) ++contexts;
    }
    if (statistics.experiences != (total > UINT32_MAX ? UINT32_MAX : total) ||
        statistics.reliabilityFailures > statistics.experiences ||
        contexts != statistics.exploredContexts || actions != statistics.exploredActions) return false;
    for (uint16_t i = 0; i < contextActionCount; ++i) {
        auto& entry = entries[i];
        entry = stored[i];
        entry.currentOuting = 0;
        entry.adaptive.outingWeight = 0;
        if (entry.adaptive.samples && entry.adaptive.age < restoredEvidenceAge) entry.adaptive.age = restoredEvidenceAge;
    }
    for (auto& clock : clocks) clock = ContextClock{};
    stats = statistics;
    return true;
}
}
