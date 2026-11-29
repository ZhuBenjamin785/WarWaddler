#pragma once
#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace lifeFixtures {
inline std::map<std::string, std::vector<unsigned char>>& slots() {
    static std::map<std::string, std::vector<unsigned char>> value;
    return value;
}
inline size_t& availableWriteBytes() { static size_t value = size_t(-1); return value; }
}

class Preferences {
public:
    bool begin(const char* area, bool readOnly = false) { prefix = std::string(area) + '/'; locked = readOnly; return true; }
    bool isKey(const char* key) { return lifeFixtures::slots().count(prefix + key) != 0; }
    bool remove(const char* key) { return !locked && lifeFixtures::slots().erase(prefix + key); }
    size_t getBytesLength(const char* key) { return isKey(key) ? lifeFixtures::slots().at(prefix + key).size() : 0; }
    size_t getBytes(const char* key, void* output, size_t size) {
        if (!isKey(key)) return 0;
        const auto& bytes = lifeFixtures::slots().at(prefix + key);
        if (size < bytes.size()) return 0;
        std::memcpy(output, bytes.data(), bytes.size());
        return bytes.size();
    }
    size_t putBytes(const char* key, const void* source, size_t size) {
        if (locked || !lifeFixtures::availableWriteBytes()) return 0;
        const auto* bytes = static_cast<const unsigned char*>(source);
        const auto n = std::min(lifeFixtures::availableWriteBytes(), size);
        lifeFixtures::slots()[prefix + key].assign(bytes, bytes + n);
        return n;
    }
    unsigned char getUChar(const char* key, unsigned char fallback) {
        unsigned char value = fallback;
        getBytes(key, &value, sizeof(value));
        return value;
    }
    size_t putUChar(const char* key, unsigned char value) { return putBytes(key, &value, sizeof(value)); }
    size_t getString(const char* key, char* output, size_t size) { return getBytes(key, output, size); }
    size_t putString(const char* key, const char* value) {
        const auto length = std::strlen(value);
        return putBytes(key, value, length + 1) == length + 1 ? length : 0;
    }
private:
    std::string prefix;
    bool locked = false;
};
