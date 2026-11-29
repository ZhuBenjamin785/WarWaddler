#include "WaddleLifeStore.h"
#include "BrainStorage.h"
#include <Preferences.h>
#include <stdio.h>

namespace waddleLife {
namespace {
constexpr char area[] = "ww-life";
constexpr const char* keys[] = {"life-a", "life-b"};

void readSlot(Preferences& storage, const char* key, Snapshot& snapshot) {
    uint8_t data[snapshotBytes];
    if (storage.getBytesLength(key) == sizeof(data) && storage.getBytes(key, data, sizeof(data)) == sizeof(data))
        decodeSnapshot(data, snapshot);
}
}

void loadLife(Life& life, uint32_t now, uint64_t identity) {
    Preferences storage;
    Snapshot a, b;
    if (storage.begin(area, true)) {
        readSlot(storage, keys[0], a);
        readSlot(storage, keys[1], b);
    }
    life.begin(now, identity, newest(a, b));
}

bool saveLife(Life& life, Snapshot& snapshot) {
    if (life.generation() == UINT32_MAX) return false;
    snapshot.generation = life.generation() + 1;
    uint8_t data[snapshotBytes];
    if (!encodeSnapshot(snapshot, data)) return false;
    Preferences storage;
    const char* key = keys[snapshot.generation & 1];
    if (!storage.begin(area) || storage.putBytes(key, data, sizeof(data)) != sizeof(data)) return false;
    Snapshot checked;
    readSlot(storage, key, checked);
    if (checked.generation != snapshot.generation || checked.history.identity != snapshot.history.identity) return false;
    life.saved(snapshot.generation);
    return true;
}

const char* exportLife(waddleBrain::BrainFiles& files, const Snapshot& snapshot) {
    using waddleBrain::FilePresence;
    uint8_t data[snapshotBytes];
    constexpr char folder[] = "/WaddleLife";
    constexpr char temporary[] = "/WaddleLife/export.tmp";
    if (!encodeSnapshot(snapshot, data) || !files.directory(folder)) return "Profile export failed";
    const auto before = files.presence(temporary);
    if (before == FilePresence::Error || (before == FilePresence::Present && !files.remove(temporary)))
        return "Profile export failed";
    for (unsigned i = 0; i < 256; ++i) {
        char destination[32];
        snprintf(destination, sizeof(destination), "%s/Duck%03u.wdl", folder, i);
        const auto state = files.presence(destination);
        if (state == FilePresence::Error) return "Profile export failed";
        if (state == FilePresence::Present) continue;
        if (!files.open(temporary, true)) return "Profile export failed";
        const bool written = files.write(data, sizeof(data));
        if (!files.close() || !written || !files.open(temporary, false)) return "Profile export failed";
        bool complete = files.read(data, sizeof(data)) == sizeof(data);
        uint8_t extra;
        complete = complete && files.read(&extra, 1) == 0;
        Snapshot checked;
        if (!files.close() || !complete || !decodeSnapshot(data, checked) || checked.generation != snapshot.generation ||
            !files.rename(temporary, destination)) return "Profile export failed";
        return "Saved to /WaddleLife";
    }
    return "Export folder is full";
}
}
