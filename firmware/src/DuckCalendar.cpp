#include "DuckCalendar.h"

namespace waddleLife {
namespace {
bool leap(unsigned year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }
unsigned daysInMonth(unsigned year, unsigned month) {
    constexpr uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[month - 1] + (month == 2 && leap(year));
}
}

uint32_t calendarUtc(unsigned year, unsigned month, unsigned day, unsigned hour, unsigned min, unsigned sec) {
    if (year < 2020 || year >= 2100 || !month || month > 12 || !day || day > daysInMonth(year, month) ||
        hour >= 24 || min >= 60 || sec >= 60) return 0;
    unsigned days = 0;
    for (unsigned y = 2020; y < year; ++y) days += leap(y) ? 366 : 365;
    for (unsigned m = 1; m < month; ++m) days += daysInMonth(year, m);
    return earliestUtc + (days + day - 1) * daySeconds + hour * 3600 + min * 60 + sec;
}

uint32_t DuckCalendar::now(uint32_t uptime) const {
    if (!anchor) return 0;
    const uint64_t elapsed = uint64_t(anchor) + (uptime - anchoredAt);
    return elapsed <= latestUtc ? uint32_t(elapsed) : 0;
}

bool DuckCalendar::observe(uint32_t candidate, uint32_t uptime) {
    if (!validUtc(candidate)) return false;
    if (!anchor) {
        const auto interval = uptime - pendingAt;
        if (!pending || interval > 10 || candidate < pending || candidate - pending > interval + 2 ||
            interval > candidate - pending + 2) {
            pending = candidate;
            pendingAt = uptime;
            return false;
        }
        if (!interval || candidate == pending) return false;
        anchor = candidate;
        anchoredAt = lastTrusted = uptime;
        return true;
    }
    const auto estimate = now(uptime);
    const auto difference = candidate > estimate ? candidate - estimate : estimate - candidate;
    // Keep the established monotonic time even when the receiver offers a correction.
    disputed = !estimate || difference > 5;
    if (disputed) return false;
    lastTrusted = uptime;
    return true;
}
}
