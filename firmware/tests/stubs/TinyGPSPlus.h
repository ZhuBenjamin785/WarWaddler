#pragma once
#include <stdint.h>
class TinyGPSPlus {
public:
    struct Date {
        bool updated = true;
        unsigned y = 2026, m = 11, d = 28;
        bool isUpdated() const { return updated; }
        bool isValid() const { return true; }
        uint32_t age() const { return 0; }
        unsigned year() { updated = false; return y; }
        unsigned month() const { return m; }
        unsigned day() const { return d; }
    } date;
    struct Time {
        unsigned h = 12, m = 0, s = 0;
        bool isValid() const { return true; }
        uint32_t age() const { return 0; }
        unsigned hour() const { return h; }
        unsigned minute() const { return m; }
        unsigned second() const { return s; }
    } time;
};
