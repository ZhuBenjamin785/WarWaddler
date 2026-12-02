#pragma once

#include <stdint.h>

namespace devicePower {
enum class Mode : uint8_t { Active, Idle };
constexpr uint8_t defaultTimeout = 1;
constexpr uint8_t timeoutCount = 6;
constexpr uint32_t timeouts[timeoutCount] = {10000, 30000, 60000, 120000, 300000, 0};
constexpr const char* timeoutLabels[timeoutCount] = {"10 sec", "30 sec", "60 sec", "120 sec", "5 min", "Never"};

struct Preferences {
    Mode mode = Mode::Active;
    uint8_t timeout = defaultTimeout;

    uint8_t encode() const { return uint8_t(mode) * timeoutCount + timeout; }
    static Preferences decode(uint8_t value) {
        Preferences out;
        if (value < 2 * timeoutCount) {
            out.mode = static_cast<Mode>(value / timeoutCount);
            out.timeout = value % timeoutCount;
        }
        return out;
    }
};

struct Usage {
    uint64_t awakeMs = 0, asleepMs = 0, surveyMs = 0, companionMs = 0;
    uint32_t draws = 0, hiddenFrames = 0;
};

struct Input {
    bool sleep = false;
    bool wake = false;
    bool forward = true;
};

class Controller {
public:
    void begin(uint32_t now, Preferences preferences) {
        settings = preferences;
        last = activity = now;
    }

    void configure(uint32_t now, Preferences preferences) {
        settings = preferences;
        activity = now;
    }

    Input poll(uint32_t now, bool keyHeld, bool charging, bool surveying) {
        const uint32_t elapsed = now - last;
        last = now;
        if (awake) usage.awakeMs += elapsed;
        else usage.asleepMs += elapsed;
        if (wasSurveying) usage.surveyMs += elapsed;
        else if (wasCompanion) usage.companionMs += elapsed;
        wasSurveying = surveying;
        wasCompanion = companion(surveying, charging);

        Input result;
        if (keyHeld || charging) activity = now;
        const auto timeout = timeouts[settings.timeout];
        if (!awake && (keyHeld || charging || settings.mode == Mode::Active)) {
            awake = true;
            guarded = keyHeld;
            result.wake = true;
        } else if (awake && settings.mode == Mode::Idle && !charging && timeout && now - activity >= timeout) {
            awake = false;
            result.sleep = true;
        }
        result.forward = awake && !guarded;
        if (!keyHeld) guarded = false;
        return result;
    }

    // The same logical refresh event is billed to the reward in both power modes.
    bool displayFrame(bool due) {
        if (due) { if (awake) ++usage.draws; else ++usage.hiddenFrames; }
        return due && awake;
    }

    bool companion(bool recording, bool charging) const {
        return settings.mode == Mode::Idle && !recording && !charging;
    }
    bool screenAwake() const { return awake; }
    Preferences preferences() const { return settings; }
    const Usage& statistics() const { return usage; }

private:
    Preferences settings;
    Usage usage;
    uint32_t last = 0, activity = 0;
    bool awake = true, guarded = false, wasSurveying = false, wasCompanion = false;
};

// Guard local receive backlog without restarting the receiver or its UART.
class GpsService {
public:
    struct Diagnostics { uint32_t gap; bool delayed; };
    void begin(uint32_t now) { last = now; largest = 0; backlog = false; trustworthy = true; }
    bool startPoll(uint32_t now, bool bytesAvailable, uint32_t delayLimit) {
        const uint32_t gap = now - last;
        last = now;
        if (gap > largest) largest = gap;
        const bool delayed = bytesAvailable && gap > delayLimit;
        if (delayed) { backlog = true; trustworthy = false; }
        return delayed;
    }
    void locationReceived(bool delayedPoll) { if (!delayedPoll) trustworthy = true; }
    bool trusted() const { return trustworthy; }
    Diagnostics diagnostics() {
        const Diagnostics result{largest, backlog};
        largest = 0;
        backlog = false;
        return result;
    }
private:
    uint32_t last = 0, largest = 0;
    bool backlog = false, trustworthy = true;
};

struct Hardware {
    Usage usage;
    Preferences preferences;
    bool displayAwake;
    const char* gps;
    int batteryPercent, millivolts, vbus;
    unsigned cpuMhz;
};
}

