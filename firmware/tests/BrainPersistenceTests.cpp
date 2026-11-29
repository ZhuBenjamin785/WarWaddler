#include "ContextFixtures.h"
#include "MemoryBrainFiles.h"
#include <stdio.h>

#ifdef WADDLEBRAIN_CONSTEXPR_TESTS
#define TEST_FUNCTION constexpr
#else
#define TEST_FUNCTION
#endif

namespace {
using namespace waddleBrain;
using namespace contextFixtures;
using brainFixtures::MemoryCard;
constexpr char primary[] = "/WaddleBrain/brain.bin";
constexpr char temporary[] = "/WaddleBrain/brain.tmp";
constexpr char backup[] = "/WaddleBrain/brain.bak";

TEST_FUNCTION uint16_t version() { return RewardConfig{}.version; }

TEST_FUNCTION bool experience(LiveLearning& learning, uint32_t start, float reward, bool negative = false) {
    if (learning.mode() == LearningMode::Manual) learning.toggle();
    ContextInput context;
    context.movement = MovementMode::Warwalking;
    context.radioActivity.set(RadioActivity::Moderate, start);
    context.batteryPercent.set(85, start);
    context.gpsFixFraction.set(.95f, start);
    const auto key = testContext(context);
    const auto profile = OperatingProfile::Economy;
    learning.beginSession(start, key, profile);
    PerformanceEvaluation evaluation;
    evaluation.sequence = 1;
    evaluation.startMs = start;
    evaluation.endMs = start + 60000;
    evaluation.profile = profile;
    evaluation.reason = EvaluationEnd::Duration;
    evaluation.context.movement = context.movement;
    evaluation.context.activity = context.radioActivity;
    evaluation.context.batteryPercent = context.batteryPercent;
    evaluation.context.gpsFixFraction = context.gpsFixFraction;
    evaluatedIn(evaluation.context, context);
    evaluation.raw.gpsSentences = 60;
    evaluation.raw.gpsLiveMs = 60000;
    evaluation.reward.set(reward);
    evaluation.confidence = .7f;
    evaluation.rewardVersion = version();
    fixedRewardComposition(evaluation, reward);
    evaluation.reliability = negative ? ReliabilityConstraint::Failed : ReliabilityConstraint::Passed;
    evaluation.fullWindow = evaluation.sufficientEvidence = evaluation.comparable = true;
    evaluation.suitableForLearning = !negative;
    if (negative) {
        terminalOutcome(evaluation);
        evaluation.failure.primary = isolatedFault(evaluation.endMs, FailureType::InternalQueue);
    }
    const bool processed = learning.process(evaluation) && !learning.process(evaluation);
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
    const auto& previous = learning.engine().inspect(key, OperatingProfile::Economy)->adaptive;
    const auto& saved = restored.engine().inspect(key, OperatingProfile::Economy)->adaptive;
    if (saved.mean != previous.mean || saved.moment != previous.moment || saved.weightSquares != previous.weightSquares ||
        saved.outingSquares != previous.outingSquares || saved.samples != 2 || saved.age != restoredEvidenceAge ||
        saved.outingWeight != 0) return false;
    if (!experience(restored, 180000, .625f) || restored.totals().accepted() != 3 ||
        restored.powerOnCounts().accepted() != 1) return false;
    const auto* updated = restored.engine().inspect(key, OperatingProfile::Economy);
    return updated->experiences == 3 && updated->estimatedReward == .5f && updated->measured == 3 &&
        updated->outings == 3 && updated->largestOuting == 1 && updated->variance() > .20f &&
        updated->adaptive.samples == 3 && updated->adaptive.age == 0 && updated->adaptive.mean < .80f;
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

TEST_FUNCTION void refreshChecksum(MemoryCard::Slot& slot) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < slot.size; ++i) {
        if (i >= 32 && i < 36) continue;
        crc ^= slot.bytes[i];
        for (int bit = 0; bit < 8; ++bit) crc = crc & 1u ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    for (unsigned i = 0; i < 4; ++i) slot.bytes[32 + i] = (~crc >> (i * 8)) & 0xFF;
}

TEST_FUNCTION void useLegacyLayout(MemoryCard::Slot& slot, uint8_t layout = 1) {
    slot.bytes[4] = layout;
    const size_t payload = layout == 1 ? legacyBrainPayloadBytes :
        layout == 2 ? priorBrainPayloadBytes : statisticalBrainPayloadBytes;
    for (unsigned i = 0; i < 4; ++i) slot.bytes[20 + i] = (payload >> (i * 8)) & 0xFF;
    const size_t oldHead = brainHeaderBytes + brainIdentityBytes + brainHistoryBytes;
    const size_t convertedHead = layout == 1 ? oldHead - brainIdentityBytes : oldHead;
    if (layout == 1)
        for (size_t i = brainHeaderBytes; i < convertedHead; ++i) slot.bytes[i] = slot.bytes[i + brainIdentityBytes];
    const size_t entryBytes = layout == 3 ? statisticalBrainEntryBytes : 8;
    for (uint16_t entry = 0; entry < contextActionCount; ++entry)
        for (uint8_t byte = 0; byte < entryBytes; ++byte)
            slot.bytes[convertedHead + entry * entryBytes + byte] = slot.bytes[oldHead + entry * brainEntryBytes + byte];
    slot.size = brainHeaderBytes + payload;
    refreshChecksum(slot);
}

TEST_FUNCTION bool stage8EMigrationDoesNotInventRecentEvidence() {
    MemoryCard card;
    LiveLearning learned, restored;
    BrainStorage storage, migrated;
    if (!experience(learned, 0, .75f) || !experience(learned, 60000, 0, true) ||
        !storage.execute(BrainCommand::Save, false, true, 120000, card, learned)) return false;
    auto& original = *card.find(primary);
    useLegacyLayout(original, 3);
    if (!migrated.load(card, restored) || !sameTable(learned, restored)) return false;
    const auto key = learned.event().startContext;
    const auto* entry = restored.engine().inspect(key, OperatingProfile::Economy);
    if (entry->estimatedReward != .375f || entry->measured != 2 || entry->outings != 2 ||
        entry->largestOuting != 1 || entry->variance() != .28125f ||
        entry->adaptive.samples || entry->adaptive.variance() >= 0) return false;
    if (!experience(restored, 120000, .5f) || entry->adaptive.samples != 1 || entry->adaptive.mean != .5f ||
        entry->measured != 3 || entry->outings != 3) return false;
    migrated.markDirty(180000);
    if (!migrated.execute(BrainCommand::Save, false, true, 180000, card, restored) ||
        card.find(backup)->size != brainHeaderBytes + statisticalBrainPayloadBytes) return false;
    auto& corrupt = *card.find(primary);
    const size_t arm = brainHeaderBytes + brainIdentityBytes + brainHistoryBytes + key.index * profileCount * brainEntryBytes;
    corrupt.bytes[arm + 47] = 1;
    refreshChecksum(corrupt);
    return readBrain(card, primary, version()).state == BrainSlot::Corrupt;
}

TEST_FUNCTION bool archivePreMigrationGenerationAfterRotation() {
    for (uint8_t layout = 1; layout <= 3; ++layout) {
        MemoryCard card;
        LiveLearning source, restored;
        BrainStorage initial, storage;
        if (!experience(source, 0, .75f) ||
            !initial.execute(BrainCommand::Save, false, true, 60000, card, source)) return false;
        useLegacyLayout(*card.find(primary), layout);
        const auto original = *card.find(primary);
        if (!storage.load(card, restored) || restored.mode() != LearningMode::Manual) return false;
        for (uint32_t i = 1; i <= 4; ++i) {
            storage.waddleCompleted(60000 + i);
            if (!storage.execute(BrainCommand::Save, false, true, 60000 + i, card, restored) ||
                storage.generation() != i + 1) return false;
        }
        auto* archived = card.find("/WaddleBrain/Keep00.bin");
        if (!archived || archived->size != original.size ||
            readBrain(card, archived->path, version()).format != layout) return false;
        for (size_t i = 0; i < archived->size; ++i) if (archived->bytes[i] != original.bytes[i]) return false;
        if (!sameTable(source, restored)) return false;
    }
    return true;
}

TEST_FUNCTION bool legacyContextArchivesWithoutTraining() {
    MemoryCard card;
    BrainSnapshot empty;
    if (!writeBrain(card, primary, 1, 4, empty.entries, empty.history)) return false;
    auto* slot = card.find(primary);
    slot->bytes[8] = 1; // Original outcome semantics.
    slot->bytes[12] = 1; // Legacy context schema.
    useLegacyLayout(*slot);
    const auto original = *slot;
    LiveLearning learning;
    BrainStorage storage;
    if (storage.load(card, learning) || storage.status() != BrainStatus::Incompatible ||
        learning.mode() != LearningMode::Manual ||
        !card.copy(primary, brainImport) ||
        storage.execute(BrainCommand::Import, false, true, 0, card, learning) ||
        learning.engine().statistics().experiences != 0) return false;
    if (!storage.execute(BrainCommand::Save, false, true, 0, card, learning) ||
        readBrain(card, primary, version()).state != BrainSlot::Valid) return false;
    const auto* archived = card.find("/WaddleBrain/Keep00.bin");
    if (!archived || archived->size != original.size) return false;
    for (size_t i = 0; i < archived->size; ++i) if (archived->bytes[i] != original.bytes[i]) return false;
    return true;
}

TEST_FUNCTION bool priorOutcomeWithCurrentRewardAndContextArchives() {
    MemoryCard card;
    BrainSnapshot empty;
    if (!writeBrain(card, primary, version(), 4, empty.entries, empty.history)) return false;
    auto* slot = card.find(primary);
    slot->bytes[8] = 1; // Stage 8B uses Reward V2, context 2, and the old outcome semantics.
    useLegacyLayout(*slot);
    const auto original = *slot;
    LiveLearning learning;
    BrainStorage storage;
    if (storage.load(card, learning) || storage.status() != BrainStatus::Incompatible ||
        !storage.execute(BrainCommand::Save, false, true, 0, card, learning)) return false;
    const auto* archived = card.find("/WaddleBrain/Keep00.bin");
    if (!archived || archived->size != original.size ||
        readBrain(card, primary, version()).generation != 1) return false;
    for (size_t i = 0; i < archived->size; ++i) if (archived->bytes[i] != original.bytes[i]) return false;
    return true;
}

TEST_FUNCTION bool stage8DKnowledgePreservedAndUnknownContractArchived() {
    MemoryCard card;
    LiveLearning learned;
    BrainStorage storage;
    if (!experience(learned, 0, .75f) || !experience(learned, 60000, 0, true) ||
        !storage.execute(BrainCommand::Save, false, true, 120000, card, learned)) return false;
    useLegacyLayout(*card.find(primary), 2);
    LiveLearning restored;
    BrainStorage upgraded;
    if (!upgraded.load(card, restored) || !sameTable(learned, restored) || restored.totals().negative != 1 ||
        restored.mode() != LearningMode::Manual || restored.engine().table()[0].measured) return false;
    for (const auto& entry : restored.engine().table())
        if (entry.measured || entry.outings || entry.variance() >= 0) return false;
    upgraded.markDirty(120001);
    if (!upgraded.execute(BrainCommand::Save, false, true, 120001, card, restored) ||
        card.find(primary)->size != brainFileBytes || card.find(backup)->size != brainHeaderBytes + priorBrainPayloadBytes)
        return false;
    auto& incompatible = *card.find(primary);
    incompatible.bytes[brainHeaderBytes + 4] ^= 4;
    refreshChecksum(incompatible);
    const auto copy = incompatible;
    if (readBrain(card, primary, version()).state != BrainSlot::Incompatible) return false;
    BrainStorage recovered;
    LiveLearning model;
    if (!recovered.load(card, model) || !sameTable(learned, model)) return false;
    recovered.markDirty(120002);
    if (!recovered.execute(BrainCommand::Save, false, true, 120002, card, model)) return false;
    const auto* archived = card.find("/WaddleBrain/Keep00.bin");
    if (!archived || archived->size != copy.size) return false;
    for (size_t i = 0; i < copy.size; ++i) if (copy.bytes[i] != archived->bytes[i]) return false;
    return true;
}

TEST_FUNCTION bool exportImportBackupAndReset() {
    MemoryCard card;
    BrainStorage storage;
    LiveLearning learning;
    if (!experience(learning, 0, .5f)) return false;
    storage.markDirty(60000);
    if (!storage.execute(BrainCommand::Export, true, true, 60000, card, learning) ||
        !brainFixtures::equal(storage.lastExport(), "Brain000.bin") || !storage.dirty() ||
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

static_assert(sizeof(waddleBrain::BrainStorage) < 18500, "Use a single bounded brain staging area");

#define BRAIN_TESTS(check) \
    check(restartRoundTrip) \
    check(stage8EMigrationDoesNotInventRecentEvidence) \
    check(archivePreMigrationGenerationAfterRotation) \
    check(attemptsAndMissingSD) \
    check(codecRejectsBadFiles) \
    check(interruptedWritesRecover) \
    check(backupRecoveryAndIncompatiblePreservation) \
    check(legacyContextArchivesWithoutTraining) \
    check(stage8DKnowledgePreservedAndUnknownContractArchived) \
    check(priorOutcomeWithCurrentRewardAndContextArchives) \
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
