#include "EnvironmentalTelemetry.h"
#include "CsvBuffer.h"
#include <math.h>

namespace {
constexpr uint32_t unknownFixAge = UINT32_MAX;
constexpr uint32_t stationaryDwellMs = 1200;
constexpr float movingG = 0.065f, stillG = 0.035f;
// Counts from both radios in the most recent 60 one-second buckets.
constexpr uint32_t moderateActivity = 30, highActivity = 120;

void summarizeRadio(RadioTelemetry& output, uint32_t now, bool measured, uint32_t count, int32_t rssiSum) {
    output.observationsPerMinute.valid = output.averageRssi.valid = false;
    if (measured) output.observationsPerMinute.set(count, now);
    if (count) output.averageRssi.set(float(rssiSum) / count, now);
}

class CsvRow : public CsvBuffer {
public:
    using CsvBuffer::CsvBuffer;

    template<typename T>
    void add(const Measurement<T>& field) {
        if (field.valid) value(field.value);
        else append(",N/A");
    }

private:
    void value(uint32_t value) { append(",%lu", static_cast<unsigned long>(value)); }
    void value(float value) { append(",%.3f", value); }
    void value(GpsStatus value) { append(",%s", gpsStatusName(value)); }
    void value(PhysicalMotion value) { append(",%s", physicalMotionName(value)); }
    void value(RadioActivity value) { append(",%s", radioActivityName(value)); }
    void value(OperatingProfile value) { append(",%s", profileName(value)); }
};
}

const char* physicalMotionName(PhysicalMotion motion) {
    return motion == PhysicalMotion::Moving ? "Moving" : "Stationary";
}

const char* radioActivityName(RadioActivity activity) {
    switch (activity) {
        case RadioActivity::Low: return "Low";
        case RadioActivity::Moderate: return "Moderate";
        case RadioActivity::High: return "High";
    }
    return "N/A";
}

const char* gpsStatusName(GpsStatus status) {
    switch (status) {
        case GpsStatus::NoData: return "No data";
        case GpsStatus::Searching: return "Searching";
        case GpsStatus::Fixed: return "Fix acquired";
        case GpsStatus::Lost: return "Fix lost";
    }
    return "N/A";
}

void EnvironmentalTelemetry::beginSession(uint32_t now) {
    movementTracker.beginSession(now);
    active = true;
    sessionStart = gpsAccountedAt = now;
    gpsValidMs = 0;
    lastScan = {};
    lastScanProfile = {};
    scanRunning = false;
    scanRounds = 0;
    totalScanMs = 0;
    for (auto& bin : radioBins) bin = RadioBin{};
    state.wifi = {};
    state.ble = {};
    state.activity = {};
    uniqueLimited = false;
    state.recentUnique = {};
    state.gpsCoveragePercent = {};
    state.averageScanCycleMs = {};
    state.scanCycleMs = {};
    state.scanCycleProfile = {};
    for (auto& metrics : state.profileMetrics) metrics = ProfileMetrics{};
    state.minimumHeapBytes.valid = false;
    state.droppedObservations.set(0, now);
    state.sdWriteErrors.set(0, now);
}

void EnvironmentalTelemetry::endSession(uint32_t now) {
    movementTracker.endSession(now);
    state.movement = movementTracker.state();
    accountGps(now);
    scanRunning = false;
    active = false;
}

void EnvironmentalTelemetry::observeAcceleration(uint32_t now, float x, float y, float z) {
    const float magnitude = sqrtf(x * x + y * y + z * z);
    if (!(magnitude >= 0 && magnitude <= 30)) return;
    if (!state.accelerationG.valid || now - state.accelerationG.measuredAtMs >= imuExpiryMs) {
        imuIndex = imuUsed = 0;
        acquiringStillness = false;
        state.accelerationStdDevG.valid = state.physicalMotion.valid = false;
    }
    state.accelerationG.set(magnitude, now);
    accelerations[imuIndex] = {x, y, z, magnitude};
    imuIndex = (imuIndex + 1) % imuSamples;
    if (imuUsed < imuSamples) ++imuUsed;
    if (imuUsed < imuSamples) return;

    float sx = 0, sy = 0, sz = 0, sm = 0, magnitudeSquares = 0;
    for (const auto& sample : accelerations) {
        sx += sample.x;
        sy += sample.y;
        sz += sample.z;
        sm += sample.magnitude;
        magnitudeSquares += sample.magnitude * sample.magnitude;
    }
    const float meanMagnitude = sm / imuSamples;
    const float variance = magnitudeSquares / imuSamples - meanMagnitude * meanMagnitude;
    state.accelerationStdDevG.set(sqrtf(fmaxf(0, variance)), now);
    const float vectorVariance = magnitudeSquares / imuSamples -
        (sx * sx + sy * sy + sz * sz) / (imuSamples * imuSamples);
    if (vectorVariance >= movingG * movingG) {
        acquiringStillness = false;
        state.physicalMotion.set(PhysicalMotion::Moving, now);
    } else if (vectorVariance < stillG * stillG) {
        if (!acquiringStillness) {
            acquiringStillness = true;
            stillSince = now;
        }
        if (now - stillSince >= stationaryDwellMs) state.physicalMotion.set(PhysicalMotion::Stationary, now);
    } else acquiringStillness = false;
    if (state.physicalMotion.valid) state.physicalMotion.measuredAtMs = now;
}

EnvironmentalTelemetry::RadioBin& EnvironmentalTelemetry::radioBin(uint32_t now) {
    const uint32_t second = (now - sessionStart) / 1000;
    auto& bin = radioBins[second % radioSeconds];
    if (bin.second != second) {
        bin = RadioBin{};
        bin.second = second;
    }
    return bin;
}

void EnvironmentalTelemetry::observeRadioScan(uint32_t now, RadioSource radio, const RadioScanStats& scan) {
    if (!active) return;
    auto& bin = radioBin(now);
    const bool wifi = radio == RadioSource::Wifi;
    auto& stats = wifi ? bin.wifi : bin.ble;
    stats.observations += scan.observations;
    stats.rssiSum += scan.rssiSum;
    bin.measured |= wifi ? 1 : 2;
}

void EnvironmentalTelemetry::observeDiscoveries(uint32_t now, uint16_t count) {
    if (active && count) radioBin(now).unique += count;
}

void EnvironmentalTelemetry::updateRadio(uint32_t now) {
    uint8_t measured = 0;
    uint32_t wifiCount = 0, bleCount = 0, unique = 0;
    int32_t wifiRssi = 0, bleRssi = 0;
    const uint32_t current = (now - sessionStart) / 1000;
    for (const auto& bin : radioBins) {
        if (current - bin.second >= radioSeconds || bin.second == UINT32_MAX) continue;
        measured |= bin.measured;
        wifiCount += bin.wifi.observations;
        bleCount += bin.ble.observations;
        wifiRssi += bin.wifi.rssiSum;
        bleRssi += bin.ble.rssiSum;
        unique += bin.unique;
    }
    summarizeRadio(state.wifi, now, measured & 1, wifiCount, wifiRssi);
    summarizeRadio(state.ble, now, measured & 2, bleCount, bleRssi);
    state.recentUnique.valid = state.activity.valid = false;
    if (measured) {
        if (!uniqueLimited) state.recentUnique.set(unique, now);
        const auto total = wifiCount + bleCount;
        state.activity.set(total >= highActivity ? RadioActivity::High
            : total >= moderateActivity ? RadioActivity::Moderate : RadioActivity::Low, now);
    }
}

void EnvironmentalTelemetry::accountGps(uint32_t now) {
    if (!active) return;
    if (state.gpsStatus.valid && state.gpsStatus.value == GpsStatus::Fixed) {
        const auto age = gpsAccountedAt - latestFixAt;
        if (age < fixMaximumAgeMs) {
            const uint32_t elapsed = now - gpsAccountedAt;
            const uint32_t remaining = fixMaximumAgeMs - age;
            gpsValidMs += elapsed < remaining ? elapsed : remaining;
        }
    }
    gpsAccountedAt = now;
}

void EnvironmentalTelemetry::observeGps(uint32_t now, GpsStatus status, uint32_t fixAgeMs) {
    accountGps(now);
    state.gpsStatus.set(status, now);
    if (fixAgeMs == unknownFixAge) state.fixAgeMs.valid = false;
    else {
        latestFixAt = now - fixAgeMs;
        state.fixAgeMs.set(fixAgeMs, now);
    }
}

void EnvironmentalTelemetry::observeBattery(uint32_t now, int percent, int millivolts) {
    state.batteryPercent.valid = state.batteryMv.valid = false;
    if (percent >= 0 && percent <= 100) state.batteryPercent.set(percent, now);
    if (millivolts > 0) state.batteryMv.set(millivolts, now);
    state.batterySampleProfile.valid = false;
    if (state.batteryPercent.valid || state.batteryMv.valid) state.batterySampleProfile.set(activeProfile, now);
}

void EnvironmentalTelemetry::observeHeap(uint32_t now, uint32_t freeBytes) {
    state.freeHeapBytes.set(freeBytes, now);
    state.heapSampleProfile.set(activeProfile, now);
    if (active && (!state.minimumHeapBytes.valid || freeBytes < state.minimumHeapBytes.value))
        state.minimumHeapBytes.set(freeBytes, now);
}

void EnvironmentalTelemetry::beginScanCycle(uint32_t now) {
    if (!active || scanRunning) return;
    scanStarted = now;
    scanProfile = activeProfile;
    scanRunning = true;
}

void EnvironmentalTelemetry::endScanCycle(uint32_t now) {
    if (!active || !scanRunning) return;
    scanRunning = false;
    lastScan.set(now - scanStarted, now);
    lastScanProfile.set(scanProfile, now);
    totalScanMs += lastScan.value;
    auto& metrics = state.profileMetrics[profileIndex(scanProfile)];
    metrics.totalScanMs += lastScan.value;
    ++metrics.scanCycles;
    ++scanRounds;
    state.averageScanCycleMs.set(totalScanMs / scanRounds, now);
}

void EnvironmentalTelemetry::noteDropped(uint32_t now, uint32_t count) {
    if (active && count) {
        state.droppedObservations.set(state.droppedObservations.value + count, now);
        state.profileMetrics[profileIndex(activeProfile)].droppedObservations += count;
    }
}

void EnvironmentalTelemetry::noteSdWriteError(uint32_t now) {
    if (state.sdWriteErrors.valid) {
        state.sdWriteErrors.set(state.sdWriteErrors.value + 1, now);
        ++state.profileMetrics[profileIndex(activeProfile)].sdWriteErrors;
    }
}

void EnvironmentalTelemetry::updateSnapshot(uint32_t now, const Measurement<uint32_t>& satellites,
                                            const Measurement<float>& hdop) {
    if (now - state.accelerationG.measuredAtMs >= imuExpiryMs) {
        state.accelerationG.valid = state.accelerationStdDevG.valid = state.physicalMotion.valid = false;
    }
    state.movement = movementTracker.state();
    state.satellites = satellites;
    state.hdop = hdop;
    if (active) {
        accountGps(now);
        const uint32_t elapsed = now - sessionStart;
        if (elapsed) state.gpsCoveragePercent.set(100.0f * gpsValidMs / elapsed, now);
        updateRadio(now);
    }
    state.scanCycleMs = lastScan;
    state.scanCycleProfile = lastScanProfile;
    if (scanRunning) {
        state.scanCycleMs.set(now - scanStarted, now);
        state.scanCycleProfile.set(scanProfile, now);
    }
}

const char telemetryCsvHeader[] =
    "session_id,elapsed_ms,gps_speed_mph,smoothed_speed_mph,movement_mode,movement_duration_ms,"
    "acceleration_g,acceleration_stddev_g,physical_motion,"
    "wifi_observations_per_min,ble_observations_per_min,recent_unique_discoveries,wifi_mean_rssi_dbm,ble_mean_rssi_dbm,radio_activity,"
    "gps_status,satellites,hdop,gps_fix_age_ms,gps_coverage_pct,"
    "battery_pct,battery_mv,free_heap_bytes,minimum_heap_bytes,logging_queue_pct,dropped_observations,sd_write_errors,"
    "scan_cycle_ms,mean_scan_cycle_ms,operating_profile,profile_active_ms,"
    "economy_session_ms,balanced_session_ms,performance_session_ms,event,previous_profile,"
    "scan_cycle_profile,profile_mean_scan_cycle_ms,battery_sample_profile,heap_sample_profile,"
    "profile_dropped_observations,profile_sd_write_errors,"
    "context_version,context_id,context_reasons,normalized_radio_index,radio_pairs,radio_last_attempt,"
    "context_gps_state,context_gps_samples,context_gps_fixes,"
    "context_movement,context_radio_band,context_battery_band,context_gps_band,evaluation_attempts_opened\n";

size_t formatTelemetryRow(char* output, size_t capacity, const char* session, uint32_t elapsed,
                          const TelemetrySnapshot& snapshot, const ProfileUsage& profile, TelemetryEvent event,
                          const waddleBrain::ContextSnapshot& perception,
                          OperatingProfile previous, uint32_t attemptsOpened) {
    CsvRow row(output, capacity);
    row.append("%s,%lu", session, static_cast<unsigned long>(elapsed));
    const auto& movement = snapshot.movement;
    if (movement.gpsValid) row.append(",%.3f,%.3f", movement.speedMph, movement.smoothedMph);
    else row.append(",N/A,N/A");
    row.append(",%s,%lu", movementModeName(movement.mode), static_cast<unsigned long>(movement.modeDurationMs));
    row.add(snapshot.accelerationG);
    row.add(snapshot.accelerationStdDevG);
    row.add(snapshot.physicalMotion);
    row.add(snapshot.wifi.observationsPerMinute);
    row.add(snapshot.ble.observationsPerMinute);
    row.add(snapshot.recentUnique);
    row.add(snapshot.wifi.averageRssi);
    row.add(snapshot.ble.averageRssi);
    row.add(snapshot.activity);
    row.add(snapshot.gpsStatus);
    row.add(snapshot.satellites);
    row.add(snapshot.hdop);
    row.add(snapshot.fixAgeMs);
    row.add(snapshot.gpsCoveragePercent);
    row.add(snapshot.batteryPercent);
    row.add(snapshot.batteryMv);
    row.add(snapshot.freeHeapBytes);
    row.add(snapshot.minimumHeapBytes);
    row.add(snapshot.queuePercent);
    row.add(snapshot.droppedObservations);
    row.add(snapshot.sdWriteErrors);
    row.add(snapshot.scanCycleMs);
    row.add(snapshot.averageScanCycleMs);
    row.append(",%s,%lu", profileName(profile.current), static_cast<unsigned long>(profile.activeMs));
    for (const uint32_t duration : profile.sessionMs) row.append(",%lu", static_cast<unsigned long>(duration));
    const char* eventName = event == TelemetryEvent::ProfileTransition ? "profile_transition"
        : event == TelemetryEvent::SessionEnd ? "session_end" : "snapshot";
    row.append(",%s,%s", eventName, profileName(previous));
    row.add(snapshot.scanCycleProfile);
    const auto& metrics = snapshot.profileMetrics[profileIndex(profile.current)];
    if (metrics.scanCycles) row.append(",%lu", static_cast<unsigned long>(metrics.totalScanMs / metrics.scanCycles));
    else row.append(",N/A");
    row.add(snapshot.batterySampleProfile);
    row.add(snapshot.heapSampleProfile);
    row.append(",%lu,%lu", static_cast<unsigned long>(metrics.droppedObservations),
               static_cast<unsigned long>(metrics.sdWriteErrors));
    const auto key = perception.key();
    row.append(",%u", unsigned(perception.version));
    if (key.valid()) row.append(",%u", unsigned(key.index));
    else row.append(",N/A");
    row.append(",%u", unsigned(perception.reasons()));
    if (perception.radio.valid()) row.append(",%.3f", perception.radioIndex / 120.0f);
    else row.append(",N/A");
    row.append(",%u,%u,%u,%u,%u", unsigned(perception.radioPairs), unsigned(perception.lastRadioAttempt),
               unsigned(perception.gpsState), unsigned(perception.gpsSamples), unsigned(perception.gpsFixes));
    constexpr const char* batteryBands[] = {"Low", "Moderate", "High"};
    constexpr const char* gpsBands[] = {"Poor", "Moderate", "Good"};
    row.append(",%s,%s,%s,%s",
               perception.movement.valid() ? movementModeName(perception.movement.value) : "N/A",
               perception.radio.valid() ? radioActivityName(perception.radio.value) : "N/A",
               perception.battery.valid() ? batteryBands[unsigned(perception.battery.value)] : "N/A",
               perception.gps.valid() ? gpsBands[unsigned(perception.gps.value)] : "N/A");
    row.append(",%lu\n", static_cast<unsigned long>(attemptsOpened));
    return row.size();
}
