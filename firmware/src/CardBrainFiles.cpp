#include "CardBrainFiles.h"

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

namespace waddleBrain {
bool CardBrainFiles::fullPath(char* output, size_t capacity, const char* path) const {
    const int length = snprintf(output, capacity, "%s%s", mount, path);
    return length > 0 && static_cast<size_t>(length) < capacity;
}

FilePresence CardBrainFiles::presence(const char* path) {
    char name[64];
    struct stat info{};
    if (!fullPath(name, sizeof(name), path)) return FilePresence::Error;
    if (stat(name, &info) == 0) return FilePresence::Present;
    return errno == ENOENT ? FilePresence::Missing : FilePresence::Error;
}

bool CardBrainFiles::directory(const char* path) {
    char name[64];
    struct stat info{};
    if (!fullPath(name, sizeof(name), path)) return false;
    if (stat(name, &info) == 0) return S_ISDIR(info.st_mode);
    return errno == ENOENT && mkdir(name, 0755) == 0;
}

bool CardBrainFiles::open(const char* path, bool forWrite) {
    char name[64];
    if (stream || !fullPath(name, sizeof(name), path)) return false;
    stream = fopen(name, forWrite ? "wb" : "rb");
    writing = forWrite;
    return stream != nullptr;
}

size_t CardBrainFiles::read(uint8_t* bytes, size_t count) {
    return stream && !writing ? fread(bytes, 1, count, stream) : 0;
}

bool CardBrainFiles::write(const uint8_t* bytes, size_t count) {
    return stream && writing && fwrite(bytes, 1, count, stream) == count;
}

bool CardBrainFiles::close() {
    if (!stream) return false;
    bool ok = !ferror(stream);
    if (writing && ok) ok = fflush(stream) == 0 && fsync(fileno(stream)) == 0;
    const bool closed = fclose(stream) == 0;
    stream = nullptr;
    return ok && closed;
}

bool CardBrainFiles::rename(const char* from, const char* to) {
    char source[64], destination[64];
    return presence(to) == FilePresence::Missing && fullPath(source, sizeof(source), from) &&
        fullPath(destination, sizeof(destination), to) && ::rename(source, destination) == 0;
}

bool CardBrainFiles::remove(const char* path) {
    char name[64];
    return fullPath(name, sizeof(name), path) && ::remove(name) == 0;
}
}
