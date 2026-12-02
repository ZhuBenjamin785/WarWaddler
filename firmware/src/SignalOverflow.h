#pragma once

#include "SignalHistory.h"
#include <stdio.h>

class SignalOverflow final : public SignalHistory::Overflow {
public:
    static constexpr size_t blockBytes = 512, buckets = 4096, cacheBlocks = 4;
    static constexpr uint16_t maximumBlocks = 8192;

    struct Device {
        virtual bool read(uint16_t block, void* data) = 0;
        virtual bool write(uint16_t block, const void* data) = 0;
    protected:
        ~Device() = default;
    };

    struct Statistics {
        uint32_t reads = 0, writes = 0, indexed = 0;
        uint16_t blocks = 0;
    };

    explicit SignalOverflow(Device& device) : disk(device) {}
    void clear();
    bool failed() const { return degraded; }
    const Statistics& statistics() const { return stats; }
    SignalHistory::Verdict observe(uint64_t id, SignalHistory::Place here, double longitudeScale) override;

private:
    struct Entry { uint64_t id; SignalHistory::Place place; };
    static constexpr unsigned entries = 31;
    struct Block {
        Entry data[entries];
        uint16_t next, count, identity, reserved;
        uint32_t checksum, padding;
    };
    static_assert(sizeof(Block) == blockBytes, "Index block must fit one SD sector");

    struct Frame {
        Block block;
        uint32_t usedAt = 0;
        bool dirty = false;
    };

    Device& disk;
    uint16_t heads[buckets]{};
    Frame cache[cacheBlocks]{};
    uint32_t clock = 0;
    Statistics stats;
    bool degraded = false;

    Frame* fetch(uint16_t id, bool create);
    static unsigned bucket(uint64_t id);
    static uint32_t checksum(const Block& block);
};

inline void formatSignalCount(char (&out)[16], bool available, uint64_t count, bool exact) {
    if (!available) { out[0] = 'N'; out[1] = '/'; out[2] = 'A'; out[3] = '\0'; return; }
    if (count > 99999 && exact) { snprintf(out, sizeof(out), "99999+"); return; }
    snprintf(out, sizeof(out), "%s%llu", exact ? "" : ">=",
             static_cast<unsigned long long>(count > 99999 ? 99999 : count));
}

