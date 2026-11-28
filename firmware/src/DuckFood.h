#pragma once

#include <stdint.h>

namespace duckFood {
constexpr uint32_t detectionsPerPoint = 100;
constexpr uint32_t secondsPerDay = 86400;
constexpr uint32_t pointsPerIdleDay = 2;

constexpr uint32_t earned(uint64_t detections) { return detections / detectionsPerPoint; }
constexpr uint32_t progress(uint64_t detections) { return detections % detectionsPerPoint; }
constexpr uint32_t daysBetween(uint32_t start, uint32_t now) {
    return now > start ? (now - start) / secondsPerDay : 0;
}
constexpr int32_t balance(int64_t points) {
    return points < INT32_MIN ? INT32_MIN : points > INT32_MAX ? INT32_MAX : static_cast<int32_t>(points);
}
constexpr int32_t afterDecay(int32_t points, uint32_t days) {
    return balance(int64_t(points) - int64_t(days) * pointsPerIdleDay);
}
constexpr int32_t add(int32_t points, int32_t change) {
    return balance(int64_t(points) + change);
}
constexpr int expression(int32_t points) {
    return points <= -6 ? 0 : points < 0 ? 1 : points < 6 ? 2 : points < 10 ? 3 : 4;
}
}
