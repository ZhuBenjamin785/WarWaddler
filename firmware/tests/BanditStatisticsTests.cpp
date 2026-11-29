#include "ContextFixtures.h"
#include "AutonomousController.h"

#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <chrono>

namespace {
using namespace waddleBrain;
using namespace contextFixtures;

constexpr OperatingProfile profiles[] = {
    OperatingProfile::Balanced, OperatingProfile::Economy, OperatingProfile::Performance
};

PerformanceEvaluation sample(ContextKey context, OperatingProfile action, float utility) {
    PerformanceEvaluation result;
    result.endMs = 60000;
    result.reason = EvaluationEnd::Duration;
    result.fullWindow = result.sufficientEvidence = result.comparable = result.suitableForLearning = true;
    result.reliability = ReliabilityConstraint::Passed;
    result.rewardVersion = RewardConfig{}.version;
    fixedRewardComposition(result, utility);
    result.profile = action;
    result.context.opening = result.context.closing = context;
    result.context.matching = 12;
    result.raw.gpsSentences = 60;
    result.raw.gpsLiveMs = 60000;
    result.reward.set(utility);
    return result;
}

bool near(float lhs, float rhs) { return fabsf(lhs - rhs) < .0001f; }

void momentsAndIntegrity() {
    LearningEntry varying, constant;
    assert(varying.variance() < 0 && varying.strength() == EvidenceStrength::Unknown);
    assert(varying.update(0) && varying.variance() < 0);
    assert(varying.update(.5f) && varying.update(1));
    for (unsigned i = 0; i < 3; ++i) assert(constant.update(.5f));
    assert(varying.valid() && constant.valid() && near(varying.m2, .5f));
    assert(near(varying.measuredMean, constant.measuredMean) && near(varying.variance(), .25f));
    assert(constant.variance() == 0 && varying.uncertainty() > constant.uncertainty());
    const float invalid[] = {NAN, INFINITY, -.01f, 1.01f};
    for (const auto value : invalid) assert(!varying.update(value));
    assert(varying.measured == 3 && varying.experiences == 3);
    LearningEntry stable;
    for (unsigned i = 0; i < 200000; ++i) assert(stable.update(i % 2 ? .5001f : .4999f));
    assert(stable.valid() && fabsf(stable.variance() - 1e-8f) < 1e-10f);
    LearningEntry saturated;
    saturated.experiences = UINT32_MAX - 1;
    assert(saturated.update(1) && !saturated.update(1) && saturated.valid());
    assert(saturated.experiences == UINT32_MAX && saturated.measured == 1);

    LearningEngine engine;
    const ContextKey key(21);
    auto complete = sample(key, OperatingProfile::Performance, .8f);
    auto terminal = complete;
    terminalOutcome(terminal);
    assert(LearningEngineTestAccess::submit(engine, complete) == ExperienceResult::Learned);
    assert(LearningEngineTestAccess::submit(engine, terminal) == ExperienceResult::ReliabilityFailureRecorded);
    auto rejected = terminal;
    rejected.failure.primary = observeFailure(FailureType::StorageIo, rejected.endMs);
    assert(LearningEngineTestAccess::submit(engine, rejected) == ExperienceResult::UnconfirmedFailure);
    rejected = complete;
    ++rejected.configurationId;
    assert(LearningEngineTestAccess::submit(engine, rejected) == ExperienceResult::IncompatibleConfiguration);
    const auto& entry = *engine.inspect(key, OperatingProfile::Performance);
    assert(entry.measured == 2 && entry.outings == 1 && near(entry.measuredMean, .4f));
    assert(near(entry.variance(), .32f));
}

void coverageAndReplay() {
    const ContextKey key(21);
    LearningConfig noProbes;
    noProbes.epsilon = 0;
    noProbes.lifetimePolicy = true;
    LearningEngine clustered(noProbes), spread(noProbes), nearTie(noProbes), oneArm(noProbes);
    assert(spread.recommend(key).reason == RecommendationReason::ColdStart);
    assert(spread.recommend({}).reason == RecommendationReason::InvalidContext);
    assert(spread.recommend(key, 0).profile == OperatingProfile::Count);
    assert(spread.recommend(key, profileAction(OperatingProfile::Economy)).profile == OperatingProfile::Count);
    for (unsigned outing = 0; outing < 8; ++outing) {
        LearningEngineTestAccess::beginOuting(spread);
        LearningEngineTestAccess::beginOuting(nearTie);
        LearningEngineTestAccess::beginOuting(oneArm);
        for (unsigned window = 0; window < 3; ++window) {
            for (unsigned i = 0; i < profileCount; ++i) {
                const float utility = i == 2 ? .87f : .55f + .04f * i;
                const auto evidence = sample(key, profiles[i], utility);
                assert(LearningEngineTestAccess::submit(clustered, evidence) == ExperienceResult::Learned);
                assert(LearningEngineTestAccess::submit(spread, evidence) == ExperienceResult::Learned);
                const auto tied = sample(key, profiles[i], .72f + .005f * i);
                assert(LearningEngineTestAccess::submit(nearTie, tied) == ExperienceResult::Learned);
                if (i == 2) assert(LearningEngineTestAccess::submit(oneArm, evidence) == ExperienceResult::Learned);
            }
        }
    }
    const auto& sameOuting = *clustered.inspect(key, OperatingProfile::Performance);
    const auto& repeatedOutings = *spread.inspect(key, OperatingProfile::Performance);
    assert(sameOuting.measured == repeatedOutings.measured && sameOuting.largestOuting == 24);
    assert(sameOuting.outings == 1 && repeatedOutings.outings == 8 && repeatedOutings.largestOuting == 3);
    assert(sameOuting.uncertainty() > repeatedOutings.uncertainty());
    assert(clustered.recommend(key).strength == EvidenceStrength::Limited);
    assert(spread.recommend(key).strength == EvidenceStrength::Established);
    assert(nearTie.recommend(key).strength == EvidenceStrength::Developing);
    assert(oneArm.recommend(key).strength == EvidenceStrength::Limited);
    assert(spread.recommend(key, profileAction(OperatingProfile::Balanced)).strength == EvidenceStrength::Limited);

    LearningConfig historical;
    historical.lifetimePolicy = true;
    LearningEngine first(historical, 761), second(historical, 761);
    const auto initial = sample(key, defaultProfile, .6f);
    LearningEngineTestAccess::submit(first, initial);
    LearningEngineTestAccess::submit(second, initial);
    const auto startRate = first.recommend(key).explorationProbability;
    second.recommend(key);
    unsigned probes[profileCount]{};
    unsigned exploit = 0, coverage = 0, uncertainty = 0;
    const uint8_t mask = allProfileActions & ~profileAction(OperatingProfile::Performance);
    for (unsigned i = 0; i < 1600; ++i) {
        if (i % 5 == 0) {
            LearningEngineTestAccess::beginOuting(first);
            LearningEngineTestAccess::beginOuting(second);
        }
        const auto a = first.recommend(key, mask);
        const auto b = second.recommend(key, mask);
        assert(a.profile == b.profile && a.reason == b.reason && a.probe == b.probe &&
               a.explorationProbability == b.explorationProbability);
        assert(mask & profileAction(a.profile));
        if (a.reason == RecommendationReason::Exploration) {
            ++probes[profileIndex(a.profile)];
            if (a.probe == ExplorationKind::Coverage) ++coverage;
            if (a.probe == ExplorationKind::Uncertainty) ++uncertainty;
        } else if (a.reason == RecommendationReason::Exploitation) {
            ++exploit;
            assert(near(a.decisionScore[profileIndex(a.profile)],
                        first.inspect(key, a.profile)->estimatedReward));
        }
        const auto observation = sample(key, a.profile, a.profile == defaultProfile ? .85f : .2f);
        assert(LearningEngineTestAccess::submit(first, observation) == ExperienceResult::Learned);
        assert(LearningEngineTestAccess::submit(second, observation) == ExperienceResult::Learned);
    }
    assert(startRate > .19f && near(first.recommend(key, mask).explorationProbability, .01f));
    assert(probes[profileIndex(defaultProfile)] && probes[profileIndex(OperatingProfile::Economy)]);
    assert(exploit > 1300 && coverage && uncertainty);
}

unsigned commas(const char* text) {
    unsigned count = 0;
    for (; *text; ++text) count += *text == ',';
    return count;
}

void evidenceRows() {
    LiveLearning learning;
    learning.toggle();
    learning.toggle();
    const auto economy = OperatingProfile::Economy;
    const auto mask = profileAction(economy);
    const auto proposal = makeProfileRecommendation(0, 0, ContextKey(21), economy, learning, mask);
    assert(proposal.recommendation.eligible == mask && proposal.recommendation.profile == economy &&
           proposal.reason == ShadowReason::ColdStart);
    char buffer[1024];
    assert(formatShadowEvent(buffer, sizeof(buffer), "R0000001", 0, 0, ShadowEvent::Decision, proposal, economy));
    assert(commas(buffer) == commas(shadowCsvHeader) && strstr(buffer, "No outcomes for eligible profiles"));
    assert(strstr(shadowCsvHeader, "economy_measured,economy_outings,economy_largest_outing,economy_utility_sd"));
    AutonomousDecision decision;
    decision.proposal = proposal;
    decision.proposal.recommendation.reason = RecommendationReason::Exploration;
    decision.proposal.recommendation.probe = ExplorationKind::Uncertainty;
    decision.proposal.recommendation.bonus[0] = .26f;
    decision.proposal.recommendation.decisionScore[0] = 1.06f;
    decision.proposal.estimates[0].update(.8f);
    decision.hasRecommendation = true;
    assert(formatAutonomousEvent(buffer, sizeof(buffer), "R0000001", 0, 0, "decision", decision));
    assert(commas(buffer) == commas(autonomousCsvHeader) && strstr(buffer, "uncertainty") && strstr(buffer, "0.26000,1.06000"));
}

enum class Policy { Fixed, Ucb, Conservative, Hybrid };

struct Workload {
    const char* name;
    float means[3];
    float noise;
    unsigned block, sparseEvery, faultPct, interruptPct;
    bool restrictPerformance;
};

struct Choice {
    OperatingProfile profile = defaultProfile;
    bool probe = false, established = false;
};

uint32_t mix(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    return value ^ (value >> 16);
}

float uniform(uint32_t value) { return float(mix(value) >> 8) / 16777216.0f; }

float expected(const Workload& scenario, unsigned i, bool secondary) {
    const float mean = secondary ? scenario.means[2 - i] : scenario.means[i];
    return i == 2 ? mean * (1 - scenario.faultPct * .01f) : mean;
}

Choice reference(Policy policy, LearningEngine& engine, ContextKey context, uint8_t mask, uint32_t entropy) {
    Choice choice;
    const auto estimates = engine.estimates(context, mask);
    unsigned candidates[3], under[3], count = 0, n = 0;
    uint32_t least = UINT32_MAX;
    float best = -1, runnerUp = -1;
    for (unsigned i = 0; i < profileCount; ++i) {
        const auto profile = profiles[i];
        if (!(mask & profileAction(profile))) continue;
        candidates[count++] = i;
        const auto& arm = *engine.inspect(context, profile);
        if (arm.experiences < least) {
            least = arm.experiences;
            n = 0;
        }
        if (arm.experiences == least) under[n++] = i;
        if (arm.experiences < 3) continue;
        if (arm.estimatedReward > best) {
            runnerUp = best;
            best = arm.estimatedReward;
            choice.profile = profile;
        } else if (arm.estimatedReward > runnerUp) {
            runnerUp = arm.estimatedReward;
        }
    }
    const unsigned draw = mix(entropy + 1);
    if (policy == Policy::Fixed) {
        if (uniform(entropy) < .2f) {
            choice.profile = profiles[least < 3 ? under[draw % n] : candidates[draw % count]];
            choice.probe = true;
        } else if (runnerUp >= 0) {
            choice.established = fminf(1, least / 20.f) * fminf(1, (best - runnerUp) / .15f) >= .75f;
        }
        return choice;
    }
    if (policy == Policy::Conservative && !estimates.experiences) return choice;
    const auto greedy = choice.profile;
    const float logTotal = policy == Policy::Ucb ? logf(float(estimates.experiences) + 1.f) : 0;
    float bestIndex = -FLT_MAX;
    for (unsigned k = 0; k < count; ++k) {
        const auto profile = profiles[candidates[k]];
        const auto& arm = *engine.inspect(context, profile);
        const float index = policy == Policy::Ucb
            ? (arm.experiences ? arm.estimatedReward + sqrtf(2 * logTotal / arm.experiences) : FLT_MAX)
            : (arm.experiences < 3 ? 1.01f : fminf(1.f, arm.estimatedReward + .4f * arm.uncertainty()));
        if (index > bestIndex) {
            bestIndex = index;
            choice.profile = profile;
        }
    }
    choice.probe = least < 3 || choice.profile != greedy;
    return choice;
}

struct Totals {
    double utility = 0, regret = 0, timeNs = 0;
    unsigned probes = 0, firstIdentified = 0, found = 0, wrongStrong = 0, strong = 0, violations = 0;
};

void simulate(const Workload& scenario, Policy policy, Totals& total, uint32_t seed, unsigned steps) {
    LearningConfig historical;
    historical.lifetimePolicy = true;
    LearningEngine engine(historical, mix(seed));
    const ContextKey mainContext(21), secondaryContext(67);
    using Clock = std::chrono::steady_clock;
    unsigned firstIdentified = steps;
    bool found = false;
    for (unsigned step = 0; step < steps; ++step) {
        if (step % 6 == 0) LearningEngineTestAccess::beginOuting(engine);
        const bool secondary = scenario.sparseEvery && (step + 1) % scenario.sparseEvery == 0;
        const auto key = secondary ? secondaryContext : mainContext;
        uint8_t mask = allProfileActions;
        if (scenario.restrictPerformance && step % 24 < 6) mask &= ~profileAction(OperatingProfile::Performance);
        if (scenario.restrictPerformance && step < 240 && secondary) mask = profileAction(defaultProfile);
        const auto start = Clock::now();
        Choice choice;
        if (policy == Policy::Hybrid) {
            const auto result = engine.recommend(key, mask);
            choice.profile = result.profile;
            choice.probe = result.reason == RecommendationReason::Exploration;
            choice.established = result.strength == EvidenceStrength::Established;
        } else {
            choice = reference(policy, engine, key, mask, mix(seed + step * 137u));
        }
        total.timeNs += std::chrono::duration<double, std::nano>(Clock::now() - start).count();
        if (!(mask & profileAction(choice.profile))) {
            ++total.violations;
            choice.profile = defaultProfile;
        }
        total.probes += choice.probe;
        unsigned selected = 0;
        float optimum = 0;
        const auto environmental = mix(seed ^ (0x9e3779b9u * (step + 1)));
        for (unsigned i = 0; i < profileCount; ++i) {
            if (profiles[i] == choice.profile) selected = i;
            if (mask & profileAction(profiles[i])) optimum = fmaxf(optimum, expected(scenario, i, secondary));
        }
        const float expectedUtility = expected(scenario, selected, secondary);
        total.strong += choice.established;
        if (choice.established && optimum > expectedUtility + .0001f) ++total.wrongStrong;
        if (mix(environmental + 97) % 100 < scenario.interruptPct) {
            auto excluded = sample(key, choice.profile, .5f);
            excluded.failure.record(observeFailure(FailureType::StorageIo, excluded.endMs));
            excluded.fullWindow = false;
            const auto rejected = LearningEngineTestAccess::submit(engine, excluded);
            assert(rejected != ExperienceResult::Learned && rejected != ExperienceResult::ReliabilityFailureRecorded);
            continue;
        }
        const auto noiseKey = mix(seed ^ ((step / scenario.block + 1) * 39163u));
        const float base = secondary ? scenario.means[2 - selected] : scenario.means[selected];
        const float signedNoise = uniform(noiseKey + selected * 7831) < .5f ? -scenario.noise : scenario.noise;
        const bool failure = selected == 2 && mix(environmental + 563) % 100 < scenario.faultPct;
        const float utility = failure ? 0 : base + signedNoise;
        assert(utility >= 0 && utility <= 1);
        auto observation = sample(key, choice.profile, utility);
        if (failure) terminalOutcome(observation);
        assert(LearningEngineTestAccess::submit(engine, observation) ==
               (failure ? ExperienceResult::ReliabilityFailureRecorded : ExperienceResult::Learned));
        total.utility += utility;
        total.regret += optimum - expectedUtility;
        if (!found && !secondary && mask == allProfileActions) {
            float empiricalBest = -1, empiricalUtility = 0;
            bool enough = true;
            for (unsigned i = 0; i < profileCount; ++i) {
                const auto& arm = *engine.inspect(key, profiles[i]);
                if (arm.experiences < 3) enough = false;
                if (arm.estimatedReward > empiricalBest) {
                    empiricalBest = arm.estimatedReward;
                    empiricalUtility = expected(scenario, i, false);
                }
            }
            if (enough && near(empiricalUtility, optimum)) {
                firstIdentified = step + 1;
                found = true;
            }
        }
    }
    total.firstIdentified += firstIdentified;
    total.found += found;
}

void benchmark() {
    const Workload workloads[] = {
        {"Clear lead", {.52f, .64f, .87f}, .05f, 1, 0, 0, 0, false},
        {"Near tie", {.70f, .73f, .72f}, .12f, 1, 0, 0, 0, false},
        {"Variable", {.59f, .71f, .79f}, .20f, 1, 0, 0, 0, false},
        {"Sparse/late arms", {.54f, .67f, .84f}, .09f, 1, 37, 0, 0, true},
        {"Correlated outings", {.57f, .68f, .77f}, .20f, 6, 0, 0, 0, false},
        {"Terminal failures", {.59f, .70f, .88f}, .06f, 1, 0, 32, 0, true},
        {"External interruptions", {.53f, .65f, .85f}, .09f, 1, 0, 0, 40, false}
    };
    const Policy policies[] = {Policy::Fixed, Policy::Ucb, Policy::Conservative, Policy::Hybrid};
    const char* names[] = {"Fixed", "UCB", "Conservative", "Hybrid"};
    constexpr unsigned seeds = 32, steps = 900;
    puts("Workload,Policy,Utility/run,Regret/run,Probe%,Recognition window,Recognized,Wrong established,Established,Mask violations,Host ns");
    for (const auto& scenario : workloads) {
        for (unsigned p = 0; p < sizeof(policies) / sizeof(policies[0]); ++p) {
            Totals total;
            for (unsigned seed = 1; seed <= seeds; ++seed)
                simulate(scenario, policies[p], total, mix(seed * 7207u), steps);
            printf("%s,%s,%.2f,%.2f,%.2f,%.1f,%u,%u,%u,%u,%.0f\n", scenario.name, names[p],
                   total.utility / seeds, total.regret / seeds, 100.0 * total.probes / (steps * seeds),
                   double(total.firstIdentified) / seeds, total.found, total.wrongStrong, total.strong,
                   total.violations, total.timeNs / (steps * seeds));
            assert(!total.violations);
        }
    }
}
}

int main() {
    momentsAndIntegrity();
    coverageAndReplay();
    evidenceRows();
    benchmark();
    puts("Stage 8E moments, outing concentration, confidence, safety mask and deterministic replay passed.");
}
