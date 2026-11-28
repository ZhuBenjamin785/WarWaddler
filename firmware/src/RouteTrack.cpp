#include "RouteTrack.h"
#include <math.h>

namespace {
constexpr double radiansPerMicrodegree = 0.017453292519943295 / 1000000.0;
constexpr double earthRadiusMeters = 6371000.0;
constexpr uint32_t minimumFixIntervalMs = 500;
constexpr double jitterRadiusMeters = 8.0;
constexpr double quickMovementMeters = 24.0;
constexpr double maximumSpeedMetersPerSecond = 75.0;
constexpr double jumpAllowanceMeters = 15.0;

int64_t longitudeDelta(int32_t from, int32_t to) {
    int64_t delta = (int64_t(to) - from) % 360000000;
    if (delta > 180000000) delta -= 360000000;
    if (delta < -180000000) delta += 360000000;
    return delta;
}

double haversine(RouteLocation a, RouteLocation b) {
    const double dLat = sin((b.latitudeE6 - a.latitudeE6) * radiansPerMicrodegree * 0.5);
    const double dLon = sin(longitudeDelta(a.longitudeE6, b.longitudeE6) * radiansPerMicrodegree * 0.5);
    const double h = dLat * dLat + dLon * dLon *
                     cos(a.latitudeE6 * radiansPerMicrodegree) * cos(b.latitudeE6 * radiansPerMicrodegree);
    return 2 * earthRadiusMeters * asin(sqrt(fmin(1.0, fmax(0.0, h))));
}

bool plausible(RouteLocation before, RouteLocation after, uint32_t duration) {
    return haversine(before, after) <= jumpAllowanceMeters + maximumSpeedMetersPerSecond * (duration / 1000.0);
}

double scaleLongitude(double latitudeE6) {
    return fmax(0.000001, cos(latitudeE6 * radiansPerMicrodegree));
}

double removalError(RouteLocation a, RouteLocation b, RouteLocation c, double longitudeScale) {
    const double dx = (double(c.longitudeE6) - a.longitudeE6) * longitudeScale;
    const double dy = double(c.latitudeE6) - a.latitudeE6;
    const double bx = (double(b.longitudeE6) - a.longitudeE6) * longitudeScale;
    const double by = double(b.latitudeE6) - a.latitudeE6;
    const double lengthSquared = dx * dx + dy * dy;
    const double fraction = lengthSquared == 0 ? 0 :
        fmax(0.0, fmin(1.0, (bx * dx + by * dy) / lengthSquared));
    const double x = bx - dx * fraction, y = by - dy * fraction;
    return x * x + y * y;
}
}

void RouteTrack::reset() {
    used = 0;
    meters = 0;
    available = gaps = outsideJitter = confirmingRecovery = false;
    ++changes;
}

void RouteTrack::setAvailable(bool value) {
    if (available == value) return;
    available = value;
    ++changes;
}

void RouteTrack::loseFix() { setAvailable(false); }

bool RouteTrack::observe(uint32_t elapsed, double latitude, double longitude, uint32_t ageMs) {
    if (ageMs > maximumFixAgeMs || !(latitude >= -90 && latitude <= 90 && longitude >= -180 && longitude <= 180)) {
        loseFix();
        return false;
    }
    const RouteLocation fix{int32_t(lround(latitude * 1000000)), int32_t(lround(longitude * 1000000))};
    if (used && (elapsed <= previousTime || elapsed - previousTime < minimumFixIntervalMs)) return false;
    const bool gap = used && elapsed - previousTime > maximumGapMs;
    if (gap) {
        // Wait for a second consistent fix before opening a new segment.
        if (!confirmingRecovery || elapsed - recoveryTime > maximumGapMs ||
            (elapsed > recoveryTime && !plausible(recovery, fix, elapsed - recoveryTime))) {
            recovery = fix;
            recoveryTime = elapsed;
            confirmingRecovery = true;
            loseFix();
            return false;
        }
        if (elapsed <= recoveryTime || elapsed - recoveryTime < minimumFixIntervalMs) return false;
    } else if (used && !plausible(previousFix, fix, elapsed - previousTime)) {
        loseFix();
        return false;
    }

    previousFix = fix;
    previousTime = elapsed;
    confirmingRecovery = false;
    setAvailable(true);
    if (used && !gap) {
        const double step = haversine(accepted, fix);
        if (step < jitterRadiusMeters) {
            outsideJitter = false;
            return false;
        }
        if (!outsideJitter && step < quickMovementMeters) {
            outsideJitter = true;
            return false;
        }
        meters += step;
    }
    outsideJitter = false;
    append(fix, gap);
    return true;
}

void RouteTrack::append(RouteLocation fix, bool gap) {
    RouteLocation projected = fix;
    if (used) {
        const auto previous = points[used - 1].position.longitudeE6;
        projected.longitudeE6 = int32_t(previous + longitudeDelta(accepted.longitudeE6, fix.longitudeE6));
        if (projected.latitudeE6 < low.latitudeE6) low.latitudeE6 = projected.latitudeE6;
        if (projected.latitudeE6 > high.latitudeE6) high.latitudeE6 = projected.latitudeE6;
        if (projected.longitudeE6 < low.longitudeE6) low.longitudeE6 = projected.longitudeE6;
        if (projected.longitudeE6 > high.longitudeE6) high.longitudeE6 = projected.longitudeE6;
    } else {
        low = high = projected;
    }
    if (used == capacity) compact();
    points[used++] = {projected, gap};
    accepted = fix;
    gaps |= gap;
    ++changes;
}

void RouteTrack::compact() {
    bool remove[capacity]{};
    const double longitudeScale = scaleLongitude((double(low.latitudeE6) + high.latitudeE6) / 2);
    size_t west = 0, east = 0, south = 0, north = 0;
    for (size_t i = 1; i < used; ++i) {
        const auto point = points[i].position;
        if (point.longitudeE6 < points[west].position.longitudeE6) west = i;
        if (point.longitudeE6 > points[east].position.longitudeE6) east = i;
        if (point.latitudeE6 < points[south].position.latitudeE6) south = i;
        if (point.latitudeE6 > points[north].position.latitudeE6) north = i;
    }
    const auto pinned = [&](size_t index) { return index == west || index == east || index == south || index == north; };
    size_t removed = 0;
    // Drop the less significant point from each pair, leaving a neighbor between pairs.
    for (size_t i = 1; i + 2 < used; i += 3) {
        const bool left = !pinned(i) && !points[i].breakBefore && !points[i + 1].breakBefore;
        const bool right = !pinned(i + 1) && !points[i + 1].breakBefore && !points[i + 2].breakBefore;
        if (!left && !right) continue;
        size_t index = left ? i : i + 1;
        if (left && right &&
            removalError(points[i].position, points[i + 1].position, points[i + 2].position, longitudeScale) <
            removalError(points[i - 1].position, points[i].position, points[i + 1].position, longitudeScale))
            index = i + 1;
        remove[index] = true;
        ++removed;
    }
    // If gaps fill the buffer, keep the start and recent history and carry each break forward.
    if (!removed)
        for (size_t i = 1; i < used / 4; ++i) remove[i] = !pinned(i);

    size_t saved = 0;
    bool pendingBreak = false;
    for (size_t i = 0; i < used; ++i) {
        pendingBreak |= points[i].breakBefore;
        if (remove[i]) continue;
        points[saved++] = {points[i].position, pendingBreak};
        pendingBreak = false;
    }
    used = saved;
}

RouteProjection::RouteProjection(const RouteTrack& route, int left, int top, int width, int height)
    : screenX(left + width / 2.0), screenY(top + height / 2.0) {
    const auto low = route.minimum(), high = route.maximum();
    centerX = (double(low.longitudeE6) + high.longitudeE6) / 2;
    centerY = (double(low.latitudeE6) + high.latitudeE6) / 2;
    longitudeScale = scaleLongitude(centerY);
    constexpr double minimumSpan = 30.0 / (earthRadiusMeters * radiansPerMicrodegree);
    const double horizontal = fmax(minimumSpan, (double(high.longitudeE6) - low.longitudeE6) * longitudeScale);
    const double vertical = fmax(minimumSpan, double(high.latitudeE6) - low.latitudeE6);
    scale = fmin(width / horizontal, height / vertical);
}

int RouteProjection::x(RouteLocation point) const {
    return int(lround(screenX + (point.longitudeE6 - centerX) * longitudeScale * scale));
}

int RouteProjection::y(RouteLocation point) const {
    return int(lround(screenY - (point.latitudeE6 - centerY) * scale));
}

double RouteProjection::pixelsPerMeter() const {
    return scale / (earthRadiusMeters * radiansPerMicrodegree);
}
