#include "SignalOverflow.h"
#include <string.h>

void SignalOverflow::clear() {
    memset(heads, 0, sizeof(heads));
    for (auto& frame : cache) {
        frame.block.identity = 0;
        frame.dirty = false;
        frame.usedAt = 0;
    }
    clock = 0;
    stats = Statistics{};
    degraded = false;
}

unsigned SignalOverflow::bucket(uint64_t id) {
    id ^= id >> 33;
    id *= UINT64_C(0xff51afd7ed558ccd);
    id ^= id >> 33;
    return unsigned(id) & (buckets - 1);
}

uint32_t SignalOverflow::checksum(const Block& block) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&block);
    uint32_t value = 2166136261u;
    for (size_t i = 0; i < offsetof(Block, checksum); ++i) value = (value ^ bytes[i]) * 16777619u;
    return value;
}

SignalOverflow::Frame* SignalOverflow::fetch(uint16_t id, bool create) {
    Frame* target = &cache[0];
    for (auto& frame : cache) {
        if (frame.block.identity == id) {
            frame.usedAt = ++clock;
            return &frame;
        }
        if (frame.usedAt < target->usedAt) target = &frame;
    }
    if (target->dirty) {
        target->block.checksum = checksum(target->block);
        ++stats.writes;
        if (!disk.write(target->block.identity, &target->block)) { degraded = true; return nullptr; }
    }
    target->dirty = false;
    if (create) {
        target->block = Block{};
        target->block.identity = id;
    } else {
        ++stats.reads;
        if (!disk.read(id, &target->block) || target->block.identity != id || target->block.count > entries ||
            (target->block.next && (target->block.next <= id || target->block.next > stats.blocks)) ||
            checksum(target->block) != target->block.checksum) {
            degraded = true;
            return nullptr;
        }
    }
    target->usedAt = ++clock;
    return target;
}

SignalHistory::Verdict SignalOverflow::observe(uint64_t id, SignalHistory::Place here, double longitudeScale) {
    using History = SignalHistory;
    if (degraded) return History::Unindexed;
    uint16_t& head = heads[bucket(id)];
    uint16_t current = head;
    Frame* frame = nullptr;
    while (current) {
        frame = fetch(current, false);
        if (!frame) return History::Unindexed;
        Block& block = frame->block;
        for (unsigned i = 0; i < block.count; ++i) {
            Entry& entry = block.data[i];
            if (entry.id != id) continue;
            if (!History::moved(entry.place, here, longitudeScale)) return History::Duplicate;
            entry.place = here;
            frame->dirty = true;
            return History::Moved;
        }
        current = block.next;
    }

    if (!frame || frame->block.count == entries) {
        if (stats.blocks == maximumBlocks) { degraded = true; return History::Unindexed; }
        const uint16_t next = ++stats.blocks;
        // Mark the old tail before fetching the new block, which may evict it.
        if (frame) { frame->block.next = next; frame->dirty = true; }
        else head = next;
        frame = fetch(next, true);
        if (!frame) return History::Unindexed;
    }
    frame->block.data[frame->block.count++] = {id, here};
    frame->dirty = true;
    ++stats.indexed;
    return History::FirstSeen;
}

