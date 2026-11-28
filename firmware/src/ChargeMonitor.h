#pragma once

#include <stdint.h>

struct ChargeStatus {
    int millivolts = 0;
    int percent = -1;
    int millivoltsPerMinute = 0;
    int minutesToFull = -1;
    bool usbPower = false;
    bool risingVoltage = false;
    bool unplugged = false;
};

class ChargeMonitor {
public:
    void sample(uint32_t now, int millivolts, bool usbPower);
    const ChargeStatus& status() const { return battery; }

private:
    static constexpr unsigned historySize = 10;
    ChargeStatus battery;
    int readings[historySize] = {};
    unsigned next = 0, count = 0;
    int reference = 0, peak = 0, estimateVoltage = 0;
    uint32_t referenceTime = 0, lastPower = 0, estimateTime = 0;
    bool sawPower = false;
};
