#pragma once
#include <stdint.h>

namespace waddleLife {
constexpr uint32_t earliestUtc = 1577836800u, latestUtc = 4102444799u;
constexpr uint32_t daySeconds = 86400u;
constexpr bool validUtc(uint32_t utc) { return utc >= earliestUtc && utc <= latestUtc; }

// The GPS decoder supplies raw UTC. This filter uses the existing monotonic device clock.
class DuckCalendar {
public:
    bool observe(uint32_t candidate, uint32_t uptime);
    uint32_t now(uint32_t uptime) const;
    bool fresh(uint32_t uptime) const { return anchor && !disputed && uptime - lastTrusted <= 60; }
private:
    uint32_t anchor = 0, anchoredAt = 0, lastTrusted = 0, pending = 0, pendingAt = 0;
    bool disputed = false;
};

uint32_t calendarUtc(unsigned year, unsigned month, unsigned day, unsigned hour, unsigned min, unsigned sec);
}
