#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include <new>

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

    enum Verdict { Duplicate, FirstSeen, Moved, Full };

    ~SignalHistory() { clear(); }

    void clear() {
        delete[] entries;
        entries = nullptr;
        capacity = occupied = 0;
    }

    Verdict observe(uint64_t id, Place here, double longitudeScale) {
        // Use a nonzero sentinel in the table. IDs are keyed 64-bit digests.
        if (id == 0) id = 1;
        if (capacity) {
            Entry& entry = slot(entries, capacity, id);
            if (entry.id) {
                if (!moved(entry.place, here, longitudeScale)) return Duplicate;
                entry.place = here;
                return Moved;
            }
        }
        if (!capacity && !grow()) return Full;
        if ((occupied + 1) * 4 > capacity * 3) grow();
        if (occupied >= capacity - 1) return Full;
        Entry& entry = slot(entries, capacity, id);
        entry.id = id;
        entry.place = here;
        ++occupied;
        return FirstSeen;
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
    Entry* entries = nullptr;
    size_t capacity = 0, occupied = 0;

    static Entry& slot(Entry* table, size_t count, uint64_t id) {
        size_t index = static_cast<size_t>(id ^ (id >> 32)) & (count - 1);
        while (table[index].id && table[index].id != id) index = (index + 1) & (count - 1);
        return table[index];
    }

    bool grow() {
        constexpr size_t limit = 4096;
        if (capacity == limit) return false;
        const size_t next = capacity ? capacity * 2 : 128;
        auto* table = new (std::nothrow) Entry[next]();
        if (!table) return false;
        for (size_t i = 0; i < capacity; ++i)
            if (entries[i].id) slot(table, next, entries[i].id) = entries[i];
        delete[] entries;
        entries = table;
        capacity = next;
        return true;
    }
};
