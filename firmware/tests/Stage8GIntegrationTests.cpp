#include "AutonomousController.h"
#include "MemoryBrainFiles.h"

#include <algorithm>
#include <assert.h>
#include <chrono>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
using namespace waddleBrain;
using brainFixtures::MemoryCard;
using HostClock = std::chrono::steady_clock;

constexpr uint32_t minute = rewardContract::windowMs;
constexpr unsigned seeds = 12;
constexpr char sessionName[] = "R0000001";

uint32_t mixed(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

enum class Policy { Economy, Balanced, Performance, Statistical, Adaptive };
enum class Incident { None, Terminal, Io, Removal, Manual };

struct Environment {
    const char* name;
    float speed;
    uint16_t wifiCount, bleCount;
    uint16_t wifiMs, bleMs, schedulerWorkMs;
    uint8_t battery;
    unsigned missedFixEvery;
};

constexpr Environment worlds[] = {
    {"quiet stationary", 0, 8, 4, 1500, 2000, 0, 83, 0},
    {"dense walking", 3, 40, 22, 3300, 2500, 1100, 64, 0},
    {"processing pressure", 3, 40, 22, 3400, 2600, 2000, 58, 0},
    {"moderate cycling", 12, 19, 12, 2200, 2000, 400, 60, 0},
    {"intermittent GPS driving", 28, 42, 21, 3000, 2400, 800, 23, 3},
    {"quiet walking", 3, 8, 4, 1500, 2000, 0, 83, 0},
    {"delayed walking", 3, 40, 22, 3400, 2600, 1600, 62, 0},
    {"dense walking, short sweeps", 3, 40, 22, 1500, 2000, 0, 64, 0}
};
constexpr unsigned worldCount = sizeof(worlds) / sizeof(worlds[0]);
constexpr uint8_t dense = 1, pressure = 2, cycling = 3, driving = 4, quietWalking = 5, delayed = 6, shortDense = 7;

struct Metrics {
    double utility = 0, regret = 0, decisionNs = 0, evaluationNs = 0, formatNs = 0, saveNs = 0;
    uint64_t bytes = 0;
    uint32_t opportunities = 0, attempts = 0, positive = 0, negative = 0, disabled = 0, proposals = 0, probes = 0,
        transitions = 0, wrongEstablished = 0, established = 0, masked = 0, seenDwell = 0, seenCooldown = 0,
        manual = 0, external = 0, uncertain = 0, stable = 0, incomplete = 0, saves = 0, restarts = 0;
    uint32_t maxRow = 0, digest = 0;
    void row(size_t length) {
        assert(length && length <= 1023);
        maxRow = std::max(maxRow, uint32_t(length));
        bytes += length;
    }
};

LearningConfig settings(Policy policy, float alpha, uint16_t freshness) {
    LearningConfig config;
    config.lifetimePolicy = policy == Policy::Statistical;
    config.learningRate = alpha;
    config.staleAfter = freshness;
    return config;
}

struct Rig {
    explicit Rig(Policy policy, uint32_t seed, bool persistModel = false,
                 float alpha = adaptiveLearningRate, uint16_t freshness = reexploreAfter)
        : policy(policy), seed(seed), persist(persistModel), config(settings(policy, alpha, freshness)), learning(config, seed) {
        // Cross millis() rollover in the first hour, then run monotonically.
        now = UINT32_MAX - 30 * minute;
        initial = policy < Policy::Statistical ? static_cast<OperatingProfile>(policy) : defaultProfile;
        profiles.restore(initial, now);
        assert(learning.mode() == LearningMode::Manual);
        card.writeBudget = SIZE_MAX;
    }

    Metrics total;
    Policy policy;
    uint32_t seed;
    bool persist;
    uint32_t now, began = 0, token = 0;
    OperatingProfile initial, measuredProfile = defaultProfile, strongProposal = OperatingProfile::Count;
    LearningDecision lastIntake = LearningDecision::Disabled;
    EvaluationRejection lastRejection = EvaluationRejection::PartialWindow;
    ContextKey lastStart, lastEnd;
    float lastUtility = -1, lastCompleteScore = -1;
    bool active = false;
    size_t brainBytes() const { return card.writtenBytes; }
    size_t brainReads() const { return card.readBytes; }
    const LearningEngine& model() const { return learning.engine(); }

    void open() {
        assert(!active);
        active = true;
        began = now;
        ++token;
        if (policy < Policy::Statistical && profiles.current() != initial &&
            !(controller.restrictedProfiles(now) & profileAction(initial))) {
            assert(profiles.request(initial) && profiles.applyPending(now, true));
            ++total.transitions;
        }
        perception.beginSession();
        motion.beginSession(now);
        profiles.beginSession(now);
        controller.beginSession(now, now - profiles.usage(now).activeMs);
        evaluator.beginSession(now, profiles.current(), token);
        const auto context = perception.snapshot(now);
        evaluator.setOpeningContext(context);
        learning.beginSession(now, context.key(), profiles.current(), token);
        armLearning();
    }

    void close() {
        if (!active) return;
        if (evaluator.cut(now, EvaluationEnd::SessionEnd, profiles.current())) publish(false);
        profiles.endSession(now);
        learning.endSession();
        controller.endSession();
        motion.endSession(now);
        active = false;
    }

    void checkpoint(bool force = false) {
        if (!persist || (!force && !storage.autosaveDue(now, active))) return;
        const auto start = HostClock::now();
        const auto generation = storage.generation();
        assert(storage.execute(BrainCommand::Save, active, true, now, card, learning));
        total.saveNs += std::chrono::duration<double, std::nano>(HostClock::now() - start).count();
        total.saves += generation != storage.generation();
    }

    void restart() {
        assert(persist);
        close();
        checkpoint(true);
        const auto previous = learning.engine().statistics().experiences;
        const auto generation = storage.generation();
        storage = BrainStorage{};
        learning = LiveLearning(config, mixed(seed + token));
        controller = AutonomousController{};
        motion.suspendGps(now);
        perception = EnvironmentalPerception{};
        profiles.restore(initial, now);
        assert(storage.load(card, learning) && storage.generation() == generation);
        assert(learning.mode() == LearningMode::Manual && !controller.running());
        assert(model().statistics().experiences == previous);
        for (const auto& entry : model().table())
            if (entry.adaptive.samples) assert(entry.adaptive.age >= restoredEvidenceAge);
        ++total.restarts;
    }

    void next(uint8_t world, uint16_t addedWork = 0, Incident incident = Incident::None,
              bool gpsOutage = false, uint8_t dropBurst = 0) {
        if (!active) open();
        ++total.opportunities;
        armLearning();
        strongProposal = OperatingProfile::Count;
        const auto frozen = perception.snapshot(now);
        propose(frozen);
        measuredProfile = profiles.current();
        lastUtility = lastCompleteScore = -1;
        const auto& environment = worlds[world];
        const uint32_t duration = minute;
        const auto& cfg = profiles.configuration();
        const uint32_t cycle = environment.wifiMs + environment.bleMs + cfg.scanRestMs +
            environment.schedulerWorkMs + addedWork;
        const uint32_t radioEnd = environment.wifiMs + environment.bleMs;
        uint32_t nextFrame = 0;
        bool confirmed = false;
        for (uint32_t offset = 0; offset < duration; offset += 50) {
            const uint32_t at = now + offset;
            const uint32_t phase = offset % cycle;
            // Frames and discovery work are synthetic event counts. The production scheduler
            // provides cadence and rest, and the evaluator measures the actual simulated intervals.
            if (phase == 0 && offset + radioEnd < duration) {
                perception.beginRound();
                evaluator.startRadio(at);
            }
            if (phase == environment.wifiMs && offset + environment.bleMs < duration) {
                evaluator.endRadio(at, RadioSource::Wifi, true);
                perception.observeScan(RadioSource::Wifi, environment.wifiCount, environment.wifiMs, false);
                evaluator.startRadio(at);
            }
            if (phase == radioEnd) {
                evaluator.endRadio(at, RadioSource::Ble, true);
                perception.observeScan(RadioSource::Ble, environment.bleCount, environment.bleMs, false);
                perception.finishRound(at);
                evaluator.observeScanCycle(cycle);
                evaluator.observeRecords(8, 0);
                evaluator.observeResultWork(420 + environment.wifiCount * 24);
                evaluator.observeSdSync(900);
            }
            if (offset == 40000 && dropBurst) evaluator.observeRecords(0, dropBurst);
            if (offset == 30000 && incident == Incident::Manual) {
                controller.leave(at, profiles.current(), AutoReason::ManualOverride);
                learning.returnToManual();
                ++total.manual;
            }
            if (offset == 42000 && (incident == Incident::Removal || incident == Incident::Io)) {
                evaluator.observeSdError();
                evaluator.recordFailure(observeFailure(incident == Incident::Removal ? FailureType::CardRemoved :
                    FailureType::StorageIo, at), FailureSafety::StopRecording);
                controller.signalRecordingFault();
                assert(!controller.consider(ShadowDecision{}, at, allProfileActions, false));
                assert(evaluator.cut(at, EvaluationEnd::Interrupted, profiles.current()));
                publish(true);
                controller.leave(at, profiles.current(), AutoReason::RecordingFault);
                learning.returnToManual();
                break;
            }
            if (offset == 42000 && incident == Incident::Terminal && profiles.current() == OperatingProfile::Performance &&
                frozen.key().valid() && perception.snapshot(at).key().index == frozen.key().index) {
                ProfileWorkEvidence work;
                work.durationMs = 2250;
                work.scheduleAgeMs = 70;
                work.activeIntervalMs = cfg.dashboardMs;
                work.baselineIntervalMs = OperatingProfiles::available()[profileIndex(defaultProfile)].dashboardMs;
                work.isolated = true;
                const auto fault = observeScopedFailure(FailureType::ProfileDeadline, at + work.durationMs, work.durationMs, work);
                assert(evaluator.terminate(fault, perception.snapshot(at)));
                publish(true);
                assert(controller.restrictedProfiles(at + work.durationMs) & profileAction(OperatingProfile::Performance));
                controller.leave(at + work.durationMs, profiles.current(), AutoReason::ServiceDeadline);
                learning.returnToManual();
                confirmed = true;
                break;
            }

            const bool lost = gpsOutage && offset >= 18000 && offset < 45000;
            const bool staleGps = environment.missedFixEvery && (offset / 1000) % environment.missedFixEvery == 0;
            const bool delayedService = environment.schedulerWorkMs + addedWork >= 1600 &&
                phase >= radioEnd && phase < radioEnd + 250;
            if (!delayedService) evaluator.observeLoop(at, false);
            while (nextFrame <= offset) {
                if (!delayedService) evaluator.observeDisplayFrame();
                nextFrame += cfg.dashboardMs;
            }
            if (offset % 1000 == 0) {
                if (!lost && !staleGps) motion.observeSpeed(at, environment.speed);
                motion.update(at);
                perception.observeMovement(motion.state());
                perception.observeGps(at, lost ? UINT32_MAX : 0, (lost || staleGps) ? UINT32_MAX : 0, false);
                evaluator.observeGpsStatus(at, perception.gpsObservation(), 0);
                evaluator.observeGps(at, (lost || staleGps) ? UINT32_MAX : 0, lost ? UINT32_MAX : 0, lost ? 0 : 1, 0);
                telemetry.batteryPercent.set(environment.battery, at);
                evaluator.observeContext(at, motion.state(), telemetry, 70000, perception.snapshot(at));
                if (offset % 5000 == 0) {
                    perception.observeBattery(at, environment.battery);
                    evaluator.observeBattery(environment.battery, 3600 + environment.battery * 5);
                }
            }
        }
        now += duration;
        if (incident == Incident::Removal || incident == Incident::Io || confirmed) {
            close();
            if (confirmed && controller.restrictedProfiles(now) & profileAction(profiles.current())) {
                assert(profiles.request(defaultProfile) && profiles.applyPending(now, true));
                ++total.transitions;
            }
        } else {
            const auto closing = perception.snapshot(now);
            const auto clock = HostClock::now();
            assert(evaluator.advance(now, &closing));
            total.evaluationNs += std::chrono::duration<double, std::nano>(HostClock::now() - clock).count();
            publish(false);
            evaluator.setOpeningContext(closing);
            learning.openWindow(now, closing.key(), profiles.current());
        }
        checkpoint();
    }

    void endOuting() {
        close();
        if (persist) {
            storage.waddleCompleted(now);
            checkpoint(true);
        }
    }

private:
    const LearningConfig config;
    LiveLearning learning;
    BrainStorage storage;
    MemoryCard card;
    MovementTracker motion;
    EnvironmentalPerception perception;
    TelemetrySnapshot telemetry;
    PerformanceEvaluator evaluator;
    OperatingProfiles profiles;
    AutonomousController controller;

    void armLearning() {
        const auto mode = policy >= Policy::Statistical ? LearningMode::Autonomous : LearningMode::Learning;
        if (learning.mode() == mode) return;
        while (learning.mode() != mode) learning.toggle();
        if (mode == LearningMode::Autonomous) controller.enable();
    }

    void propose(const ContextSnapshot& opening) {
        controller.expireFailureHistory(now);
        if (policy < Policy::Statistical) return;
        if (controller.faulted()) {
            controller.leave(now, profiles.current(), AutoReason::RecordingFault);
            learning.returnToManual();
            close();
            open();
            return;
        }
        const auto restricted = controller.restrictedProfiles(now);
        const uint8_t mask = allProfileActions & ~restricted;
        if (restricted) ++total.seenCooldown;
        const auto clock = HostClock::now();
        const auto proposal = makeProfileRecommendation(now, now, opening.key(), profiles.current(), learning, mask);
        total.decisionNs += std::chrono::duration<double, std::nano>(HostClock::now() - clock).count();
        ++total.proposals;
        total.probes += proposal.recommendation.reason == RecommendationReason::Exploration;
        total.masked += proposal.recommendation.profile != OperatingProfile::Count &&
            !(mask & profileAction(proposal.recommendation.profile));
        assert(!(mask & profileAction(proposal.recommendation.profile)) ? proposal.recommendation.isFallback() : true);
        assert(controller.consider(proposal, now, allProfileActions, false));
        const auto& decision = controller.decision();
        if (proposal.recommendation.strength == EvidenceStrength::Established) {
            ++total.established;
            strongProposal = proposal.recommendation.profile;
        }
        total.seenDwell += decision.reason == AutoReason::Dwell;
        char row[1024];
        total.row(formatAutonomousEvent(row, sizeof(row), sessionName, began, now, "decision", decision));
        if (!controller.pending()) return;
        const auto desired = decision.requested;
        assert(mask & profileAction(desired));
        assert(profiles.request(desired));
        controller.requestResult(true);
        assert(!profiles.applyPending(now, false));
        assert(controller.validatePending(now, opening.key(), desired, allProfileActions));
        assert(profiles.applyPending(now, true));
        if (evaluator.cut(now, EvaluationEnd::ProfileChange, profiles.current())) publish(false);
        evaluator.setOpeningContext(opening);
        learning.openWindow(now, opening.key(), profiles.current());
        controller.transitionApplied(now, profiles.current(), now);
        total.row(formatAutonomousEvent(row, sizeof(row), sessionName, began, now, "transition", controller.decision()));
        ++total.transitions;
        if (persist) storage.autonomousTransition(now);
    }

    void publish(bool interrupted) {
        const auto& result = evaluator.record();
        ++total.attempts;
        if (controller.observeFailure(result)) evaluator.markPublishedSafety(FailureSafety::StopAndCooldown);
        const auto before = learning.totals().accepted();
        const bool reported = learning.process(result);
        const auto status = learning.intakeStatus();
        lastIntake = status;
        lastStart = result.context.opening;
        lastEnd = result.context.closing;
        lastRejection = result.rejection;
        if (result.fullWindow && result.canonicalComposition() && result.reliability == ReliabilityConstraint::Passed &&
            result.reward.valid) lastCompleteScore = result.reward.value;
        const auto after = learning.totals().accepted();
        assert(after - before <= 1);
        if (result.fullWindow && result.reliability == ReliabilityConstraint::Failed && controller.running())
            controller.signalRecordingFault();
        total.stable += result.context.stable();
        total.external += status == LearningDecision::ExternalFailure;
        total.uncertain += status == LearningDecision::ContextUnavailable || status == LearningDecision::ContextChanged ||
            status == LearningDecision::InsufficientEvidence;
        total.incomplete += status == LearningDecision::Incomplete;
        total.disabled += status == LearningDecision::Disabled || status == LearningDecision::ModeChanged;
        if (after > before) {
            lastUtility = result.reward.value;
            assert(!interrupted || result.mayLearnTerminal());
            assert(result.efficiencyGate ||
                !result.score(RewardPart::Efficiency).valid || result.score(RewardPart::Efficiency).value == 0);
            total.utility += lastUtility;
            total.positive += status == LearningDecision::Accepted;
            total.negative += status == LearningDecision::Negative;
        }
        total.digest = mixed(total.digest ^ result.sequence ^ (unsigned(measuredProfile) << 24) ^
            (unsigned(status) << 16) ^ uint32_t((lastUtility + 1) * 8192));
        char row[1024];
        const auto clock = HostClock::now();
        total.row(formatEvaluationRow(row, sizeof(row), sessionName, began, result, learningDecisionName(status)));
        if (reported) total.row(formatLearningEvent(row, 352, sessionName, began, learning.event()));
        if (controller.linkEvaluation(result.startMs, result.sequence))
            total.row(formatAutonomousEvent(row, sizeof(row), sessionName, began, result.endMs, "evaluation", controller.decision()));
        total.formatNs += std::chrono::duration<double, std::nano>(HostClock::now() - clock).count();
        assert(!learning.process(result) && learning.intakeStatus() == LearningDecision::DuplicateOutcome &&
               learning.totals().accepted() == after);
        if (persist && reported) storage.markDirty(result.endMs);
    }
};

struct Reference {
    float utility[worldCount][profileCount]{};
    uint8_t best[worldCount]{};
};

Reference calibrateModel() {
    Reference reference;
    for (uint8_t world = 0; world < worldCount; ++world) {
        uint32_t accepted[profileCount]{};
        for (unsigned arm = 0; arm < profileCount; ++arm) {
            Rig rig(static_cast<Policy>(arm), 1);
            float sum = 0;
            unsigned scored = 0;
            for (unsigned window = 0; window < 12; ++window) {
                rig.next(world);
                if (window >= 2 && rig.lastCompleteScore >= 0) {
                    ++scored;
                    sum += rig.lastCompleteScore;
                }
            }
            if (!scored) {
                fprintf(stderr, "Model %s / %s %s %s context %u -> %u\n", worlds[world].name,
                    profileName(static_cast<OperatingProfile>(arm)), learningDecisionName(rig.lastIntake),
                    evaluationRejectionName(rig.lastRejection), rig.lastStart.index, rig.lastEnd.index);
                exit(EXIT_FAILURE);
            }
            reference.utility[world][arm] = sum / scored;
            accepted[arm] = rig.total.positive;
            if (reference.utility[world][arm] > reference.utility[world][reference.best[world]]) reference.best[world] = arm;
        }
        printf("MODEL,%s,%.4f,%.4f,%.4f,%s,%u,%u,%u\n", worlds[world].name, reference.utility[world][0],
            reference.utility[world][1], reference.utility[world][2],
            profileName(static_cast<OperatingProfile>(reference.best[world])), accepted[0], accepted[1], accepted[2]);
    }
    return reference;
}

enum class Workload { Stable, Change, Gradual, Near, Variable, Sparse, Failures, Temporary, SameContext, Count };
constexpr const char* workloads[] = {"stable", "abrupt", "gradual", "near", "variable_outings", "sparse", "failure", "temporary", "same_context"};
constexpr const char* policies[] = {"Economy", "Balanced", "Performance", "8E", "V2"};
constexpr unsigned transitionAt = 84, duration = 240;

struct Window {
    uint8_t world = quietWalking, drop = 0;
    uint16_t extra = 0;
    Incident incident = Incident::None;
    bool gpsLoss = false;
};

Window scenario(Workload workload, unsigned step, uint32_t seed) {
    Window window;
    const auto entropy = mixed(seed ^ (step + 1) * 7919u);
    switch (workload) {
        case Workload::Stable: break;
        case Workload::Change: window.world = step < transitionAt ? quietWalking : dense; break;
        case Workload::Gradual:
            window.world = step < transitionAt ? quietWalking : step < transitionAt + 36 ? delayed : pressure;
            break;
        case Workload::Near: window.world = delayed; window.extra = 50 * (entropy % 3); break;
        case Workload::Variable:
            window.world = mixed(seed + step / 24) & 1 ? dense : quietWalking;
            window.extra = 50 * (mixed(seed ^ (step / 24 + 1) * 137u) % 9);
            window.gpsLoss = entropy % 19 == 0;
            break;
        case Workload::Sparse:
            window.world = step % 49 == 7 ? driving : step % 31 == 18 ? cycling : step < transitionAt ? quietWalking : dense;
            window.gpsLoss = entropy % 47 == 4;
            break;
        case Workload::Failures:
            window.world = step < transitionAt ? quietWalking : pressure;
            if (entropy % 47 == 1) window.incident = Incident::Removal;
            else if (entropy % 41 == 1) window.incident = Incident::Io;
            else if (entropy % 17 == 0) window.incident = Incident::Terminal;
            else if (entropy % 33 == 1) window.drop = 6;
            break;
        case Workload::Temporary:
            window.world = step >= transitionAt && step < transitionAt + 5 ? pressure : quietWalking;
            window.gpsLoss = step == transitionAt + 2;
            break;
        case Workload::SameContext:
            window.world = step < transitionAt ? shortDense : dense;
            break;
        case Workload::Count: break;
    }
    return window;
}

float modelRegret(const Reference& reference, const Window& window, OperatingProfile selected) {
    return reference.utility[window.world][reference.best[window.world]] - reference.utility[window.world][profileIndex(selected)];
}

Metrics benchmark(const Reference& reference, Policy policy, Workload workload, uint32_t seed, unsigned& delay,
                  float alpha = adaptiveLearningRate, uint16_t freshness = reexploreAfter) {
    Rig rig(policy, seed, false, alpha, freshness);
    unsigned streak = 0, tracked = 0;
    const bool changing = workload == Workload::Change || workload == Workload::Gradual || workload == Workload::Sparse ||
        (workload == Workload::SameContext && reference.best[shortDense] != reference.best[dense]);
    const unsigned start = transitionAt + (workload == Workload::Gradual ? 36 : 0);
    delay = changing ? duration - start : 0;
    bool learned = false;
    for (unsigned step = 0; step < duration; ++step) {
        if (step && step % 24 == 0) rig.endOuting();
        const auto window = scenario(workload, step, seed);
        rig.next(window.world, window.extra, window.incident, window.gpsLoss, window.drop);
        if (window.incident != Incident::Removal && window.incident != Incident::Io)
            rig.total.regret += modelRegret(reference, window, rig.measuredProfile);
        if (rig.strongProposal != OperatingProfile::Count)
            rig.total.wrongEstablished += modelRegret(reference, window, rig.strongProposal) > AutonomousConfig{}.minimumImprovement;
        if (changing && !learned && step >= start && window.world == scenario(workload, start, seed).world) {
            ++tracked;
            const bool optimal = profileIndex(rig.measuredProfile) == reference.best[window.world] && rig.lastUtility >= 0;
            streak = ((streak << 1) | optimal) & 4095;
            unsigned correct = 0;
            for (unsigned bits = streak; bits; bits &= bits - 1) ++correct;
            if (tracked >= 12 && correct >= 9) {
                delay = step - start + 1;
                learned = true;
            }
        }
    }
    rig.endOuting();
    return rig.total;
}

double percentile(double* values, unsigned n, double p) {
    std::sort(values, values + n);
    return values[unsigned(p * (n - 1) + .5)];
}

void sensitivity(const Reference& reference) {
    struct Tuning { float alpha; uint16_t age; };
    const Tuning tunings[] = {{.07f, 60}, {.18f, 60}, {.12f, 36}, {.12f, 90}, {adaptiveLearningRate, reexploreAfter}};
    puts("TUNE,workload,alpha,age,utility_p50,regret_p50,switch_p50,delay_p50");
    for (const auto workload : {Workload::SameContext, Workload::Near}) {
        for (const auto& tuning : tunings) {
            double reward[seeds]{}, regret[seeds]{}, switches[seeds]{}, delay[seeds]{};
            for (unsigned i = 0; i < seeds; ++i) {
                unsigned elapsed;
                const auto result = benchmark(reference, Policy::Adaptive, workload, mixed(0x129905u + i * 467u),
                                              elapsed, tuning.alpha, tuning.age);
                reward[i] = result.utility;
                regret[i] = result.regret;
                switches[i] = 100.0 * result.transitions / duration;
                delay[i] = elapsed;
            }
            printf("TUNE,%s,%.2f,%u,%.3f,%.3f,%.2f,%.0f\n", workloads[unsigned(workload)], tuning.alpha, unsigned(tuning.age),
                percentile(reward, seeds, .5), percentile(regret, seeds, .5),
                percentile(switches, seeds, .5), percentile(delay, seeds, .5));
        }
    }
}

void comparative(const Reference& reference) {
    puts("BENCH,workload,policy,utility_p10,p50,p90,regret_p10,p50,p90,delay_p50,adapted,probe_pct,switch_pct,accept_pct,wrong_established,established");
    for (unsigned workload = 0; workload < unsigned(Workload::Count); ++workload) {
        for (unsigned p = 0; p < 5; ++p) {
            double rewards[seeds]{}, regrets[seeds]{}, delays[seeds]{};
            unsigned adapted = 0, probes = 0, proposals = 0, switches = 0, windows = 0, accepted = 0, wrong = 0, strong = 0;
            for (unsigned j = 0; j < seeds; ++j) {
                unsigned delay = 0;
                const auto stats = benchmark(reference, static_cast<Policy>(p), static_cast<Workload>(workload), mixed(0xb7d21u + j * 289u), delay);
                rewards[j] = stats.utility;
                regrets[j] = stats.regret;
                delays[j] = delay;
                const unsigned remaining = workload == unsigned(Workload::Gradual) ? duration - transitionAt - 36 : duration - transitionAt;
                adapted += delay && delay < remaining;
                proposals += stats.proposals;
                probes += stats.probes;
                switches += stats.transitions;
                windows += stats.attempts;
                accepted += stats.positive + stats.negative;
                wrong += stats.wrongEstablished;
                strong += stats.established;
                assert(!stats.masked);
            }
            printf("BENCH,%s,%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.0f,%u,%.2f,%.2f,%.2f,%u,%u\n",
                workloads[workload], policies[p], percentile(rewards, seeds, .1), percentile(rewards, seeds, .5),
                percentile(rewards, seeds, .9), percentile(regrets, seeds, .1), percentile(regrets, seeds, .5),
                percentile(regrets, seeds, .9), percentile(delays, seeds, .5), adapted,
                proposals ? 100.0 * probes / proposals : 0, 100.0 * switches / (seeds * duration),
                100.0 * accepted / windows, wrong, strong);
        }
    }
}

void largeRun() {
    Rig rig(Policy::Adaptive, 0x73037u, true);
    const unsigned windows[] = {60, 600, 6000, 60000};
    unsigned boundary = 0;
    puts("LONG,hours,attempts,accepted,contexts,arms,proposals,aged,concentrated,probes,switches,terminal,external,uncertain,diagnostic_bytes,brain_bytes,saves,decision_ns,evaluation_ns,format_ns,save_ns");
    for (unsigned step = 0; step < windows[3]; ++step) {
        if (step && step % 80 == 0) rig.endOuting();
        if (step && step % 12000 == 0) rig.restart();
        auto window = scenario(static_cast<Workload>((step / 400) % unsigned(Workload::Count)), step % duration, mixed(step / duration + 33927u));
        if (step % 349 == 43) window.incident = Incident::Manual;
        rig.next(window.world, window.extra, window.incident, window.gpsLoss, window.drop);
        if (step + 1 != windows[boundary]) continue;
        ++boundary;
        const auto& counts = rig.model().statistics();
        unsigned aged = 0, concentrated = 0;
        for (const auto& arm : rig.model().table()) {
            assert(arm.valid());
            aged += arm.adaptive.samples && arm.adaptive.age >= 36;
            concentrated += arm.measured && uint64_t(arm.largestOuting) * 4 > uint64_t(arm.measured) * 3;
        }
        assert(!rig.total.masked && rig.total.attempts >= step + 1 &&
            counts.experiences == rig.total.positive + rig.total.negative && rig.total.maxRow < 1024);
        printf("LONG,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%llu,%llu,%u,%.0f,%.0f,%.0f,%.0f\n",
            (step + 1) / 60, rig.total.attempts, counts.experiences, counts.exploredContexts, counts.exploredActions,
            rig.total.proposals, aged, concentrated, rig.total.probes, rig.total.transitions, rig.total.negative,
            rig.total.external, rig.total.uncertain, static_cast<unsigned long long>(rig.total.bytes),
            static_cast<unsigned long long>(rig.brainBytes()), rig.total.saves,
            rig.total.decisionNs / rig.total.proposals, rig.total.evaluationNs / (step + 1),
            rig.total.formatNs / rig.total.attempts, rig.total.saveNs / rig.total.saves);
    }
    assert(rig.total.restarts == 4 && rig.total.negative && rig.total.external && rig.total.manual &&
        rig.total.seenDwell && rig.total.seenCooldown);
    printf("BOUNDS,%u,%lu,%lu,%lu,%lu,%u,%u,%u,%u,%llu\n", rig.total.maxRow,
        static_cast<unsigned long>(sizeof(LiveLearning)), static_cast<unsigned long>(sizeof(BrainStorage)),
        static_cast<unsigned long>(sizeof(PerformanceEvaluator)), static_cast<unsigned long>(sizeof(AutonomousController)),
        rig.total.restarts, rig.total.manual, rig.total.seenDwell, rig.total.seenCooldown,
        static_cast<unsigned long long>(rig.brainReads()));
}
}

int main() {
    const auto reference = calibrateModel();
    unsigned firstDelay, secondDelay;
    const auto first = benchmark(reference, Policy::Adaptive, Workload::Failures, 4747, firstDelay);
    const auto second = benchmark(reference, Policy::Adaptive, Workload::Failures, 4747, secondDelay);
    assert(first.digest == second.digest && first.utility == second.utility && firstDelay == secondDelay);
    comparative(reference);
    sensitivity(reference);
    largeRun();
    puts("Stage 8G production-component integration and deterministic replay passed.");
}
