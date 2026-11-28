#include "BrainStorage.h"

#include <stdio.h>

namespace waddleBrain {
namespace {
constexpr char primaryFile[] = "/WaddleBrain/brain.bin";
constexpr char tempFile[] = "/WaddleBrain/brain.tmp";
constexpr char backupFile[] = "/WaddleBrain/brain.bak";
constexpr const char* slots[] = {primaryFile, tempFile, backupFile};

int newest(const BrainInfo (&info)[3]) {
    int chosen = -1;
    for (int i = 0; i < 3; ++i)
        if (info[i].state == BrainSlot::Valid && (chosen < 0 || info[i].generation > info[chosen].generation))
            chosen = i;
    return chosen;
}

void readSlots(BrainFiles& files, uint16_t reward, BrainInfo (&info)[3]) {
    for (uint8_t i = 0; i < 3; ++i) info[i] = readBrain(files, slots[i], reward);
}

BrainStatus statusFor(BrainSlot result) {
    if (result == BrainSlot::Corrupt) return BrainStatus::Corrupt;
    if (result == BrainSlot::Incompatible) return BrainStatus::Incompatible;
    if (result == BrainSlot::Missing) return BrainStatus::MissingSource;
    return BrainStatus::Error;
}

bool same(const BrainInfo& a, const BrainInfo& b) {
    return a.state == BrainSlot::Valid && b.state == BrainSlot::Valid && a.generation == b.generation && a.crc == b.crc;
}

void increment(uint32_t& count) {
    if (count < UINT32_MAX) ++count;
}

bool replaces(BrainCommand action) {
    return action == BrainCommand::Import || action == BrainCommand::Restore || action == BrainCommand::Reset;
}
}

BrainHistory BrainStorage::history(const LiveLearning& learning) const {
    BrainHistory result;
    result.model = learning.engine().statistics();
    result.learning = learning.totals();
    result.autonomousTransitions = transitions;
    result.completedWaddles = waddles;
    return result;
}

bool BrainStorage::apply(LiveLearning& learning, const BrainInfo& stored) {
    if (!learning.restoreKnowledge(staging.entries, staging.history.model, staging.history.learning)) return false;
    transitions = staging.history.autonomousTransitions;
    waddles = staging.history.completedWaddles;
    current = stored;
    unsaved = false;
    return true;
}

bool BrainStorage::load(BrainFiles& files, LiveLearning& learning) {
    if (unsaved || current.state == BrainSlot::Valid) return false;
    const auto reward = learning.engine().configuration().rewardVersion;
    BrainInfo info[3];
    readSlots(files, reward, info);
    backup = info[2].state == BrainSlot::Valid;
    const int chosen = newest(info);
    if (chosen >= 0) {
        const auto stored = readBrain(files, slots[chosen], reward, &staging);
        if (same(info[chosen], stored) && apply(learning, stored)) {
            state = chosen == 0 ? BrainStatus::Loaded : BrainStatus::Recovered;
            return true;
        }
        state = BrainStatus::Error;
        return false;
    }
    state = BrainStatus::NewBrain;
    for (const auto& item : info) if (item.state == BrainSlot::Corrupt) state = BrainStatus::Corrupt;
    for (const auto& item : info) if (item.state == BrainSlot::Incompatible) state = BrainStatus::Incompatible;
    for (const auto& item : info) if (item.state == BrainSlot::Error) state = BrainStatus::Error;
    return false;
}

void BrainStorage::markDirty(uint32_t now) {
    if (!unsaved) lastAttempt = now;
    unsaved = true;
}

void BrainStorage::waddleCompleted(uint32_t now) {
    increment(waddles);
    increment(bootWaddle);
    markDirty(now);
}

void BrainStorage::autonomousTransition(uint32_t now) {
    increment(transitions);
    increment(bootAuto);
    markDirty(now);
}

bool BrainStorage::autosaveDue(uint32_t now, bool learningActive) const {
    return unsaved && learningActive && now - lastAttempt >= autosaveInterval;
}

void BrainStorage::failedMount(uint32_t now) {
    lastAttempt = now;
    state = BrainStatus::NoCard;
}

bool BrainStorage::clearSlot(BrainFiles& files, const char* path, BrainSlot slot) {
    if (slot == BrainSlot::Missing) return true;
    if (slot == BrainSlot::Valid) return files.remove(path);
    if (slot == BrainSlot::Error) return false;
    // Keep files we cannot interpret. Never write over an incompatible or damaged snapshot.
    for (unsigned i = 0; i < 64; ++i) {
        char preserved[32];
        snprintf(preserved, sizeof(preserved), "/WaddleBrain/Keep%02u.bin", i);
        const auto available = files.presence(preserved);
        if (available == FilePresence::Error) return false;
        if (available == FilePresence::Present) continue;
        if (!files.rename(path, preserved)) return false;
        archived = true;
        return true;
    }
    return false;
}

bool BrainStorage::promote(BrainFiles& files, const BrainInfo& primary, const BrainInfo& previous) {
    // A complete, verified temporary file is already recoverable during this rotation.
    if (primary.state == BrainSlot::Valid &&
        (previous.state != BrainSlot::Valid || primary.generation >= previous.generation)) {
        if (!clearSlot(files, backupFile, previous.state) || !files.rename(primaryFile, backupFile)) return false;
    } else if (!clearSlot(files, primaryFile, primary.state)) return false;
    return files.rename(tempFile, primaryFile);
}

bool BrainStorage::commit(BrainFiles& files, uint16_t reward, const LearningEntry (&entries)[contextActionCount],
                          const BrainHistory& data, uint32_t now) {
    lastAttempt = now;
    state = BrainStatus::Error;
    if (!files.directory(brainFolder)) return false;
    BrainInfo info[3];
    readSlots(files, reward, info);
    backup = info[2].state == BrainSlot::Valid;
    for (const auto& item : info) if (item.state == BrainSlot::Error) return false;
    int best = newest(info);
    const uint64_t previousGeneration = best < 0 ? 0 : info[best].generation;
    if (previousGeneration == UINT64_MAX) return false;
    if (best == 1) {
        // Do not discard the only copy of the newest generation after an interrupted save.
        if (!promote(files, info[0], info[2])) return false;
        readSlots(files, reward, info);
        best = newest(info);
        if (best != 0) return false;
    }
    const uint64_t generation = previousGeneration + 1;
    if (!clearSlot(files, tempFile, info[1].state) ||
        !writeBrain(files, tempFile, reward, generation, entries, data)) return false;
    const auto validated = readBrain(files, tempFile, reward);
    if (validated.state != BrainSlot::Valid || validated.generation != generation ||
        !promote(files, info[0], info[2])) return false;
    backup = readBrain(files, backupFile, reward).state == BrainSlot::Valid;
    const auto promoted = readBrain(files, primaryFile, reward);
    if (!same(validated, promoted)) return false;
    current = promoted;
    savedAt = now;
    savedThisBoot = true;
    unsaved = false;
    state = archived ? BrainStatus::Archived : BrainStatus::Saved;
    return true;
}

bool BrainStorage::save(BrainFiles& files, const LiveLearning& learning, uint32_t now) {
    const auto reward = learning.engine().configuration().rewardVersion;
    if (!unsaved && same(current, readBrain(files, primaryFile, reward))) {
        state = BrainStatus::Saved;
        return true;
    }
    return commit(files, reward, learning.engine().table(), history(learning), now);
}

bool BrainStorage::exportBrain(BrainFiles& files, const LiveLearning& learning) {
    state = BrainStatus::Error;
    if (!files.directory(brainFolder) || !files.directory(brainExports)) return false;
    const auto reward = learning.engine().configuration().rewardVersion;
    for (unsigned i = 0; i < 1000; ++i) {
        char path[48], name[16];
        snprintf(name, sizeof(name), "Brain%03u.bin", i);
        snprintf(path, sizeof(path), "%s/%s", brainExports, name);
        const auto slot = files.presence(path);
        if (slot == FilePresence::Error) return false;
        if (slot == FilePresence::Present) continue;
        if (!writeBrain(files, path, reward, current.generation ? current.generation : 1,
                         learning.engine().table(), history(learning)) ||
            readBrain(files, path, reward).state != BrainSlot::Valid) return false;
        snprintf(exported, sizeof(exported), "%s", name);
        state = BrainStatus::Exported;
        return true;
    }
    return false;
}

bool BrainStorage::replace(BrainFiles& files, LiveLearning& learning, BrainCommand action, uint32_t now) {
    const auto reward = learning.engine().configuration().rewardVersion;
    if (action == BrainCommand::Reset) {
        for (auto& entry : staging.entries) entry = LearningEntry{};
        staging.history = BrainHistory{};
    } else {
        const char* path = action == BrainCommand::Import ? brainImport : backupFile;
        const auto source = readBrain(files, path, reward, &staging);
        if (!same(preview, source)) {
            state = source.state == BrainSlot::Valid ? BrainStatus::SourceChanged : statusFor(source.state);
            return false;
        }
    }
    // Save the current RAM model when it is not already the verified primary.
    // Slot validation in save() never writes into the staged replacement.
    if (!save(files, learning, now) ||
        !commit(files, reward, staging.entries, staging.history, now) ||
        !apply(learning, current)) return false;
    if (!archived) {
        state = action == BrainCommand::Import ? BrainStatus::Imported
              : action == BrainCommand::Restore ? BrainStatus::Restored : BrainStatus::Reset;
    }
    return true;
}

bool BrainStorage::execute(BrainCommand action, bool recording, bool mounted, uint32_t now,
                           BrainFiles& files, LiveLearning& learning) {
    if (action == BrainCommand::None) return false;
    if (action == BrainCommand::Confirm) {
        const auto approved = pending;
        cancelConfirmation();
        if (approved == BrainCommand::None) return false;
        if (recording) { state = BrainStatus::StopWaddle; return false; }
        if (!mounted) { failedMount(now); return false; }
        archived = false;
        return replace(files, learning, approved, now);
    }
    cancelConfirmation();
    if (replaces(action) && recording) { state = BrainStatus::StopWaddle; return false; }
    if (!mounted) { failedMount(now); return false; }
    archived = false;
    if (action == BrainCommand::Save) return save(files, learning, now);
    if (action == BrainCommand::Export) return exportBrain(files, learning);
    if (action == BrainCommand::Import || action == BrainCommand::Restore) {
        preview = readBrain(files, action == BrainCommand::Import ? brainImport : backupFile,
                            learning.engine().configuration().rewardVersion);
        if (preview.state != BrainSlot::Valid) { state = statusFor(preview.state); return false; }
    }
    if (replaces(action)) {
        pending = action;
        return true;
    }
    return false;
}

const char* brainStatusText(BrainStatus status) {
    switch (status) {
        case BrainStatus::Unchecked: return "Checking brain";
        case BrainStatus::NewBrain: return "New brain";
        case BrainStatus::Loaded: return "Brain loaded";
        case BrainStatus::Recovered: return "Brain recovered";
        case BrainStatus::Incompatible: return "Incompatible brain";
        case BrainStatus::Corrupt: return "Corrupted brain";
        case BrainStatus::NoCard: return "SD unavailable";
        case BrainStatus::Error: return "Brain storage error";
        case BrainStatus::Saved: return "Saved";
        case BrainStatus::Archived: return "Saved, old file kept";
        case BrainStatus::Exported: return "Export saved";
        case BrainStatus::Imported: return "Brain imported";
        case BrainStatus::Restored: return "Backup restored";
        case BrainStatus::Reset: return "Brain reset";
        case BrainStatus::StopWaddle: return "Stop waddle first";
        case BrainStatus::SourceChanged: return "Source changed";
        case BrainStatus::MissingSource: return "Brain file missing";
    }
    return "N/A";
}

const char* brainConfirmationText(BrainCommand command) {
    if (command == BrainCommand::Import) return "Replace brain with Import.bin?";
    if (command == BrainCommand::Restore) return "Replace brain with backup?";
    if (command == BrainCommand::Reset) return "Reset learned knowledge?";
    return "";
}
}
