#pragma once

#include <stdint.h>
#include <stddef.h>
#include <math.h>

class SignalHistory {
public:
    struct Place {
        int32_t latitude = INT32_MIN;
        int32_t longitude = 0;
        bool valid() const { return latitude != INT32_MIN; }
        void set(double lat, double lon) {
            latitude = lround(lat * 1000000);
            longitude = lround(lon * 1000000);
        }
    };

    enum Verdict { Duplicate, FirstSeen, Moved, Unindexed };
    static constexpr size_t exactCapacity = 1024;
    static constexpr size_t recentCapacity = 128;

    class Overflow {
    public:
        virtual Verdict observe(uint64_t id, Place here, double longitudeScale) = 0;
    protected:
        ~Overflow() = default;
    };

    void clear() {
        for (auto& slot : slots) slot = 0;
        for (auto& bits : recentUsed) bits = 0;
        occupied = 0;
    }

    Verdict observe(uint64_t id, Place here, double longitudeScale, Overflow* overflow = nullptr) {
        const uint32_t hash = bucket(id);
        size_t index = hash & (slotCount - 1);
        while (slots[index]) {
            Entry& entry = exact[slots[index] - 1];
            if (entry.id == id)
                return update(entry, here, longitudeScale) ? Moved : Duplicate;
            index = (index + 1) & (slotCount - 1);
        }
        if (occupied < exactCapacity) {
            exact[occupied] = {id, here};
            slots[index] = ++occupied;
            return FirstSeen;
        }
        const size_t recentIndex = (hash >> 11) & (recentCapacity - 1);
        auto& bits = recentUsed[recentIndex / 32];
        const uint32_t mask = uint32_t(1) << (recentIndex % 32);
        Entry& entry = recent[recentIndex];
        if ((bits & mask) && entry.id == id && !moved(entry.place, here, longitudeScale))
            return Duplicate;
        // Only the exact backing index can confirm novelty after RAM fills.
        const Verdict verdict = overflow ? overflow->observe(id, here, longitudeScale) : Unindexed;
        if (verdict != Duplicate) {
            bits |= mask;
            entry = {id, here};
        }
        return verdict;
    }

    static bool moved(Place previous, Place current, double longitudeScale) {
        if (!current.valid()) return false;
        if (!previous.valid()) return true;
        int32_t east = current.longitude - previous.longitude;
        if (east > 180000000) east -= 360000000;
        if (east < -180000000) east += 360000000;
        const double x = east * longitudeScale;
        const double y = current.latitude - previous.latitude;
        return x * x + y * y >= 270.0 * 270.0; // About 30 meters.
    }

private:
    struct Entry { uint64_t id; Place place; };
    static_assert(sizeof(Entry) == 16, "Signal history entry size changed");
    static constexpr size_t slotCount = exactCapacity * 2;
    Entry exact[exactCapacity]{}, recent[recentCapacity]{};
    uint16_t slots[slotCount]{};
    uint32_t recentUsed[recentCapacity / 32]{};
    uint16_t occupied = 0;

    static uint32_t bucket(uint64_t id) {
        uint32_t value = uint32_t(id ^ (id >> 32));
        value = (value ^ (value >> 16)) * 0x7feb352du;
        value = (value ^ (value >> 15)) * 0x846ca68bu;
        return value ^ (value >> 16);
    }

    static bool update(Entry& entry, Place here, double longitudeScale) {
        if (!moved(entry.place, here, longitudeScale)) return false;
        entry.place = here;
        return true;
    }
};
