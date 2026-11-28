#include "BrainStorage.h"

#include <string.h>

namespace waddleBrain {
namespace {
constexpr uint16_t algorithmId = 1;  // Contextual epsilon-greedy.
constexpr uint8_t magic[] = {'W', 'D', 'B', 'R'};

void put(uint8_t* bytes, uint64_t value, size_t count) {
    for (size_t i = 0; i < count; ++i) bytes[i] = static_cast<uint8_t>(value >> (i * 8));
}

uint64_t get(const uint8_t* bytes, size_t count) {
    uint64_t value = 0;
    for (size_t i = 0; i < count; ++i) value |= uint64_t(bytes[i]) << (i * 8);
    return value;
}

uint32_t checksum(uint32_t crc, const uint8_t* bytes, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        crc ^= bytes[i];
        for (uint8_t bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return crc;
}

uint32_t bits(float value) {
    static_assert(sizeof(float) == 4, "Brain snapshots store binary32 rewards");
    uint32_t encoded = 0;
    memcpy(&encoded, &value, sizeof(encoded));
    return encoded;
}

float reward(uint32_t encoded) {
    float value = 0;
    memcpy(&value, &encoded, sizeof(value));
    return value;
}

void encodeHistory(uint8_t* output, const BrainHistory& history) {
    const auto& m = history.model;
    const auto& l = history.learning;
    const uint32_t values[] = {m.experiences, m.rejected, m.reliabilityFailures, m.exploredContexts, m.exploredActions,
        m.explorationRecommendations, m.exploitationRecommendations, l.successful, l.negative, l.rejected,
        history.autonomousTransitions, history.completedWaddles};
    for (uint8_t i = 0; i < 12; ++i) put(output + i * 4, values[i], 4);
}

bool decodeHistory(const uint8_t* bytes, BrainHistory& output) {
    uint32_t values[12]{};
    for (uint8_t i = 0; i < 12; ++i) values[i] = get(bytes + i * 4, 4);
    auto& m = output.model;
    if (values[3] > contextCount || values[4] > contextActionCount) return false;
    m.experiences = values[0];
    m.rejected = values[1];
    m.reliabilityFailures = values[2];
    m.exploredContexts = values[3];
    m.exploredActions = values[4];
    m.explorationRecommendations = values[5];
    m.exploitationRecommendations = values[6];
    output.learning.successful = values[7];
    output.learning.negative = values[8];
    output.learning.rejected = values[9];
    output.autonomousTransitions = values[10];
    output.completedWaddles = values[11];
    const auto accepted = output.learning.accepted();
    return m.experiences == (accepted > UINT32_MAX ? UINT32_MAX : accepted) &&
           output.learning.negative == m.reliabilityFailures && m.reliabilityFailures <= m.experiences &&
           m.rejected <= output.learning.rejected;
}

void header(uint8_t* bytes, uint16_t rewardVersion, uint64_t generation) {
    for (uint8_t i = 0; i < sizeof(magic); ++i) bytes[i] = magic[i];
    const uint16_t fields[] = {brainFormatVersion, algorithmId, learningAlgorithmVersion, rewardVersion,
        contextClassificationVersion, operatingProfileConfigurationVersion, contextCount, profileCount};
    for (uint8_t i = 0; i < 8; ++i) put(bytes + 4 + i * 2, fields[i], 2);
    put(bytes + 20, brainPayloadBytes, 4);
    put(bytes + 24, generation, 8);
}

void encodeEntry(uint8_t* output, const LearningEntry& entry) {
    put(output, bits(entry.estimatedReward), 4);
    put(output + 4, entry.experiences, 4);
}
}

BrainInfo readBrain(BrainFiles& files, const char* path, uint16_t rewardVersion, BrainSnapshot* output) {
    BrainInfo result;
    const auto exists = files.presence(path);
    if (exists == FilePresence::Missing) return result;
    if (exists == FilePresence::Error || !files.open(path, false)) {
        result.state = BrainSlot::Error;
        return result;
    }

    result.state = BrainSlot::Corrupt;
    uint8_t bytes[48]{};
    if (files.read(bytes, brainHeaderBytes) == brainHeaderBytes &&
        get(bytes, sizeof(magic)) == get(magic, sizeof(magic))) {
        uint8_t expected[brainHeaderBytes]{};
        header(expected, rewardVersion, 0);
        bool compatible = true;
        for (uint8_t i = 4; i < 24; ++i) compatible &= bytes[i] == expected[i];
        if (!compatible) result.state = BrainSlot::Incompatible;
        else {
            const uint64_t generation = get(bytes + 24, 8);
            const uint32_t expectedCrc = get(bytes + 32, 4);
            uint32_t crc = checksum(UINT32_MAX, bytes, 32);
            BrainHistory history;
            bool valid = generation && files.read(bytes, sizeof(bytes)) == sizeof(bytes);
            if (valid) {
                crc = checksum(crc, bytes, sizeof(bytes));
                valid = decodeHistory(bytes, history);
            }
            uint64_t total = 0;
            uint16_t knownContexts = 0, knownActions = 0;
            bool contextHasSamples = false;
            for (uint16_t i = 0; i < contextActionCount && valid; ++i) {
                if (files.read(bytes, 8) != 8) {
                    valid = false;
                    break;
                }
                crc = checksum(crc, bytes, 8);
                const float value = reward(get(bytes, 4));
                const uint32_t count = get(bytes + 4, 4);
                valid = value >= 0 && value <= 1 && (count || value == 0);
                total += count;
                if (count) {
                    ++knownActions;
                    contextHasSamples = true;
                }
                if (i % profileCount == profileCount - 1) {
                    if (contextHasSamples) ++knownContexts;
                    contextHasSamples = false;
                }
                if (output) {
                    output->entries[i].estimatedReward = value;
                    output->entries[i].experiences = count;
                }
            }
            if (valid && files.read(bytes, 1) == 0 && (crc ^ UINT32_MAX) == expectedCrc &&
                knownContexts == history.model.exploredContexts && knownActions == history.model.exploredActions &&
                (total > UINT32_MAX ? UINT32_MAX : total) == history.model.experiences) {
                if (output) output->history = history;
                result.state = BrainSlot::Valid;
                result.generation = generation;
                result.crc = expectedCrc;
            }
        }
    }
    if (!files.close()) result.state = BrainSlot::Error;
    return result;
}

bool writeBrain(BrainFiles& files, const char* path, uint16_t rewardVersion, uint64_t generation,
                const LearningEntry (&entries)[contextActionCount], const BrainHistory& history) {
    // Existence is checked again before opening. The file layer runs on the single firmware loop.
    if (files.presence(path) != FilePresence::Missing || !files.open(path, true)) return false;
    uint8_t head[brainHeaderBytes]{}, stats[48]{}, row[8]{};
    header(head, rewardVersion, generation);
    encodeHistory(stats, history);
    uint32_t crc = checksum(checksum(UINT32_MAX, head, 32), stats, sizeof(stats));
    for (const auto& entry : entries) {
        encodeEntry(row, entry);
        crc = checksum(crc, row, sizeof(row));
    }
    put(head + 32, crc ^ UINT32_MAX, 4);
    bool written = files.write(head, sizeof(head)) && files.write(stats, sizeof(stats));
    for (uint16_t i = 0; i < contextActionCount && written; ++i) {
        encodeEntry(row, entries[i]);
        written = files.write(row, sizeof(row));
    }
    const bool closed = files.close();
    return written && closed;
}
}
