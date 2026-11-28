#pragma once

#include <stddef.h>
#include <stdint.h>

struct RouteLocation {
    int32_t latitudeE6;
    int32_t longitudeE6;
};

struct RoutePoint {
    RouteLocation position;
    bool breakBefore;
};

class RouteTrack {
public:
    static constexpr uint32_t maximumFixAgeMs = 5000;
    static constexpr uint32_t maximumGapMs = 10000;
    static constexpr size_t capacity = 512;

    void reset();
    bool observe(uint32_t elapsed, double latitude, double longitude, uint32_t ageMs);
    void loseFix();

    size_t size() const { return used; }
    const RoutePoint& point(size_t index) const { return points[index]; }
    double distanceMeters() const { return meters; }
    bool locationAvailable() const { return available; }
    bool hasGaps() const { return gaps; }
    uint32_t revision() const { return changes; }
    RouteLocation minimum() const { return low; }
    RouteLocation maximum() const { return high; }

private:
    RoutePoint points[capacity];
    size_t used = 0;
    RouteLocation previousFix{}, accepted{}, recovery{}, low{}, high{};
    uint32_t previousTime = 0, recoveryTime = 0, changes = 0;
    double meters = 0;
    bool available = false, gaps = false, outsideJitter = false, confirmingRecovery = false;

    void setAvailable(bool value);
    void append(RouteLocation fix, bool gap);
    void compact();
};

class RouteProjection {
public:
    RouteProjection(const RouteTrack& route, int left, int top, int width, int height);
    int x(RouteLocation point) const;
    int y(RouteLocation point) const;
    double pixelsPerMeter() const;

private:
    double centerX, centerY, longitudeScale, scale, screenX, screenY;
};
