#include "BrainStorage.h"
#include <stdio.h>

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define TEST_FUNCTION constexpr
#else
#define TEST_FUNCTION
#endif

namespace {
using namespace waddleBrain;
constexpr char primary[] = "/WaddleBrain/brain.bin";
constexpr char temporary[] = "/WaddleBrain/brain.tmp";
constexpr char backup[] = "/WaddleBrain/brain.bak";

TEST_FUNCTION bool equal(const char* left, const char* right) {
    while (*left && *left == *right) { ++left; ++right; }
    return *left == *right;
}

class MemoryCard final : public BrainFiles {
public:
    struct Slot { char path[64]{}; uint8_t bytes[brainFileBytes + 1]{}; size_t size = 0; };
    int renameBudget = -1;
    size_t writeBudget = 100000;
    unsigned writeOpens = 0;
    bool accessible = true;

    TEST_FUNCTION Slot* find(const char* path) {
        for (auto& file : files) if (*file.path && equal(file.path, path)) return &file;
        return nullptr;
    }

    TEST_FUNCTION FilePresence presence(const char* path) override {
        if (!accessible) return FilePresence::Error;
        return find(path) ? FilePresence::Present : FilePresence::Missing;
    }

    TEST_FUNCTION bool directory(const char*) override { return accessible; }

    TEST_FUNCTION bool open(const char* path, bool writing) override {
        if (!accessible || stream) return false;
        stream = find(path);
        if (writing) {
            if (stream) { stream = nullptr; return false; }
            for (auto& file : files) {
                if (*file.path) continue;
                stream = &file;
                name(file, path);
                file.size = 0;
                ++writeOpens;
                break;
            }
        }
        position = 0;
        return stream != nullptr;
    }

    TEST_FUNCTION size_t read(uint8_t* output, size_t count) override {
        if (!stream) return 0;
        const size_t available = stream->size - position;
        const size_t read = count < available ? count : available;
        for (size_t i = 0; i < read; ++i) output[i] = stream->bytes[position++];
        return read;
    }

    TEST_FUNCTION bool write(const uint8_t* source, size_t count) override {
        if (!stream || position + count > sizeof(stream->bytes)) return false;
        const size_t copy = count < writeBudget ? count : writeBudget;
        for (size_t i = 0; i < copy; ++i) stream->bytes[position++] = source[i];
        stream->size = position;
        writeBudget -= copy;
        return copy == count;
    }

    TEST_FUNCTION bool close() override {
        stream = nullptr;
        return accessible;
    }

    TEST_FUNCTION bool rename(const char* from, const char* to) override {
        if (renameBudget == 0 || presence(to) != FilePresence::Missing) return false;
        auto* slot = find(from);
        if (!slot) return false;
        if (renameBudget > 0) --renameBudget;
        name(*slot, to);
        return true;
    }

    TEST_FUNCTION bool remove(const char* path) override {
        if (auto* slot = find(path)) {
            slot->path[0] = 0;
            return true;
        }
        return false;
    }

    TEST_FUNCTION bool copy(const char* from, const char* to) {
        const auto* slot = find(from);
        if (!slot || !open(to, true)) return false;
        const bool written = write(slot->bytes, slot->size);
        return close() && written;
    }

private:
    Slot files[12]{};
    Slot* stream = nullptr;
    size_t position = 0;

    static TEST_FUNCTION void name(Slot& file, const char* path) {
        size_t i = 0;
        while (path[i] && i + 1 < sizeof(file.path)) { file.path[i] = path[i]; ++i; }
        file.path[i] = 0;
    }
};

TEST_FUNCTION uint16_t version() { return RewardConfig{}.version; }

TEST_FUNCTION bool experience(LiveLearning& learning, uint32_t start, float reward, bool negative = false) {
    if (learning.mode() == LearningMode::Manual) learning.toggle();
    ContextInput context;
    context.movement = MovementMode::Warwalking;
    context.radioActivity.set(RadioActivity::Moderate, start);
    context.batteryPercent.set(85, start);
    context.gpsFixFraction.set(.95f, start);
    const auto key = learning.engine().classify(context);
    learning.beginSession(start, key);
    for (int i = 0; i < 4; ++i) learning.observeContext(key);
    PerformanceEvaluation evaluation;
    evaluation.sequence = 1;
    evaluation.startMs = start;
    evaluation.endMs = start + 60000;
    evaluation.profile = OperatingProfile::Economy;
    evaluation.reason = EvaluationEnd::Duration;
    evaluation.context.movement = context.movement;
    evaluation.context.activity = context.radioActivity;
    evaluation.context.batteryPercent = context.batteryPercent;
    evaluation.context.gpsFixFraction = context.gpsFixFraction;
    evaluation.raw.gpsSentences = 60;
    evaluation.raw.gpsLiveMs = 60000;
    evaluation.reward.set(reward);
    evaluation.confidence = .7f;
    evaluation.rewardVersion = version();
    evaluation.reliability = negative ? ReliabilityConstraint::Failed : ReliabilityConstraint::Passed;
    evaluation.fullWindow = evaluation.sufficientEvidence = evaluation.comparable = true;
    evaluation.suitableForLearning = !negative;
    const auto attribution = negative ? FailureAttribution::ConfirmedForProfile : FailureAttribution::Unconfirmed;
    const bool processed = learning.process(evaluation, attribution) && !learning.process(evaluation, attribution);
    const auto decision = learning.event().decision;
    learning.endSession();
    return processed && decision == (negative ? LearningDecision::Negative : LearningDecision::Accepted);
}

TEST_FUNCTION bool sameTable(const LiveLearning& first, const LiveLearning& second) {
    for (uint16_t i = 0; i < contextActionCount; ++i) {
        const auto& a = first.engine().table()[i];
        const auto& b = second.engine().table()[i];
        if (a.estimatedReward != b.estimatedReward || a.experiences != b.experiences) return false;
    }
    return true;
}

TEST_FUNCTION bool restartRoundTrip() {
    BrainStorage storage;
    MemoryCard card;
    LiveLearning learning;
    if (storage.load(card, learning) || storage.status() != BrainStatus::NewBrain) return false;
    if (!experience(learning, 0, .875f) || !experience(learning, 60000, 0, true)) return false;
    learning.toggle();
    const auto key = learning.event().startContext;
    if (learning.recommendForDecision(key).isFallback()) return false;
    storage.markDirty(120000);
    storage.waddleCompleted(120000);
    storage.autonomousTransition(120000);
    if (!storage.execute(BrainCommand::Save, false, true, 120001, card, learning) ||
        storage.dirty() || storage.generation() != 1 || !storage.hasSavedThisBoot() ||
        card.find(primary)->size != brainFileBytes) return false;
    const auto writes = card.writeOpens;
    if (!storage.execute(BrainCommand::Save, false, true, 120002, card, learning) || card.writeOpens != writes)
        return false;
    LiveLearning restored;
    BrainStorage next;
    if (!next.load(card, restored) || !sameTable(learning, restored) || restored.mode() != LearningMode::Manual ||
        restored.totals().accepted() != 2 || restored.totals().negative != 1 || restored.powerOnCounts().accepted() ||
        next.totalTransitions() != 1 || next.totalWaddles() != 1 || next.bootWaddles() ||
        next.hasSavedThisBoot() || restored.engine().statistics().explorationRecommendations !=
        learning.engine().statistics().explorationRecommendations) return false;
    if (!experience(restored, 180000, .625f) || restored.totals().accepted() != 3 ||
        restored.powerOnCounts().accepted() != 1) return false;
    const auto* updated = restored.engine().inspect(key, OperatingProfile::Economy);
    return updated->experiences == 3 && updated->estimatedReward == .5f;
}

TEST_FUNCTION bool attemptsAndMissingSD() {
    BrainStorage storage(5000);
    MemoryCard card;
    LiveLearning learning;
    storage.markDirty(100);
    storage.markDirty(120);
    if (storage.autosaveDue(5099, true) || storage.autosaveDue(5100, false) ||
        !storage.autosaveDue(5100, true)) return false;
    if (storage.execute(BrainCommand::Save, true, false, 5100, card, learning) ||
        storage.status() != BrainStatus::NoCard || !storage.dirty() || storage.autosaveDue(5101, true) ||
        !storage.autosaveDue(10100, true) || card.writeOpens) return false;
    return storage.execute(BrainCommand::Save, true, true, 10100, card, learning) &&
        !storage.autosaveDue(20000, true) && !storage.dirty();
}

TEST_FUNCTION bool codecRejectsBadFiles() {
    MemoryCard card;
    BrainSnapshot empty;
    if (!writeBrain(card, primary, version(), 7, empty.entries, empty.history)) return false;
    if (readBrain(card, primary, version() + 1).state != BrainSlot::Incompatible) return false;
    auto* slot = card.find(primary);
    const unsigned versionBytes[] = {12u, 14u, 16u, 18u};
    for (const unsigned byte : versionBytes) {
        ++slot->bytes[byte];
        if (readBrain(card, primary, version()).state != BrainSlot::Incompatible) return false;
        --slot->bytes[byte];
    }
    slot->bytes[32] ^= 8;
    if (readBrain(card, primary, version()).state != BrainSlot::Corrupt) return false;
    slot->bytes[32] ^= 8;
    --slot->size;
    if (readBrain(card, primary, version()).state != BrainSlot::Corrupt) return false;
    slot->size += 2;
    if (readBrain(card, primary, version()).state != BrainSlot::Corrupt) return false;
    --slot->size;
    empty.entries[0].estimatedReward = 1.25f;
    if (!writeBrain(card, backup, version(), 6, empty.entries, empty.history) ||
        readBrain(card, backup, version()).state != BrainSlot::Corrupt) return false;
    return readBrain(card, primary, version()).state == BrainSlot::Valid;
}

TEST_FUNCTION bool interruptedWritesRecover() {
    MemoryCard card;
    BrainStorage storage;
    LiveLearning learning;
    if (!experience(learning, 0, .5f)) return false;
    storage.markDirty(60000);
    if (!storage.execute(BrainCommand::Save, false, true, 60000, card, learning) ||
        !experience(learning, 60000, .75f)) return false;
    storage.markDirty(120000);
    card.writeBudget = 100;
    if (storage.execute(BrainCommand::Save, false, true, 120000, card, learning) || !storage.dirty()) return false;
    LiveLearning rebuilt;
    BrainStorage afterBreak;
    if (!afterBreak.load(card, rebuilt) || rebuilt.totals().accepted() != 1) return false;
    card.writeBudget = 100000;
    card.renameBudget = 2; // archive torn temp, move primary to backup, then fail promotion.
    if (storage.execute(BrainCommand::Save, false, true, 120001, card, learning) || !storage.dirty() ||
        !card.find("/WaddleBrain/Keep00.bin") || card.find(primary)) return false;
    card.renameBudget = -1;
    LiveLearning recovered;
    BrainStorage afterRename;
    if (!afterRename.load(card, recovered) || recovered.totals().accepted() != 2 ||
        afterRename.generation() != 2 || afterRename.status() != BrainStatus::Recovered) return false;
    afterRename.markDirty(120002);
    return afterRename.execute(BrainCommand::Save, false, true, 120002, card, recovered) &&
        afterRename.generation() == 3 && afterRename.backupAvailable() &&
        readBrain(card, backup, version()).generation == 2;
}

TEST_FUNCTION bool backupRecoveryAndIncompatiblePreservation() {
    MemoryCard card;
    LiveLearning first;
    BrainStorage storage;
    if (!experience(first, 0, .5f)) return false;
    storage.markDirty(60000);
    if (!storage.execute(BrainCommand::Save, false, true, 60000, card, first)) return false;
    if (!experience(first, 60000, .75f)) return false;
    storage.markDirty(120000);
    if (!storage.execute(BrainCommand::Save, false, true, 120000, card, first)) return false;
    card.find(primary)->bytes[32] ^= 1;
    BrainStorage restored;
    LiveLearning model;
    if (!restored.load(card, model) || restored.status() != BrainStatus::Recovered ||
        restored.generation() != 1 || model.totals().accepted() != 1) return false;
    if (!restored.execute(BrainCommand::Save, false, true, 150000, card, model) ||
        !card.find("/WaddleBrain/Keep00.bin") || !restored.backupAvailable()) return false;
    MemoryCard incompatible;
    BrainSnapshot empty;
    if (!writeBrain(incompatible, primary, version() + 1, 99, empty.entries, empty.history)) return false;
    LiveLearning current;
    BrainStorage newBrain;
    if (newBrain.load(incompatible, current) || newBrain.status() != BrainStatus::Incompatible) return false;
    return newBrain.execute(BrainCommand::Save, false, true, 200000, incompatible, current) &&
        newBrain.status() == BrainStatus::Archived &&
        readBrain(incompatible, "/WaddleBrain/Keep00.bin", version() + 1).generation == 99;
}

TEST_FUNCTION bool exportImportBackupAndReset() {
    MemoryCard card;
    BrainStorage storage;
    LiveLearning learning;
    if (!experience(learning, 0, .5f)) return false;
    storage.markDirty(60000);
    if (!storage.execute(BrainCommand::Export, true, true, 60000, card, learning) ||
        !equal(storage.lastExport(), "Brain000.bin") || !storage.dirty() ||
        !card.copy("/WaddleBrain/Exports/Brain000.bin", brainImport)) return false;
    if (!experience(learning, 60000, .75f)) return false;
    storage.markDirty(120000);
    if (storage.execute(BrainCommand::Import, true, true, 120000, card, learning) ||
        storage.confirmation() != BrainCommand::None) return false;
    if (!storage.execute(BrainCommand::Import, false, true, 120000, card, learning) ||
        storage.confirmation() != BrainCommand::Import || learning.totals().accepted() != 2) return false;
    card.find(brainImport)->bytes[32] ^= 1;
    if (storage.execute(BrainCommand::Confirm, false, true, 120000, card, learning) ||
        learning.totals().accepted() != 2) return false;
    card.find(brainImport)->bytes[32] ^= 1;
    if (!storage.execute(BrainCommand::Import, false, true, 120000, card, learning) ||
        !storage.execute(BrainCommand::Confirm, false, true, 120000, card, learning) ||
        storage.status() != BrainStatus::Imported || learning.totals().accepted() != 1 ||
        learning.mode() != LearningMode::Manual) return false;
    if (!storage.execute(BrainCommand::Restore, false, true, 120001, card, learning) ||
        !storage.execute(BrainCommand::Confirm, false, true, 120001, card, learning) ||
        learning.totals().accepted() != 2) return false;
    if (!storage.execute(BrainCommand::Reset, false, true, 120002, card, learning)) return false;
    storage.cancelConfirmation();
    if (storage.execute(BrainCommand::Confirm, false, true, 120002, card, learning) ||
        learning.totals().accepted() != 2) return false;
    if (!storage.execute(BrainCommand::Reset, false, true, 120003, card, learning) ||
        !storage.execute(BrainCommand::Confirm, false, true, 120003, card, learning) ||
        learning.totals().accepted() || learning.engine().statistics().exploredActions) return false;
    BrainSnapshot beforeReset;
    return readBrain(card, backup, version(), &beforeReset).state == BrainSlot::Valid &&
        beforeReset.history.learning.accepted() == 2 && storage.backupAvailable();
}
}

static_assert(sizeof(waddleBrain::BrainStorage) < 2850, "Use a single bounded brain staging area");

#define BRAIN_TESTS(check) \
    check(restartRoundTrip) \
    check(attemptsAndMissingSD) \
    check(codecRejectsBadFiles) \
    check(interruptedWritesRecover) \
    check(backupRecoveryAndIncompatiblePreservation) \
    check(exportImportBackupAndReset)

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define CHECK_CASE(name) static_assert(name(), #name);
BRAIN_TESTS(CHECK_CASE)
#else
int main() {
#define CHECK_CASE(name) if (!name()) { fprintf(stderr, "%s failed\n", #name); return 1; }
    BRAIN_TESTS(CHECK_CASE)
    puts("WaddleBrain persistence tests passed.");
}
#endif
