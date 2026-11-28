#include "ChargeMonitor.h"

namespace {
constexpr int fullMillivolts = 4200;
constexpr int restingCurve[] = { 3000, 3430, 3590, 3690, 3750, 3800, 3870, 3930, 4010, 4100, fullMillivolts };
constexpr int chargingCurve[] = { 3500, 3700, 3830, 3930, 4020, 4090, 4130, 4155, 4175, 4190, fullMillivolts };

int percentage(int millivolts, bool powered) {
    if (millivolts <= 0) return -1;
    const int* curve = powered ? chargingCurve : restingCurve;
    if (millivolts <= curve[0]) return 0;
    for (int i = 1; i <= 10; ++i) {
        if (millivolts < curve[i])
            return (i - 1) * 10 + (millivolts - curve[i - 1]) * 10 / (curve[i] - curve[i - 1]);
    }
    return 100;
}
}

void ChargeMonitor::sample(uint32_t now, int millivolts, bool usbPower) {
    battery.usbPower = usbPower;
    // Keep a noisy or missing ADC reading out of the trend calculation.
    if (millivolts >= 2500 && millivolts <= 4500) {
        readings[next] = millivolts;
        next = (next + 1) % historySize;
        if (count < historySize) ++count;
        int sum = 0;
        for (unsigned i = 0; i < count; ++i) sum += readings[i];
        battery.millivolts = sum / count;
        const int voltage = battery.millivolts;

        if (!reference) {
            reference = peak = voltage;
            referenceTime = now;
        }
        if (voltage > peak) peak = voltage;
        if (battery.risingVoltage && peak - voltage >= 40) {
            battery.risingVoltage = false;
            reference = peak = voltage;
            referenceTime = now;
        } else if (!battery.risingVoltage) {
            if (voltage < reference) {
                reference = peak = voltage;
                referenceTime = now;
            }
            battery.risingVoltage = now - referenceTime >= 20000 && voltage - reference >= 15;
        }
    } else {
        battery.millivolts = 0;
    }

    const bool powered = usbPower || battery.risingVoltage;
    if (powered) {
        lastPower = now;
        sawPower = true;
    }
    battery.unplugged = sawPower && !powered && now - lastPower >= 4000;
    battery.percent = percentage(battery.millivolts, powered);

    if (!powered || battery.percent < 0 || battery.percent == 100) {
        estimateVoltage = battery.millivolts;
        estimateTime = now;
        battery.millivoltsPerMinute = 0;
        battery.minutesToFull = -1;
    } else if (!estimateVoltage) {
        estimateVoltage = battery.millivolts;
        estimateTime = now;
    } else if (now - estimateTime >= 30000) {
        const uint32_t elapsed = now - estimateTime;
        const int rise = battery.millivolts - estimateVoltage;
        battery.millivoltsPerMinute = rise >= 3 ? int(int64_t(rise) * 60000 / elapsed) : 0;
        const int rate = battery.millivoltsPerMinute;
        const int estimate = rate > 0 ? (fullMillivolts - battery.millivolts + rate - 1) / rate : -1;
        battery.minutesToFull = estimate > 0 && estimate <= 300 ? estimate : -1;
        estimateVoltage = battery.millivolts;
        estimateTime = now;
    }
}
