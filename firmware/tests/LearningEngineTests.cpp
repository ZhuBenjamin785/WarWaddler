#include "ContextFixtures.h"
#include "LearningEngine.h"

#include <stdio.h>

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define TEST_FUNCTION constexpr
#else
#define TEST_FUNCTION
#endif

namespace {
using namespace waddleBrain;
using namespace contextFixtures;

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
    fixedRewardComposition(result, reward);
    result.profile = action;
    result.context.movement = context.movement;
    result.context.activity = context.radioActivity;
    result.context.batteryPercent = context.batteryPercent;
    result.context.gpsFixFraction = context.gpsFixFraction;
    evaluatedIn(result.context, context);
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
                    const auto context = testContext(input(movement, static_cast<RadioActivity>(radio), percent, fix));
                    if (!context.valid() || context.index != expected++) return false;
                    for (uint8_t i = 0; i < profileCount; ++i)
                        if (engine.inspect(context, static_cast<OperatingProfile>(i)) !=
                            &engine.table()[context.index * profileCount + i]) return false;
                }
    if (expected != contextCount || testContext(input(movements[0], RadioActivity::Low, 60, .799f)).index != 4)
        return false;
    LearningConfig custom;
    custom.epsilon = 2;
    LearningEngine fallback(custom);
    return testContext(input()).index == 0 && near(fallback.configuration().epsilon, .20f);
}

TEST_FUNCTION bool invalidContextAndColdStart() {
    LearningConfig config;
    config.epsilon = 1;
    LearningEngine engine(config, 55);
    const auto context = testContext(input());
    const auto cold = engine.recommend(context);
    if (cold.profile != defaultProfile || cold.reason != RecommendationReason::ColdStart ||
        !cold.isFallback() || cold.confidence != 0 || engine.estimates(context).gapAvailable) return false;
    auto malformed = input();
    malformed.movement = MovementMode::Unknown;
    if (testContext(malformed).valid()) return false;
    malformed = input();
    malformed.radioActivity.value = static_cast<RadioActivity>(255);
    if (testContext(malformed).valid()) return false;
    malformed = input();
    malformed.radioActivity.valid = false;
    if (testContext(malformed).valid()) return false;
    malformed = input();
    malformed.batteryPercent.valid = false;
    if (testContext(malformed).valid() || testContext(input(MovementMode::Resting, RadioActivity::Low, 101)).valid())
        return false;
    malformed = input();
    malformed.gpsFixFraction.valid = false;
    if (testContext(malformed).valid() ||
        testContext(input(MovementMode::Resting, RadioActivity::Low, 24, -.01f)).valid() ||
        testContext(input(MovementMode::Resting, RadioActivity::Low, 24, 1.01f)).valid()) return false;
    const auto invalid = engine.recommend(ContextKey{999});
    return invalid.profile == defaultProfile && invalid.reason == RecommendationReason::InvalidContext &&
        !engine.estimates(ContextKey{}).valid && !engine.inspect(ContextKey{}, defaultProfile) &&
        !engine.inspect(context, OperatingProfile::Count) && engine.statistics().explorationRecommendations == 0;
}

TEST_FUNCTION bool updateAndVersions() {
    LearningEngine engine;
    const auto env = input();
    const auto key = testContext(env);
    const float ratings[] = {.25f, .75f, 1, 0};
    for (const float rating : ratings)
        if (LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Economy, rating)) != ExperienceResult::Learned) return false;
    auto wrong = experience(env, OperatingProfile::Economy, 1);
    ++wrong.rewardVersion;
    if (LearningEngineTestAccess::submit(engine, wrong) != ExperienceResult::IncompatibleReward ||
        engine.inspect(key, OperatingProfile::Economy)->experiences != 4 ||
        !near(engine.inspect(key, OperatingProfile::Economy)->estimatedReward, .50f) ||
        engine.statistics().experiences != 4 || engine.statistics().rejected != 1 ||
        engine.statistics().exploredContexts != 1 || engine.statistics().exploredActions != 1) return false;
    engine.reset();
    return !engine.statistics().experiences &&
        !engine.inspect(key, OperatingProfile::Economy)->experiences;
}

TEST_FUNCTION bool acceptOnlyAttributableFailures() {
    LearningEngine engine;
    const auto env = input();
    const auto key = testContext(env);
    auto bad = experience(env, OperatingProfile::Performance, 0);
    bad.reliability = ReliabilityConstraint::Failed;
    bad.suitableForLearning = false;
    bad.raw.sdErrors = 1;
    if (LearningEngineTestAccess::submit(engine, bad) != ExperienceResult::UnconfirmedFailure || engine.statistics().experiences) return false;
    auto terminal = experience(env, OperatingProfile::Performance, 0);
    terminalOutcome(terminal);
    auto partial = terminal;
    partial.failure.primary = observeFailure(FailureType::StorageIo, partial.endMs);
    if (LearningEngineTestAccess::submit(engine, partial) != ExperienceResult::UnconfirmedFailure) return false;
    partial = terminal;
    partial.context.changes = 1;
    if (LearningEngineTestAccess::submit(engine, partial) != ExperienceResult::ContextChanged) return false;
    partial = terminal;
    partial.reward.value = .9f;
    if (LearningEngineTestAccess::submit(engine, partial) != ExperienceResult::InvalidReward) return false;
    if (LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Performance, .8f)) != ExperienceResult::Learned ||
        LearningEngineTestAccess::submit(engine, terminal) != ExperienceResult::ReliabilityFailureRecorded) return false;
    return engine.statistics().experiences == 2 && engine.statistics().reliabilityFailures == 1 &&
        engine.statistics().rejected == 4 && near(engine.inspect(key, OperatingProfile::Performance)->estimatedReward, .4f);
}

TEST_FUNCTION bool rejectInconclusiveAndInvalidRewards() {
    LearningEngine engine;
    const auto env = input();
    auto bad = experience(env, OperatingProfile::Balanced, 1);
    bad.sufficientEvidence = false;
    if (LearningEngineTestAccess::submit(engine, bad) != ExperienceResult::Inconclusive) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.comparable = false;
    if (LearningEngineTestAccess::submit(engine, bad) != ExperienceResult::Inconclusive) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.context.opening = ContextKey(0, 1);
    if (LearningEngineTestAccess::submit(engine, bad) != ExperienceResult::InvalidContext) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.reliability = ReliabilityConstraint::Unknown;
    if (LearningEngineTestAccess::submit(engine, bad) != ExperienceResult::Inconclusive) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.raw.sdErrors = 1;
    if (LearningEngineTestAccess::submit(engine, bad) != ExperienceResult::Inconclusive) return false;
    bad = experience(env, OperatingProfile::Count, 1);
    if (LearningEngineTestAccess::submit(engine, bad) != ExperienceResult::InvalidProfile ||
        LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Balanced, 1.01f)) != ExperienceResult::InvalidReward ||
        LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Balanced, -.01f)) != ExperienceResult::InvalidReward) return false;
    bad = experience(env, OperatingProfile::Balanced, 1);
    bad.reward.valid = false;
    return LearningEngineTestAccess::submit(engine, bad) == ExperienceResult::InvalidReward && engine.statistics().rejected == 9 &&
        !engine.statistics().exploredActions;
}

TEST_FUNCTION bool explorationAndSeed() {
    LearningConfig cfg;
    cfg.epsilon = 1;
    LearningEngine engine(cfg, 4242), twin(cfg, 4242);
    const auto env = input();
    const auto key = testContext(env);
    const auto sample = experience(env, OperatingProfile::Balanced, .5f);
    LearningEngineTestAccess::submit(engine, sample);
    LearningEngineTestAccess::submit(twin, sample);
    uint8_t visited = 0;
    for (unsigned i = 0; i < 80; ++i) {
        const auto first = engine.recommend(key);
        const auto repeat = twin.recommend(key);
        if (first.profile != repeat.profile || first.reason != repeat.reason || first.probe != repeat.probe) return false;
        if (first.reason == RecommendationReason::Exploration) visited |= profileAction(first.profile);
    }
    return visited == allProfileActions && engine.statistics().explorationRecommendations > 60;

}

TEST_FUNCTION bool exploitationConfidenceAndTies() {
    LearningConfig config;
    config.epsilon = 0;
    LearningEngine engine(config);
    const auto env = input();
    const auto context = testContext(env);
    LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Performance, .85f));
    if (engine.recommend(context).reason != RecommendationReason::InsufficientEvidence) return false;
    for (int i = 0; i < 2; ++i) LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Performance, .85f));
    const auto partial = engine.recommend(context);
    if (partial.profile != OperatingProfile::Performance || partial.reason != RecommendationReason::Exploitation ||
        partial.strength != EvidenceStrength::Limited) return false;
    for (int i = 0; i < 3; ++i) {
        LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Economy, .65f));
        LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Balanced, .75f));
    }
    const auto estimates = engine.estimates(context);
    const auto chosen = engine.recommend(context);
    if (!estimates.gapAvailable || !near(estimates.rewardGap, .10f) || chosen.strength != EvidenceStrength::Limited ||
        estimates.experiences != 9 || !estimates.actions[0].sufficientlyExplored ||
        !near(engine.statistics().contextCoverage(), 1.0f / contextCount) ||
        !near(engine.statistics().actionCoverage(), 3.0f / contextActionCount)) return false;
    engine.reset();
    for (uint8_t i = 0; i < profileCount; ++i)
        for (int count = 0; count < 3; ++count)
            LearningEngineTestAccess::submit(engine, experience(env, static_cast<OperatingProfile>(i), .50f));
    const auto tie = engine.recommend(context);
    return tie.profile == OperatingProfile::Balanced && tie.reason == RecommendationReason::Exploitation &&
        tie.strength == EvidenceStrength::Limited && engine.statistics().exploitationRecommendations == 1;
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
        const auto context = testContext(env);
        for (int step = 0; step < 500; ++step) {
            if (step % 5 == 0) LearningEngineTestAccess::beginOuting(engine);
            const auto choice = engine.recommend(context);
            const auto* action = engine.inspect(context, choice.profile);
            const float variation = action->experiences % 2 ? .02f : -.02f;
            if (LearningEngineTestAccess::submit(engine, experience(env, choice.profile, reward[scene][profileIndex(choice.profile)] + variation)) !=
                ExperienceResult::Learned) return false;
        }
        int exploitations = 0;
        for (int step = 0; step < 100; ++step) {
            const auto choice = engine.recommend(context);
            if (choice.reason != RecommendationReason::Exploitation) continue;
            if (profileIndex(choice.profile) != scene || choice.confidence <= 0) return false;
            ++exploitations;
        }
        if (exploitations < 60 || exploitations > 100) return false;
    }
    const auto& stats = engine.statistics();
    return stats.experiences == 1500 && stats.exploredContexts == 3 && stats.exploredActions == 9 &&
        stats.explorationRecommendations > 35 && stats.exploitationRecommendations > 1000;
}

TEST_FUNCTION bool boundedCountersAndReset() {
    LearningEntry saturated;
    saturated.experiences = UINT32_MAX - 1;
    saturated.estimatedReward = .50f;
    if (!saturated.update(.50f) || saturated.update(1) || saturated.experiences != UINT32_MAX ||
        saturated.estimatedReward != .50f) return false;
    LearningEngine engine;
    const auto env = input();
    LearningEngineTestAccess::submit(engine, experience(env, OperatingProfile::Economy, .9f));
    engine.recommend(testContext(env));
    engine.reset();
    const auto& stats = engine.statistics();
    if (stats.experiences || stats.exploredContexts || stats.exploredActions || stats.reliabilityFailures ||
        stats.rejected || stats.explorationRecommendations || stats.exploitationRecommendations) return false;
    for (const auto& entry : engine.table()) if (entry.experiences || entry.estimatedReward) return false;
    return true;
}
}

static_assert(LearningEngine::tableBytes() == 18144 && sizeof(LearningEngine) <= 19200, "Bounded memory budget");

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
