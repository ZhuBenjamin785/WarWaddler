#pragma once

#include "LiveLearning.h"

namespace waddleBrain {
constexpr uint16_t brainFormatVersion = 4;
constexpr size_t brainHeaderBytes = 36, brainIdentityBytes = 8, brainHistoryBytes = 48;
constexpr size_t statisticalBrainEntryBytes = 28, brainEntryBytes = 48;
constexpr size_t legacyBrainPayloadBytes = brainHistoryBytes + contextActionCount * 8;
constexpr size_t priorBrainPayloadBytes = legacyBrainPayloadBytes + brainIdentityBytes;
constexpr size_t statisticalBrainPayloadBytes = brainIdentityBytes + brainHistoryBytes + contextActionCount * statisticalBrainEntryBytes;
constexpr size_t brainPayloadBytes = brainIdentityBytes + brainHistoryBytes + contextActionCount * brainEntryBytes;
constexpr size_t brainFileBytes = brainHeaderBytes + brainPayloadBytes;
constexpr char brainFolder[] = "/WaddleBrain";
constexpr char brainExports[] = "/WaddleBrain/Exports";
constexpr char brainImport[] = "/WaddleBrain/Import.bin";

enum class FilePresence : uint8_t { Missing, Present, Error };
enum class BrainSlot : uint8_t { Missing, Valid, Corrupt, Incompatible, Error };
enum class BrainCommand : uint8_t { None, Save, Export, Import, Restore, Reset, Confirm };
enum class BrainStatus : uint8_t {
    Unchecked, NewBrain, Loaded, Recovered, Incompatible, Corrupt, NoCard, Error, Saved, Archived,
    Exported, Imported, Restored, Reset, StopWaddle, SourceChanged, MissingSource
};

class BrainFiles {
public:
    virtual FilePresence presence(const char* path) = 0;
    virtual bool directory(const char* path) = 0;
    virtual bool open(const char* path, bool writing) = 0;
    virtual size_t read(uint8_t* bytes, size_t count) = 0;
    virtual bool write(const uint8_t* bytes, size_t count) = 0;
    virtual bool close() = 0;
    virtual bool rename(const char* from, const char* to) = 0;
    virtual bool remove(const char* path) = 0;
protected:
    ~BrainFiles() = default;
};

struct BrainHistory {
    LearningStatistics model;
    LiveLearningCounts learning;
    uint32_t autonomousTransitions = 0, completedWaddles = 0;
};

struct BrainSnapshot {
    LearningEntry entries[contextActionCount]{};
    BrainHistory history;
};

struct BrainInfo {
    BrainSlot state = BrainSlot::Missing;
    uint16_t format = 0;
    uint64_t generation = 0;
    uint32_t crc = 0;
};

BrainInfo readBrain(BrainFiles& files, const char* path, uint16_t rewardVersion, BrainSnapshot* output = nullptr);
bool writeBrain(BrainFiles& files, const char* path, uint16_t rewardVersion, uint64_t generation,
                const LearningEntry (&entries)[contextActionCount], const BrainHistory& history);

class BrainStorage {
public:
    explicit BrainStorage(uint32_t autosaveMs = 300000) : autosaveInterval(autosaveMs ? autosaveMs : 300000) {}
    bool load(BrainFiles& files, LiveLearning& learning);
    bool execute(BrainCommand action, bool recording, bool mounted, uint32_t now, BrainFiles& files, LiveLearning& learning);
    void markDirty(uint32_t now);
    void waddleCompleted(uint32_t now);
    void autonomousTransition(uint32_t now);
    bool autosaveDue(uint32_t now, bool learningActive) const;
    void cancelConfirmation() { pending = BrainCommand::None; }
    void failedMount(uint32_t now);

    bool dirty() const { return unsaved; }
    BrainStatus status() const { return state; }
    BrainCommand confirmation() const { return pending; }
    bool backupAvailable() const { return backup; }
    bool hasSavedThisBoot() const { return savedThisBoot; }
    uint32_t lastSaveMs() const { return savedAt; }
    uint64_t generation() const { return current.generation; }
    uint32_t totalTransitions() const { return transitions; }
    uint32_t totalWaddles() const { return waddles; }
    uint32_t bootTransitions() const { return bootAuto; }
    uint32_t bootWaddles() const { return bootWaddle; }
    const char* lastExport() const { return exported; }

private:
    BrainSnapshot staging;
    BrainInfo current, preview;
    uint32_t autosaveInterval, lastAttempt = 0, savedAt = 0;
    uint32_t transitions = 0, waddles = 0, bootAuto = 0, bootWaddle = 0;
    BrainStatus state = BrainStatus::Unchecked;
    BrainCommand pending = BrainCommand::None;
    bool unsaved = false, backup = false, savedThisBoot = false, archived = false;
    char exported[16]{};

    BrainHistory history(const LiveLearning& learning) const;
    bool apply(LiveLearning& learning, const BrainInfo& stored);
    bool save(BrainFiles& files, const LiveLearning& learning, uint32_t now);
    bool commit(BrainFiles& files, uint16_t reward, const LearningEntry (&entries)[contextActionCount],
                const BrainHistory& history, uint32_t now);
    bool exportBrain(BrainFiles& files, const LiveLearning& learning);
    bool replace(BrainFiles& files, LiveLearning& learning, BrainCommand action, uint32_t now);
    bool clearSlot(BrainFiles& files, const char* path, const BrainInfo& slot);
    bool promote(BrainFiles& files, const BrainInfo& primary, const BrainInfo& previous);
};

const char* brainStatusText(BrainStatus status);
const char* brainConfirmationText(BrainCommand action);
}
