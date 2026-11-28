#include "LearningEngine.h"

#include <stdio.h>

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define TEST_FUNCTION constexpr
#else
#define TEST_FUNCTION
#endif

namespace {
using namespace waddleBrain;

TEST_FUNCTION bool near(float actual, float expected) {
    return actual > expected - 0.0001f && actual < expected + 0.0001f;
}

TEST_FUNCTION ContextInput input(MovementMode movement = MovementMode::Resting, RadioActivity radio = RadioActivity::Low,
                                 uint32_t battery = 24, float gps = 0.49f) {
    ContextInput result;
    result.movement = movement;
    result.radioActivity.set(radio, 0);
    result.batteryPercent.set(battery, 0);
    result.gpsFixFraction.set(gps, 0);
    return result;
}

TEST_FUNCTION PerformanceEvaluation experience(const ContextInput& context, OperatingProfile action, float reward) {
    PerformanceEvaluation result;
    result.reason = EvaluationEnd::Duration;
    result.endMs = 60000;
    result.fullWindow = result.sufficientEvidence = result.comparable = result.suitableForLearning = true;
    result.reliability = ReliabilityConstraint::Passed;
    result.rewardVersion = RewardConfig{}.version;
    result.profile = action;
    result.context.movement = context.movement;
    result.context.activity = context.radioActivity;
    result.context.batteryPercent = context.batteryPercent;
    result.context.gpsFixFraction = context.gpsFixFraction;
    result.raw.gpsSentences = 60;
    result.raw.gpsLiveMs = 60000;
    result.reward.set(reward);
    return result;
}

TEST_FUNCTION bool classificationAndIndexing() {
    LearningEngine engine;
    const MovementMode movements[] = {MovementMode::Resting, MovementMode::Warwalking,
                                      MovementMode::Warcycling, MovementMode::Wardriving};
    const uint32_t battery[] = {24, 25, 61};
    const float gps[] = {0.49f, 0.50f, 0.80f};
    uint16_t expected = 0;
    for (const auto movement : movements)
        for (uint8_t radio = 0; radio < 3; ++radio)
            for (const auto percent : battery)
                for (const auto fix : gps) {
                    const auto context = engine.classify(input(movement, static_cast<RadioActivity>(radio), percent, fix));
                    if (!context.valid() || context.index != expected++) return false;
                    for (uint8_t i = 0; i < profileCount; ++i)
                        if (engine.inspect(context, static_cast<OperatingProfile>(i)) !=
                            &engine.table()[context.index * profileCount + i]) return false;
                }
    if (expected != contextCount || engine.classify(input(movements[0], RadioActivity::Low, 60, .799f)).index != 4)
        return false;
    LearningConfig custom;
    custom.lowBatteryBelow = 20;
    custom.highBatteryAbove = 75;
    custom.moderateGpsFrom = .30f;
    custom.goodGpsFrom = .70f;
    LearningEngine configured(custom);
    if (configured.classify(input(movements[0], RadioActivity::Low, 24, .73f)).index != 5) return false;
    custom.lowBatteryBelow = 0;
    custom.moderateGpsFrom = 0;
    custom.epsilon = 2;
    LearningEngine fallback(custom);
    return fallback.classify(input()).index == 0 && near(fallback.configuration().epsilon, .20f);
}

TEST_FUNCTION bool invalidContextAndColdStart() {
    LearningConfig config;
    config.epsilon = 1;
    LearningEngine engine(config, 55);
    const auto context = engine.classify(input());
    const auto cold = engine.recommend(context);
    if (cold.profile != defaultProfile || cold.reason != RecommendationReason::ColdStart ||
        !cold.isFallback() || cold.confidence != 0 || engine.estimates(context).gapAvailable) return false;
    auto malformed = input();
    malformed.movement = MovementMode::Unknown;
    if (engine.classify(malformed).valid()) return false;
    malformed = input();
    malformed.radioActivity.value = static_cast<RadioActivity>(256);
    if (engine.classify(malformed).valid()) return false;
    malformed = input();
    malformed.radioActivity.valid = false;
    if (engine.classify(malformed).valid()) return false;
    malformed = input();
    malformed.batteryPercent.valid = false;
    if (engine.classify(malformed).valid() || engine.classify(input(MovementMode::Resting, RadioActivity::Low, 101)).valid())
        return false;
    malformed = input();
    malformed.gpsFixFraction.valid = false;
    if (engine.classify(malformed).valid() ||
        engine.classify(input(MovementMode::Resting, RadioActivity::Low, 24, -.01f)).valid() ||
        engine.classify(input(MovementMode::Resting, RadioActivity::Low, 24, 1.01f)).valid()) return false;
    const auto invalid = engine.recommend(ContextKey{999});
    return invalid.profile == defaultProfile && invalid.reason == RecommendationReason::InvalidContext &&
        !engine.estimates(ContextKey{}).valid && !engine.inspect(ContextKey{}, defaultProfile) &&
        !engine.inspect(context, OperatingProfile::Count) && engine.statistics().explorationRecommendations == 0;
}

TEST_FUNCTION bool updateAndVersions() {
    LearningEngine engine;
    const auto env = input();
    const auto key = engine.classify(env);
    const float ratings[] = {.25f, .75f, 1, 0};
    for (const float rating : ratings)
        if (engine.submit(experience(env, OperatingProfile::Economy, rating)) != ExperienceResult::Learned) return false;
    auto wrong = experience(env, OperatingProfile::Economy, 1);
    ++wrong.rewardVersion;
    if (engine.submit(wrong) != ExperienceResult::IncompatibleReward ||
        engine.inspect(key, OperatingProfile::Economy)->experiences != 4 ||
        !near(engine.inspect(key, OperatingProfile::Economy)->estimatedReward, .50f) ||
        engine.statistics().experiences != 4 || engine.statistics().rejected != 1 ||
        engine.statistics().exploredContexts != 1 || engine.statistics().exploredActions != 1) return false;
    LearningConfig config;
    config.rewardVersion = wrong.rewardVersion;
    LearningEngine next(config);
    if (next.submit(wrong) != ExperienceResult::Learned) return false;
    next.reset();
    return next.configuration().rewardVersion == wrong.rewardVersion && !next.statistics().experiences &&
        !next.inspect(key, OperatingProfile::Economy)->experiences;
}

TEST_FUNCTION bool acceptOnlyAttributableFailures() {
    LearningEngine engine;
    const auto env = input();
    const auto key = engine.classify(env);
    auto bad = experience(env, OperatingProfile::Performance, 0);
    bad.reliability = ReliabilityConstraint::Failed;
    bad.suitableForLearning = false;
    bad.raw.sdErrors = 1;
    const auto confirmed = FailureAttribution::ConfirmedForProfile;
    if (engine.submit(bad) != ExperienceResult::UnconfirmedFailure || engine.statistics().experiences) return false;
    auto partial = bad;
    partial.fullWindow = false;
    if (engine.submit(partial, confirmed) != ExperienceResult::Inconclusive) return false;
    partial = bad;
    partial.context.changes = 1;
    if (engine.submit(partial, confirmed) != ExperienceResult::Inconclusive) return false;
    partial = bad;
    partial.reward.value = .9f;
    if (engine.submit(partial, confirmed) != ExperienceResult::InvalidReward) return false;
    if (engine.submit(experience(env, OperatingProfile::Performance, .8f)) != ExperienceResult::Learned ||
        engine.submit(bad, confirmed) != ExperienceResult::ReliabilityFailureRecorded) return false;
    return engine.statistics().experiences == 2 && engine.statistics().reliabilityFailures == 1 &&
        engine.statistics().rejected == 4 && near(engine.inspect(key, OperatingProfile::Performance)->estimatedReward, .4f);
}

TEST_FUNCTION bool rejectInconclusiveAndInvalidRewards() {
    LearningEngine engine;
    const auto env = input();
    auto bad = experience(env, OperatingProfile::Balanced, 1);
    bad.sufficientEvidence = false;
    if (engine.submit(bad) != ExperienceResult::Inconclusive) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.comparable = false;
    if (engine.submit(bad) != ExperienceResult::Inconclusive) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.raw.gpsSentences = 0;
    if (engine.submit(bad) != ExperienceResult::InvalidContext) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.reliability = ReliabilityConstraint::Unknown;
    if (engine.submit(bad) != ExperienceResult::Inconclusive) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.raw.sdErrors = 1;
    if (engine.submit(bad) != ExperienceResult::Inconclusive) return false;
    bad = experience(env, OperatingProfile::Count, 1);
    if (engine.submit(bad) != ExperienceResult::InvalidProfile ||
        engine.submit(experience(env, OperatingProfile::Balanced, 1.01f)) != ExperienceResult::InvalidReward ||
        engine.submit(experience(env, OperatingProfile::Balanced, -.01f)) != ExperienceResult::InvalidReward) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.reward.valid = false;
    return engine.submit(bad) == ExperienceResult::InvalidReward && engine.statistics().rejected == 9 &&
        !engine.statistics().exploredActions;
}

TEST_FUNCTION bool explorationAndSeed() {
    LearningConfig cfg;
    cfg.epsilon = 1;
    LearningEngine engine(cfg, 4242), twin(cfg, 4242);
    const auto env = input();
    const auto key = engine.classify(env);
    const auto sample = experience(env, OperatingProfile::Balanced, .5f);
    engine.submit(sample);
    twin.submit(sample);
    const auto first = engine.recommend(key);
    const auto repeat = twin.recommend(key);
    if (first.reason != RecommendationReason::Exploration || first.profile == OperatingProfile::Balanced ||
        first.profile != repeat.profile || first.confidence != 0) return false;
    engine.submit(experience(env, first.profile, .8f));
    const auto second = engine.recommend(key);
    if (second.reason != RecommendationReason::Exploration || second.profile == first.profile ||
        second.profile == OperatingProfile::Balanced || engine.statistics().explorationRecommendations != 2)
        return false;
    engine.seed(0);
    return engine.recommend(key).reason == RecommendationReason::Exploration;
}

TEST_FUNCTION bool exploitationConfidenceAndTies() {
    LearningConfig config;
    config.epsilon = 0;
    LearningEngine engine(config);
    const auto env = input();
    const auto context = engine.classify(env);
    engine.submit(experience(env, OperatingProfile::Performance, .85f));
    if (engine.recommend(context).reason != RecommendationReason::InsufficientEvidence) return false;
    for (int i = 0; i < 2; ++i) engine.submit(experience(env, OperatingProfile::Performance, .85f));
    const auto partial = engine.recommend(context);
    if (partial.profile != OperatingProfile::Performance || partial.reason != RecommendationReason::Exploitation ||
        partial.confidence != 0) return false;
    for (int i = 0; i < 3; ++i) {
        engine.submit(experience(env, OperatingProfile::Economy, .65f));
        engine.submit(experience(env, OperatingProfile::Balanced, .75f));
    }
    const auto estimates = engine.estimates(context);
    const auto chosen = engine.recommend(context);
    if (!estimates.gapAvailable || !near(estimates.rewardGap, .10f) || !near(chosen.confidence, .10f) ||
        estimates.experiences != 9 || !estimates.actions[0].sufficientlyExplored ||
        !near(engine.statistics().contextCoverage(), 1.0f / contextCount) ||
        !near(engine.statistics().actionCoverage(), 3.0f / contextActionCount)) return false;
    engine.reset();
    for (uint8_t i = 0; i < profileCount; ++i)
        for (int count = 0; count < 3; ++count)
            engine.submit(experience(env, static_cast<OperatingProfile>(i), .50f));
    const auto tie = engine.recommend(context);
    return tie.profile == OperatingProfile::Balanced && tie.reason == RecommendationReason::Exploitation &&
        tie.confidence == 0 && engine.statistics().exploitationRecommendations == 1;
}

TEST_FUNCTION bool learnDifferentOptima() {
    LearningEngine engine({}, 36541);
    const ContextInput environments[] = {
        input(MovementMode::Warwalking, RadioActivity::Low, 22, .64f),
        input(MovementMode::Resting, RadioActivity::Moderate, 56, .55f),
        input(MovementMode::Wardriving, RadioActivity::High, 89, .94f),
    };
    const float reward[3][profileCount] = {{.88f, .55f, .44f}, {.43f, .85f, .51f}, {.47f, .66f, .92f}};
    for (uint8_t scene = 0; scene < 3; ++scene) {
        const auto& env = environments[scene];
        const auto context = engine.classify(env);
        for (int step = 0; step < 500; ++step) {
            const auto choice = engine.recommend(context);
            const auto* action = engine.inspect(context, choice.profile);
            const float variation = action->experiences % 2 ? .02f : -.02f;
            if (engine.submit(experience(env, choice.profile, reward[scene][profileIndex(choice.profile)] + variation)) !=
                ExperienceResult::Learned) return false;
        }
        int exploitations = 0;
        for (int step = 0; step < 100; ++step) {
            const auto choice = engine.recommend(context);
            if (choice.reason != RecommendationReason::Exploitation) continue;
            if (profileIndex(choice.profile) != scene || choice.confidence <= 0) return false;
            ++exploitations;
        }
        if (exploitations < 60 || exploitations > 95) return false;
    }
    const auto& stats = engine.statistics();
    return stats.experiences == 1500 && stats.exploredContexts == 3 && stats.exploredActions == 9 &&
        stats.explorationRecommendations > 250 && stats.exploitationRecommendations > 1000;
}

TEST_FUNCTION bool boundedCountersAndReset() {
    LearningEntry saturated;
    saturated.experiences = UINT32_MAX - 1;
    saturated.estimatedReward = .50f;
    if (!saturated.update(.50f) || saturated.update(1) || saturated.experiences != UINT32_MAX ||
        saturated.estimatedReward != .50f) return false;
    LearningEngine engine;
    const auto env = input();
    engine.submit(experience(env, OperatingProfile::Economy, .9f));
    engine.recommend(engine.classify(env));
    engine.reset();
    const auto& stats = engine.statistics();
    if (stats.experiences || stats.exploredContexts || stats.exploredActions || stats.reliabilityFailures ||
        stats.rejected || stats.explorationRecommendations || stats.exploitationRecommendations) return false;
    for (const auto& entry : engine.table()) if (entry.experiences || entry.estimatedReward) return false;
    return true;
}
}

static_assert(LearningEngine::tableBytes() == 2592 && sizeof(LearningEngine) <= 2700, "Bounded memory budget");

#define LEARNING_TESTS(check) \
    check(classificationAndIndexing) \
    check(invalidContextAndColdStart) \
    check(updateAndVersions) \
    check(acceptOnlyAttributableFailures) \
    check(rejectInconclusiveAndInvalidRewards) \
    check(explorationAndSeed) \
    check(exploitationConfidenceAndTies) \
    check(learnDifferentOptima) \
    check(boundedCountersAndReset)

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define CHECK_CASE(name) static_assert(name(), #name);
LEARNING_TESTS(CHECK_CASE)
#else
int main() {
#define CHECK_CASE(name) if (!name()) { fprintf(stderr, "%s failed\n", #name); return 1; }
    LEARNING_TESTS(CHECK_CASE)
    puts("WaddleBrain learning tests passed.");
}
#endif
