#pragma once

#include "BrainStorage.h"
#include <stdio.h>

namespace waddleBrain {
class CardBrainFiles final : public BrainFiles {
public:
    explicit CardBrainFiles(const char* mountPoint) : mount(mountPoint) {}
    FilePresence presence(const char* path) override;
    bool directory(const char* path) override;
    bool open(const char* path, bool writing) override;
    size_t read(uint8_t* bytes, size_t count) override;
    bool write(const uint8_t* bytes, size_t count) override;
    bool close() override;
    bool rename(const char* from, const char* to) override;
    bool remove(const char* path) override;

private:
    const char* mount;
    FILE* stream = nullptr;
    bool writing = false;
    bool fullPath(char* output, size_t capacity, const char* path) const;
};
}
