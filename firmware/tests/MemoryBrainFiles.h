#pragma once
#include "BrainStorage.h"

namespace brainFixtures {
using namespace waddleBrain;
inline bool equal(const char* left, const char* right) {
    while (*left && *left == *right) { ++left; ++right; }
    return *left == *right;
}

class MemoryCard final : public BrainFiles {
public:
    struct Slot { char path[64]{}; uint8_t bytes[brainFileBytes + 1]{}; size_t size = 0; };
    int renameBudget = -1;
    size_t writeBudget = 100000;
    unsigned writeOpens = 0;
    size_t writtenBytes = 0, readBytes = 0;
    bool accessible = true;

    Slot* find(const char* path) {
        for (auto& file : files) if (*file.path && equal(file.path, path)) return &file;
        return nullptr;
    }

    FilePresence presence(const char* path) override {
        if (!accessible) return FilePresence::Error;
        return find(path) ? FilePresence::Present : FilePresence::Missing;
    }

    bool directory(const char*) override { return accessible; }

    bool open(const char* path, bool writing) override {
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

    size_t read(uint8_t* output, size_t count) override {
        if (!stream) return 0;
        const size_t available = stream->size - position;
        const size_t read = count < available ? count : available;
        for (size_t i = 0; i < read; ++i) output[i] = stream->bytes[position++];
        readBytes += read;
        return read;
    }

    bool write(const uint8_t* source, size_t count) override {
        if (!stream || position + count > sizeof(stream->bytes)) return false;
        const size_t copy = count < writeBudget ? count : writeBudget;
        for (size_t i = 0; i < copy; ++i) stream->bytes[position++] = source[i];
        stream->size = position;
        writeBudget -= copy;
        writtenBytes += copy;
        return copy == count;
    }

    bool close() override {
        stream = nullptr;
        return accessible;
    }

    bool rename(const char* from, const char* to) override {
        if (renameBudget == 0 || presence(to) != FilePresence::Missing) return false;
        auto* slot = find(from);
        if (!slot) return false;
        if (renameBudget > 0) --renameBudget;
        name(*slot, to);
        return true;
    }

    bool remove(const char* path) override {
        if (auto* slot = find(path)) {
            slot->path[0] = 0;
            return true;
        }
        return false;
    }

    bool copy(const char* from, const char* to) {
        const auto* slot = find(from);
        if (!slot || !open(to, true)) return false;
        const bool written = write(slot->bytes, slot->size);
        return close() && written;
    }

private:
    Slot files[12]{};
    Slot* stream = nullptr;
    size_t position = 0;

    static void name(Slot& file, const char* path) {
        size_t i = 0;
        while (path[i] && i + 1 < sizeof(file.path)) { file.path[i] = path[i]; ++i; }
        file.path[i] = 0;
    }
};

}
