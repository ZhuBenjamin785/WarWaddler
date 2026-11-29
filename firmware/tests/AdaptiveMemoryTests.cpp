#include "ContextFixtures.h"

#include <assert.h>
#include <chrono>
#include <math.h>
#include <stdio.h>

namespace {
using namespace waddleBrain;
using namespace contextFixtures;

constexpr ContextKey primary(21), secondary(67);
constexpr unsigned changeAt = 420, horizon = 960, runs = 24;

PerformanceEvaluation observation(ContextKey key, OperatingProfile arm, float reward, uint32_t now) {
    PerformanceEvaluation result;
    result.startMs = now - 60000;
    result.endMs = now;
    result.reason = EvaluationEnd::Duration;
    result.fullWindow = result.sufficientEvidence = result.comparable = result.suitableForLearning = true;
    result.reliability = ReliabilityConstraint::Passed;
    result.rewardVersion = rewardSchemaVersion;
    fixedRewardComposition(result, reward);
    result.profile = arm;
    result.context.opening = result.context.closing = key;
    result.context.matching = 12;
    result.raw.gpsSentences = 60;
    result.raw.gpsLiveMs = 60000;
    result.reward.set(reward);
    return result;
}

void submit(LearningEngine& engine, ContextKey key, OperatingProfile arm, float utility, uint32_t at) {
    assert(LearningEngineTestAccess::submit(engine, observation(key, arm, utility, at)) == ExperienceResult::Learned);
}

bool near(float a, float b, float difference = .0001f) { return fabsf(a - b) < difference; }

void weightedStatistics() {
    AdaptiveEvidence state;
    assert(state.effective() == 0 && state.variance() < 0 && state.valid(0));
    state.update(0, true, .1f);
    assert(state.variance() < 0 && state.effective() == 1);
    state.update(.5f, false, .1f);
    state.update(1, true, .1f);
    assert(near(state.mean, .145f) && near(state.weightSquares, .6742f) && near(state.outingSquares, .82f));
    const float variance = (.81f * .145f * .145f + .09f * .355f * .355f + .10f * .855f * .855f) / (1 - .6742f);
    assert(near(state.variance(), variance) && state.valid(3));
    assert(near(state.effective(), 1 / .82f));
    state.advance(24);
    assert(near(state.effective(), .5f / .82f) && near(state.mean, .145f));
    state.advance(UINT32_MAX);
    assert(state.age == UINT16_MAX && state.strength(false) == EvidenceStrength::Limited);
    for (unsigned i = 0; i < 10000; ++i) state.update(i % 2 ? .5001f : .4999f, i % 4 == 0);
    assert(state.samples == UINT8_MAX && state.valid(10003) && state.age == 0);
    assert(state.variance() >= 0 && state.variance() < .000001f);
    LearningEntry lifetime;
    lifetime.measured = lifetime.experiences = 3000;
    lifetime.estimatedReward = lifetime.measuredMean = .85f;
    lifetime.outings = 300;
    lifetime.largestOuting = 10;
    assert(lifetime.valid() && lifetime.decisionUtility() == .85f && lifetime.adaptive.strength(true) == EvidenceStrength::Limited);
    assert(lifetime.update(.25f) && lifetime.adaptive.mean == .25f && lifetime.estimatedReward > .849f);
    assert(lifetime.decisionUtility() > .6f && lifetime.decisionUtility() < .65f);
    assert(lifetime.update(.25f) && lifetime.update(.25f) && lifetime.decisionUtility() == .25f);
}

void validityAndFreshness() {
    LearningConfig config;
    config.learningRate = .10f;
    config.staleAfter = 12;
    LearningEngine engine(config, 34813);
    const auto economy = OperatingProfile::Economy, performance = OperatingProfile::Performance;
    const uint32_t beforeWrap = UINT32_MAX - 60000;
    for (unsigned i = 0; i < 10; ++i) {
        LearningEngineTestAccess::beginOuting(engine);
        submit(engine, primary, economy, .75f, beforeWrap);
        submit(engine, primary, defaultProfile, .85f, beforeWrap);
        submit(engine, primary, performance, .45f, beforeWrap);
    }
    const auto* balanced = engine.inspect(primary, defaultProfile);
    auto terminal = observation(primary, OperatingProfile::Performance, .45f, beforeWrap + 60000);
    terminalOutcome(terminal);
    assert(LearningEngineTestAccess::submit(engine, terminal) == ExperienceResult::ReliabilityFailureRecorded);
    const auto* speed = engine.inspect(primary, performance);
    assert(near(speed->adaptive.mean, .405f) && speed->experiences == 11 && speed->adaptive.samples == 11);
    auto excluded = terminal;
    excluded.failure.primary = observeFailure(FailureType::CardRemoved, excluded.endMs);
    assert(LearningEngineTestAccess::submit(engine, excluded) == ExperienceResult::ExternalFailure);
    excluded = observation(primary, performance, .9f, terminal.endMs);
    ++excluded.compositionId;
    assert(LearningEngineTestAccess::submit(engine, excluded) == ExperienceResult::IncompatibleComposition);
    assert(speed->adaptive.samples == 11 && near(speed->adaptive.mean, .405f) && speed->adaptive.age == 0);
    engine.noteActivity(primary, terminal.endMs + 1800001u);
    assert(balanced->adaptive.age == 1 && speed->adaptive.age == 1);
    engine.noteActivity(primary, terminal.endMs - 30);
    assert(speed->adaptive.age == 1);

    const uint8_t mask = profileAction(economy) | profileAction(defaultProfile);
    const auto previousPerformance = speed->adaptive.age;
    unsigned stale = 0;
    for (unsigned step = 0; step < 66; ++step) {
        const auto proposal = engine.recommend(primary, mask);
        assert(mask & profileAction(proposal.profile));
        if (proposal.probe == ExplorationKind::Stale) {
            assert(proposal.profile == economy && proposal.explorationProbability == 1);
            ++stale;
        }
        LearningEngineTestAccess::beginOuting(engine);
        submit(engine, primary, defaultProfile, .85f, terminal.endMs + 1800002u + step);
    }
    assert(stale >= 4 && stale <= 7 && speed->adaptive.age == previousPerformance);
    assert(near(engine.inspect(primary, economy)->adaptive.mean, .75f));
    assert(engine.inspect(primary, economy)->adaptive.strength(true) == EvidenceStrength::Limited);
    assert(engine.recommend(ContextKey{}).reason == RecommendationReason::InvalidContext);
}

enum class Pattern { Stable, Abrupt, Gradual, Burst, Deep, Hidden, Near, Variable, Sparse, Interrupted };

struct Workload {
    const char* name;
    Pattern pattern;
    float before[3], after[3];
    float amplitude;
    unsigned noiseBlock;
};

struct Candidate {
    const char* name;
    float alpha;
    uint16_t recheck;
    bool lifetime = false, boost = false;
    Candidate(const char* label, float rate, uint16_t recheckAfter, bool old = false, bool detect = false)
        : name(label), alpha(rate), recheck(recheckAfter), lifetime(old), boost(detect) {}
};

uint32_t mix(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    return value ^ (value >> 16);
}

float uniform(uint32_t value) { return float(mix(value) >> 8) / 16777216.0f; }

bool changes(Pattern pattern) {
    return pattern == Pattern::Abrupt || pattern == Pattern::Gradual || pattern == Pattern::Deep ||
        pattern == Pattern::Hidden || pattern == Pattern::Sparse || pattern == Pattern::Interrupted;
}

float utility(const Workload& scenario, unsigned arm, unsigned step, bool rare) {
    if (rare) return arm == profileIndex(defaultProfile) ? .83f : .48f;
    if (step < changeAt) return scenario.before[arm];
    if (scenario.pattern == Pattern::Burst && step >= changeAt + 5) return scenario.before[arm];
    if (scenario.pattern == Pattern::Gradual) {
        const float progress = fminf(1, (step - changeAt) / 100.f);
        return scenario.before[arm] + progress * (scenario.after[arm] - scenario.before[arm]);
    }
    return scenario.after[arm];
}

struct Result {
    double reward = 0, regret = 0, ns = 0;
    unsigned probes = 0, switches = 0, missed = 0, high = 0, incorrect = 0, stale = 0;
    unsigned delay = 0, adapted = 0, unsafe = 0;
};

void run(const Candidate& candidate, const Workload& scenario, uint32_t seed, Result& total) {
    LearningConfig config;
    config.learningRate = candidate.alpha;
    config.staleAfter = candidate.recheck;
    config.lifetimePolicy = candidate.lifetime;
    config.boost = candidate.boost;
    LearningEngine engine(config, seed);
    uint32_t baseTime = 0;
    if (scenario.pattern == Pattern::Deep) {
        for (unsigned i = 0; i < 2400; ++i) {
            if (i % 6 == 0) LearningEngineTestAccess::beginOuting(engine);
            for (unsigned arm = 0; arm < profileCount; ++arm) {
                baseTime += 60000;
                submit(engine, primary, static_cast<OperatingProfile>(arm), scenario.before[arm], baseTime);
            }
        }
    }
    constexpr unsigned fullMask = allProfileActions;
    auto active = defaultProfile;
    unsigned lastSwitch = 0, right = 0, observed = 0, delay = 0;
    bool adapted = false;
    using Clock = std::chrono::steady_clock;
    for (unsigned step = 0; step < horizon; ++step) {
        if (step % 6 == 0) LearningEngineTestAccess::beginOuting(engine);
        const bool rare = scenario.pattern == Pattern::Sparse && step % 13 == 0;
        const auto key = rare ? secondary : primary;
        const auto now = baseTime + step * 60000;
        // Unavailable alternatives stay outside the oracle and the proposal mask.
        const uint8_t mask = rare ? profileAction(defaultProfile) : fullMask;
        engine.noteActivity(key, now);
        const auto start = Clock::now();
        const auto proposal = engine.recommend(key, mask);
        total.ns += std::chrono::duration<double, std::nano>(Clock::now() - start).count();
        const auto proposed = proposal.profile;
        const bool eligible = (mask & profileAction(proposed)) != 0;
        total.unsafe += !eligible;
        const bool probe = proposal.reason == RecommendationReason::Exploration;
        total.probes += probe;
        total.stale += proposal.probe == ExplorationKind::Stale;
        if (!(mask & profileAction(active))) {
            active = defaultProfile;
            ++total.switches;
            lastSwitch = step;
        } else if (eligible && proposed != active && step - lastSwitch >= 2) {
            const float oldEstimate = proposal.decisionUtility[profileIndex(active)];
            const float challenger = proposal.decisionUtility[profileIndex(proposed)];
            if (proposal.reason != RecommendationReason::Exploitation || oldEstimate < 0 ||
                challenger - oldEstimate > .03f) {
                active = proposed;
                lastSwitch = step;
                ++total.switches;
            }
        }
        if (scenario.pattern == Pattern::Interrupted && mix(seed ^ (7853u * (step + 1))) % 100 < 35) {
            auto failed = observation(key, active, .5f, now + 60000);
            failed.failure.record(observeFailure(FailureType::CardRemoved, failed.endMs));
            assert(LearningEngineTestAccess::submit(engine, failed) == ExperienceResult::ExternalFailure);
            ++total.missed;
            continue;
        }
        const unsigned index = profileIndex(active);
        const float value = utility(scenario, index, step, rare);
        float best = 0;
        for (unsigned arm = 0; arm < profileCount; ++arm)
            if (mask & (1u << arm)) best = fmaxf(best, utility(scenario, arm, step, rare));
        const bool strong = eligible && proposal.strength == EvidenceStrength::Established;
        total.high += strong;
        total.incorrect += strong && best - utility(scenario, profileIndex(proposed), step, rare) > .03f;
        const float noise = scenario.amplitude *
            (2 * uniform(seed ^ (21821u * (step / scenario.noiseBlock + 1))) - 1);
        submit(engine, key, active, value + noise, now + 60000);
        total.reward += value + noise;
        total.regret += best - value;
        const unsigned startAdaptation = changeAt + (scenario.pattern == Pattern::Gradual ? 100 : 0);
        if (!rare && changes(scenario.pattern) && step >= startAdaptation && !adapted) {
            right = ((right << 1) | (best - value < .0001f)) & 4095;
            ++observed;
            unsigned optimalWindows = 0;
            for (unsigned i = right; i; i &= i - 1) ++optimalWindows;
            if (observed >= 12 && optimalWindows >= 9) {
                adapted = true;
                delay = step - startAdaptation + 1;
            }
        }
    }
    if (changes(scenario.pattern)) {
        total.adapted += adapted;
        total.delay += adapted ? delay : horizon - changeAt - (scenario.pattern == Pattern::Gradual ? 100 : 0);
    }
}

void comparisons() {
    const Workload workloads[] = {
        {"Stable", Pattern::Stable, {.52f, .84f, .64f}, {.52f, .84f, .64f}, .08f, 1},
        {"Economy drops", Pattern::Abrupt, {.86f, .66f, .57f}, {.40f, .72f, .85f}, .07f, 1},
        {"Gradual drop", Pattern::Gradual, {.85f, .67f, .61f}, {.43f, .80f, .67f}, .09f, 1},
        {"Temporary disturbance", Pattern::Burst, {.58f, .82f, .62f}, {.58f, .36f, .62f}, .08f, 1},
        {"Deep history", Pattern::Deep, {.84f, .66f, .57f}, {.43f, .72f, .86f}, .08f, 1},
        {"Hidden improvement", Pattern::Hidden, {.52f, .76f, .56f}, {.52f, .76f, .89f}, .07f, 1},
        {"Near equivalents", Pattern::Near, {.73f, .74f, .72f}, {.73f, .74f, .72f}, .11f, 1},
        {"Variable outings", Pattern::Variable, {.50f, .74f, .62f}, {.50f, .74f, .62f}, .23f, 6},
        {"Sparse context", Pattern::Sparse, {.84f, .70f, .59f}, {.51f, .69f, .85f}, .07f, 1},
        {"Interruption", Pattern::Interrupted, {.87f, .68f, .60f}, {.41f, .73f, .85f}, .08f, 1}
    };
    const Candidate candidates[] = {
        {"8E", .10f, 0, true}, {"alpha .02", .02f, 36}, {"alpha .05", .05f, 36},
        {"alpha .10", .10f, 36}, {"alpha .15", .15f, 36},
        {"age 24", .10f, 24}, {"age 48", .10f, 48}, {"alpha .10 age 60", .10f, 60},
        {"release", adaptiveLearningRate, reexploreAfter}, {"alpha .15 age 60", .15f, 60}, {"random only", .10f, 0},
        {"deviation boost", .10f, 36, false, true}
    };
    puts("Workload,Policy,Utility,Regret,Delay,Adapted,Explore%,Stale%,Switch%,Wrong established,Established,Excluded,Mask violations,Host ns");
    for (const auto& scenario : workloads) {
        for (const auto& candidate : candidates) {
            Result result;
            for (unsigned seed = 1; seed <= runs; ++seed) run(candidate, scenario, mix(seed * 17159u), result);
            const double pct = 100.0 / (runs * horizon);
            printf("%s,%s,%.2f,%.2f,%.1f,%u,%.2f,%.2f,%.2f,%u,%u,%u,%u,%.0f\n", scenario.name, candidate.name,
                   result.reward / runs, result.regret / runs, double(result.delay) / runs, result.adapted,
                   pct * result.probes, pct * result.stale, pct * result.switches, result.incorrect, result.high,
                   result.missed, result.unsafe, result.ns / (runs * horizon));
            assert(!result.unsafe);
        }
    }
}

void compareUpdateMethods() {
    // Compare the estimates themselves on the same stream. Adaptive policy
    // effects and costs of acquiring an outcome are measured separately.
    constexpr unsigned window = 16, steps = 480, shift = 180;
    double ewmaError[2]{}, windowError[2]{};
    unsigned ewmaDelay = 0, windowDelay = 0;
    for (unsigned seed = 1; seed <= runs; ++seed) {
        AdaptiveEvidence stream;
        float ring[window]{}, sum = 0;
        unsigned delayEwma = steps - shift, delayWindow = steps - shift;
        for (unsigned step = 0; step < steps; ++step) {
            const float mean = step < shift ? .78f : .49f;
            const float sample = mean + .18f * (2 * uniform(seed * 5791u + step) - 1);
            const unsigned slot = step % window;
            sum += sample - ring[slot];
            ring[slot] = sample;
            stream.update(sample, step % 6 == 0);
            const float rolling = sum / (step >= window ? window : step + 1);
            const unsigned phase = step < shift ? 0 : 1;
            const float errorEwma = stream.mean - mean, errorWindow = rolling - mean;
            ewmaError[phase] += errorEwma * errorEwma;
            windowError[phase] += errorWindow * errorWindow;
            if (phase && fabsf(errorEwma) < .05f && delayEwma == steps - shift) delayEwma = step - shift + 1;
            if (phase && fabsf(errorWindow) < .05f && delayWindow == steps - shift) delayWindow = step - shift + 1;
        }
        ewmaDelay += delayEwma;
        windowDelay += delayWindow;
    }
    printf("Estimate-only comparison (stable MSE, post-shift MSE, windows to first within 0.05)\n");
    printf("EWMA,%.6f,%.6f,%.1f\n", ewmaError[0] / (runs * shift), ewmaError[1] / (runs * (steps - shift)),
           double(ewmaDelay) / runs);
    printf("Trailing 16,%.6f,%.6f,%.1f\n", windowError[0] / (runs * shift), windowError[1] / (runs * (steps - shift)),
           double(windowDelay) / runs);
}
}

int main() {
    weightedStatistics();
    validityAndFreshness();
    comparisons();
    compareUpdateMethods();
    puts("Stage 8F weighted moments, lifetime preservation, eligibility, stale probes and rollover passed.");
}
