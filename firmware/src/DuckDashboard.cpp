#include "DuckDashboard.h"
#include "SignalOverflow.h"
#include "DeviceSettings.h"
#include "DuckFood.h"
#include "EnvironmentalTelemetry.h"
#include "BleSurvey.h"
#include "PassiveWifi.h"
#include "PerformanceEvaluator.h"
#include "LiveLearning.h"
#include "ShadowAdvisor.h"
#include "AutonomousController.h"
#include "BrainStorage.h"
#include "RouteTrack.h"
#include "WaddleMood.h"
#include <M5Cardputer.h>

namespace {
constexpr int width = 240, height = 135, spriteSize = 40;
constexpr int poseCount = 11, walkPoses = 8, poseStride = spriteSize * (spriteSize + 1) + 1;
constexpr int idlePoses[] = { 0, 9, 10, 9 };
constexpr int faceCount = 5, faceWidth = 52, faceStride = faceWidth + 1;
enum Color { Ink = 1, Background = 10, Paper, Line, Olive, Amber, Blue };
struct ThemeColors {
    const char* name;
    uint32_t shadow;
    uint32_t ui[6];
};
constexpr ThemeColors themes[] = {
    {"Custard", 0xe5d3a3, {0xfff4d3, 0xfffae9, 0xc5ad73, 0x385942, 0x86551a, 0x345e74}},
    {"Pond",    0xbad3c4, {0xe2f2e8, 0xf4fff8, 0x9abeae, 0x245943, 0x855222, 0x26566d}},
    {"Sky",     0xb8cbe1, {0xe3f0fc, 0xf4faff, 0x9eb8cf, 0x30584d, 0x80521d, 0x2a597a}},
    {"Lilac",   0xd6c6e0, {0xf1e7f7, 0xfcf7ff, 0xc3adce, 0x4b496d, 0x825025, 0x315a75}},
};
constexpr ThemeColors chargingColors = {"", 0x273243, {0x344154, 0x424f62, 0x73859c, 0xa6dceb, 0xf0f5fc, 0xc0cfdf}};
uint32_t palette[] = {
    0, 0x292923, 0xfffdf4, 0xc9c8b8, 0xffc94c, 0xd98a2d, 0xf59a36, 0xc56828, 0xffeb92, 0x70acb9,
    0, 0, 0, 0, 0, 0
};
uint8_t themeIndex;
const ThemeColors* applied;
// Digits are palette indices. Letters look up a color in the selected face row.
const char sprite[] =
#include "DuckSprite.inc"
;
static_assert(sizeof(sprite) == 2 + poseCount * poseStride + faceCount * faceStride, "Unexpected duck sprite dimensions");
// Use the seated duck's neutral bill and replace the eye colors with lowered lids.
constexpr char sleepingFace[] = "2221121222222214114414111555111122000000000000000000";
static_assert(sizeof(sleepingFace) == faceStride, "Unexpected sleeping face dimensions");
M5Canvas frame(&M5Cardputer.Display);
bool frameReady;

uint32_t color(lgfx::LGFXBase& out, int index) { return out.hasPalette() ? index : palette[index]; }

void words(lgfx::LGFXBase& out, int x, int y, int shade, const char* text, int size = 1) {
    out.setTextSize(size);
    out.setTextColor(color(out, shade));
    out.setCursor(x, y);
    out.print(text);
}

void countBox(lgfx::LGFXBase& out, int y, const char* label, bool available, uint64_t count, int shade, bool lowerBound) {
    constexpr int x = 126;
    out.fillRoundRect(x, y, 109, 32, 4, color(out, Paper));
    out.drawRoundRect(x, y, 109, 32, 4, color(out, Line));
    out.fillRect(x + 1, y + 5, 2, 22, color(out, shade));
    words(out, x + 8, y + 4, shade, label);
    char value[16];
    formatSignalCount(value, available, count, !lowerBound);
    const int size = strlen(value) > 8 ? 1 : 2;
    words(out, x + 8, y + (size == 1 ? 19 : 15), Ink, value, size);
}

int pixelColor(char pixel, const char* face) {
    if (pixel >= '0' && pixel <= '9') return pixel - '0';
    const int index = pixel >= 'a' ? pixel - 'a' : 26 + pixel - 'A';
    return face[index] - '0';
}

int duckRowY(int row, int breath) {
    // Amplify the seated breathing cycle above the soles.
    return row * 3 / 2 - breath * max(0, 28 - row) / 20;
}

void drawDuck(lgfx::LGFXBase& out, int x, int y, int pose, const char* face, int breath = 0) {
    // Transparent pixels preserve the LCD background. Consecutive colors are drawn as spans.
    const char* source = sprite + 1 + pose * poseStride;
    for (int row = 0; row < spriteSize; ++row) {
        const char* pixels = source + row * (spriteSize + 1);
        const int top = duckRowY(row, breath);
        const int rowHeight = duckRowY(row + 1, breath) - top;
        for (int left = 0; left < spriteSize;) {
            int right = left + 1;
            while (right < spriteSize && pixels[right] == pixels[left]) ++right;
            const int shade = pixelColor(pixels[left], face);
            if (shade != 0) {
                out.fillRect(x + left * 3 / 2, y + top, right * 3 / 2 - left * 3 / 2,
                             rowHeight, color(out, shade));
            }
            left = right;
        }
    }
}

void drawBattery(lgfx::LGFXBase& out, int percent, int x = 74) {
    const bool known = percent >= 0 && percent <= 100;
    const auto shade = !known || percent < 20 ? Amber : Olive;
    out.drawRect(x, 7, 14, 8, color(out, Ink));
    out.fillRect(x + 14, 9, 2, 4, color(out, Ink));
    const int fill = known ? (percent * 12 + 99) / 100 : 0;
    if (fill) out.fillRect(x + 1, 8, fill, 6, color(out, shade));
    char label[5];
    if (known) snprintf(label, sizeof(label), "%d%%", percent);
    else strcpy(label, "--");
    words(out, x + 19, 7, Ink, label);
}

void drawDrivingDuck(lgfx::LGFXBase& out, uint32_t now, int idlePose, const char* face) {
    constexpr int shakeX[] = {0, 1, 0, -1};
    constexpr int shakeY[] = {0, 1, 0, -1};
    const int phase = (now / 125) % 4;
    const int x = 30 + shakeX[phase], y = 53 + shakeY[phase];
    const auto ink = color(out, Ink);
    const auto paint = color(out, Blue);
    const auto highlight = color(out, 9);
    out.fillEllipse(59, 88, 26, 4, color(out, 0));

    // Open cabin behind the existing seated sprite.
    out.fillRect(x + 12, y + 12, 34, 4, highlight);
    drawDuck(out, 28 + shakeX[phase], 29 + shakeY[phase], idlePose, face);

    // Front view with square fenders, round lamps and seven grille slots.
    out.fillRect(x + 7, y + 24, 9, 11, ink);
    out.fillRect(x + 42, y + 24, 9, 11, ink);
    out.fillRect(x + 7, y + 13, 44, 15, ink);
    out.fillRect(x + 10, y + 15, 38, 4, highlight);
    out.fillRect(x + 4, y + 20, 50, 10, ink);
    out.fillRect(x + 6, y + 21, 46, 6, paint);
    out.fillRect(x + 18, y + 19, 22, 10, highlight);
    for (int slot = 0; slot < 7; ++slot) out.fillRect(x + 19 + 3 * slot, y + 21, 2, 6, ink);
    for (int lamp : {12, 45}) {
        out.fillCircle(x + lamp, y + 24, 3, ink);
        out.fillCircle(x + lamp, y + 24, 2, color(out, 4));
        out.drawPixel(x + lamp - 1, y + 23, color(out, 2));
    }
    out.fillRect(x + 5, y + 29, 48, 4, ink);
    out.fillRect(x + 22, y + 30, 14, 2, color(out, 3));
}

void compose(lgfx::LGFXBase& out, const Dashboard& state) {
    out.drawFastVLine(120, 5, 125, color(out, Line));
    words(out, 6, 7, state.recording ? Olive : Amber, "WarWaddler");
    drawBattery(out, state.batteryPercent);
    out.drawFastHLine(6, 18, 107, color(out, Line));

    char foodStatus[20];
    if (state.food > 99999 || state.food < -9999)
        snprintf(foodStatus, sizeof(foodStatus), "%ld food", static_cast<long>(state.food));
    else snprintf(foodStatus, sizeof(foodStatus), "%ld food %u/%u", static_cast<long>(state.food),
                  unsigned(state.foodProgress), unsigned(duckFood::detectionsPerPoint));
    words(out, 6, 22, Ink, foodStatus);
    if (*state.duckName) words(out, 6, 32, Olive, state.duckName);

    const bool personality = state.cosmeticOptions & waddleLife::personalityBit;
    const uint32_t animationNow = !personality || (state.cosmeticOptions & waddleLife::motionBit) ? state.now : 0;
    const int idlePose = idlePoses[(animationNow / 350) % 4];
    const char* face = sprite + 1 + poseCount * poseStride + duckFood::expression(state.food) * faceStride;
    char expression[faceWidth];
    if (personality && waddleLife::moodEyes(state.mood) != waddleLife::Eyes::Original) {
        memcpy(expression, face, sizeof(expression));
        waddleLife::applyEyeOverlay(expression, waddleLife::moodEyes(state.mood));
        face = expression;
    }
    if (state.recording && state.movement == MovementMode::Wardriving) {
        drawDrivingDuck(out, animationNow, idlePose, face);
    } else {
        const int pose = state.recording ? 1 + (animationNow / 80) % walkPoses : idlePose;
        out.fillEllipse(58, 88, 29, 3, color(out, 0));
        drawDuck(out, 28, 29, pose, face);
    }

    if (*state.filename) {
        char summary[20];
        if (state.scans >= 10000) snprintf(summary, sizeof(summary), "%s #9999+", state.filename);
        else snprintf(summary, sizeof(summary), "%s #%lu", state.filename, static_cast<unsigned long>(state.scans));
        words(out, 6, 93, Ink, summary);
    }
    const char* gps = state.gpsFix ? "GPS OK" : state.gpsLost ? "GPS LOST" : state.gpsData ? "GPS SEEK" : "GPS NO DATA";
    char sensors[21];
    if (state.gpsData && state.satellites >= 0)
        snprintf(sensors, sizeof(sensors), "%s %d / %s", gps, state.satellites, state.sdReady ? "SD OK" : "SD --");
    else snprintf(sensors, sizeof(sensors), "%s / %s", gps, state.sdReady ? "SD OK" : "SD --");
    words(out, 6, 103, state.gpsFix ? Ink : Amber, sensors);
    char line[20];
    snprintf(line, sizeof(line), "%.19s", state.status);
    words(out, 6, 113, Ink, line);
    words(out, 6, 124, Olive, state.recording ? "R  STOP & SAVE" : "R  START WADDLING");
    countBox(out, 6, "WI-FI", true, state.wifi, Olive, state.indexLimited);
    words(out, 194, 10, Blue, state.idlePower ? "Idle" : "Active");
    countBox(out, 44, "BLUETOOTH LE", state.bleReady, state.bluetooth, Blue, state.indexLimited);
    countBox(out, 82, "UNIQUE SIGNALS", true, uint64_t(state.wifi) + state.bluetooth, Amber, state.indexLimited);
    if (state.recording)
        words(out, 126, 115, state.movement == MovementMode::Unknown ? Amber : Olive, movementModeName(state.movement));
    else if (personality && (state.cosmeticOptions & waddleLife::messagesBit)) {
        char label[12];
        snprintf(label, sizeof(label), "%.11s", waddleLife::moodName(state.mood));
        words(out, 126, 115, Olive, label);
    }
    words(out, 192, 115, Ink, "I BRAIN");
    words(out, 126, 124, Ink, "Esc SETTINGS");
    words(out, 203, 124, Ink, "M MAP");
}

void composeRouteMap(lgfx::LGFXBase& out, const RouteTrack& route, bool recording,
                     uint32_t elapsedSeconds, int speedTenths) {
    constexpr int left = 5, top = 18, plotWidth = 230, plotHeight = 103, padding = 9;
    words(out, 6, 6, Olive, "ROUTE MAP");
    words(out, 148, 6, Ink, "N");
    out.drawFastVLine(161, 6, 7, color(out, Ink));
    out.drawLine(161, 5, 158, 8, color(out, Ink));
    out.drawLine(161, 5, 164, 8, color(out, Ink));
    char distance[24];
    snprintf(distance, sizeof(distance), "%.2f mi", route.distanceMeters() / 1609.344);
    words(out, 68, 6, Ink, distance);
    char elapsed[16];
    const auto hours = static_cast<unsigned long>(elapsedSeconds / 3600);
    const auto minutes = unsigned(elapsedSeconds / 60 % 60);
    const auto seconds = unsigned(elapsedSeconds % 60);
    if (hours) snprintf(elapsed, sizeof(elapsed), "%lu:%02u:%02u", hours, minutes, seconds);
    else snprintf(elapsed, sizeof(elapsed), "%02u:%02u", minutes, seconds);
    words(out, width - 6 - int(strlen(elapsed)) * 6, 6, Olive, elapsed);

    out.fillRoundRect(left, top, plotWidth, plotHeight, 4, color(out, Paper));
    out.drawRoundRect(left, top, plotWidth, plotHeight, 4, color(out, Line));
    for (int y = top + 7; y < top + plotHeight - 4; y += 11)
        for (int x = left + 6; x < left + plotWidth - 4; x += 11)
            out.drawPixel(x, y, color(out, Line));

    if (route.size()) {
        const RouteProjection projection(route, left + padding, top + padding,
                                          plotWidth - 2 * padding, plotHeight - 2 * padding);
        const double scale = projection.pixelsPerMeter();
        const int startRadius = scale >= 0.35 ? 3 : 2;
        const int gapRadius = scale >= 0.35 ? 2 : 1;
        const auto routeColor = color(out, Olive);
        const auto start = route.point(0).position;
        const int startX = projection.x(start), startY = projection.y(start);
        int previousX = startX, previousY = startY;
        for (size_t i = 1; i < route.size(); ++i) {
            const auto& point = route.point(i);
            const int x = projection.x(point.position), y = projection.y(point.position);
            if (point.breakBefore) {
                const int gapSize = 2 * gapRadius + 1;
                out.drawRect(previousX - gapRadius, previousY - gapRadius, gapSize, gapSize, color(out, Amber));
                out.drawRect(x - gapRadius, y - gapRadius, gapSize, gapSize, color(out, Amber));
            } else if (x != previousX || y != previousY) {
                // One parallel pixel thickens the line without leaving the sprite palette.
                const bool horizontal = abs(x - previousX) >= abs(y - previousY);
                const int dx = horizontal ? 0 : 1, dy = horizontal ? 1 : 0;
                out.drawLine(previousX, previousY, x, y, routeColor);
                out.drawLine(previousX + dx, previousY + dy, x + dx, y + dy, routeColor);
            }
            previousX = x;
            previousY = y;
        }
        out.drawCircle(startX, startY, startRadius, color(out, Blue));
        if (!recording || route.locationAvailable()) {
            const int radius = previousX == startX && previousY == startY ? max(1, startRadius - 2) : startRadius - 1;
            out.fillCircle(previousX, previousY, radius, color(out, Ink));
        }
    } else {
        const char* waiting = recording ? "Waiting for GPS" : "R to start waddling";
        const int textWidth = int(strlen(waiting)) * 6;
        out.fillRect((width - textWidth) / 2 - 4, 60, textWidth + 8, 16, color(out, Paper));
        words(out, (width - textWidth) / 2, 64, Blue, waiting);
    }

    words(out, 6, 126, Ink, "M  BACK");
    char speed[16] = "-- mph";
    if (speedTenths >= 0) snprintf(speed, sizeof(speed), "%d.%d mph", speedTenths / 10, speedTenths % 10);
    words(out, 54, 126, speedTenths >= 0 ? Ink : Amber, speed);
    if (recording) {
        const char* gps = route.locationAvailable() ? "GPS OK" : route.size() ? "GPS LOST" : "GPS SEEK";
        words(out, 117, 126, route.locationAvailable() ? Olive : Amber, gps);
    } else if (route.size()) words(out, 117, 126, Blue, "SAVED ROUTE");
    if (route.hasGaps()) words(out, 187, 126, Amber, "[] GAPS");
}

void brainText(lgfx::LGFXBase& out, int y, const char* label, const char* value, int x = 12, int valueX = 132) {
    words(out, x, y, Blue, label);
    words(out, valueX, y, Ink, value);
}

void brainNumber(lgfx::LGFXBase& out, int y, const char* label, const Measurement<uint32_t>& sample,
                 const char* units = "") {
    char value[24] = "N/A";
    if (sample.valid) snprintf(value, sizeof(value), "%lu%s", static_cast<unsigned long>(sample.value), units);
    brainText(out, y, label, value);
}

void brainDecimal(lgfx::LGFXBase& out, int y, const char* label, bool valid, float sample, const char* units,
                  int valueX = 132, int decimals = 1) {
    char value[24] = "N/A";
    if (valid) snprintf(value, sizeof(value), "%.*f%s", decimals, sample, units);
    brainText(out, y, label, value, 12, valueX);
}

void contextLabel(char* output, size_t size, waddleBrain::ContextKey key) {
    if (!key.valid()) {
        snprintf(output, size, "UNKNOWN");
        return;
    }
    constexpr const char* movements[] = {"Still", "Walk", "Cycle", "Drive"};
    constexpr const char* levels[] = {"Lo", "Mid", "Hi"};
    constexpr const char* fixes[] = {"Poor", "Mid", "Good"};
    using namespace waddleBrain;
    const unsigned gps = key.index % gpsCategories;
    const unsigned battery = key.index / gpsCategories % batteryCategories;
    const unsigned radio = key.index / (gpsCategories * batteryCategories) % radioCategories;
    const unsigned movement = key.index / (gpsCategories * batteryCategories * radioCategories);
    snprintf(output, size, "%s/%s/%s/%s", movements[movement], levels[radio], levels[battery], fixes[gps]);
}

void composeBrain(lgfx::LGFXBase& out, const TelemetrySnapshot& state, uint8_t page, int32_t food,
                  const OperatingProfiles& profiles, uint32_t now, bool profileSaved,
                  const PerformanceEvaluator& evaluation, const waddleBrain::LiveLearning& learning,
                  waddleBrain::ContextKey learningContext, const waddleBrain::ShadowAdvisor& shadow,
                  const waddleBrain::AutonomousController& autonomous, const waddleBrain::BrainStorage& brain,
                  const devicePower::Hardware& hardware) {
    static constexpr const char* titles[] = { "MOVEMENT", "RADIO", "GPS QUALITY", "HARDWARE",
                                            "OPERATING PROFILE", "EVALUATION", "LIVE LEARNING", "CONTEXT ESTIMATES",
                                            "SHADOW DECISIONS", "SHADOW COUNTS", "AUTONOMOUS", "AUTO PROTECTION",
                                            "BRAIN MANAGEMENT", "HARDWARE / POWER" };
    static_assert(sizeof(titles) / sizeof(titles[0]) == brainPageCount, "Each brain page needs a title");
    words(out, 6, 4, Ink, "WaddleBrain", 2);
    out.fillRoundRect(167, 5, 67, 13, 3, color(out, Paper));
    words(out, 173, 8, Olive, "OBSERVING");
    words(out, 6, 24, Olive, titles[page]);
    words(out, 131, 24, Ink, waddleBrain::learnsFromEvaluation(learning.mode()) ? "Learning enabled" : "Learning disabled");
    out.fillRoundRect(5, 36, 230, 83, 4, color(out, Paper));
    out.drawRoundRect(5, 36, 230, 83, 4, color(out, Line));

    switch (page) {
        case 0: {
            const auto& movement = state.movement;
            brainText(out, 42, "GPS mode", movementModeName(movement.mode), 12, 82);
            brainDecimal(out, 54, "Speed", movement.gpsValid, movement.speedMph, " mph", 82);
            brainDecimal(out, 66, "10 s avg", movement.gpsValid, movement.smoothedMph, " mph", 82);
            brainText(out, 78, "IMU motion", state.physicalMotion.valid
                ? physicalMotionName(state.physicalMotion.value) : "N/A", 12, 82);
            brainDecimal(out, 90, "Accel", state.accelerationG.valid, state.accelerationG.value, " g", 82, 2);
            brainDecimal(out, 102, "Accel SD", state.accelerationStdDevG.valid,
                         state.accelerationStdDevG.value, " g", 82, 3);
            const char* face = sprite + 1 + poseCount * poseStride + duckFood::expression(food) * faceStride;
            drawDuck(out, 170, 47, idlePoses[0], face);
            break;
        }
        case 1:
            brainNumber(out, 42, "Wi-Fi obs / min", state.wifi.observationsPerMinute);
            brainNumber(out, 54, "BLE obs / min", state.ble.observationsPerMinute);
            brainNumber(out, 66, "New uniques / min", state.recentUnique);
            brainDecimal(out, 78, "Mean Wi-Fi RSSI", state.wifi.averageRssi.valid, state.wifi.averageRssi.value, " dBm");
            brainDecimal(out, 90, "Mean BLE RSSI", state.ble.averageRssi.valid, state.ble.averageRssi.value, " dBm");
            brainText(out, 102, "Radio activity", state.activity.valid ? radioActivityName(state.activity.value) : "N/A");
            break;
        case 2:
            brainText(out, 44, "Fix status", state.gpsStatus.valid ? gpsStatusName(state.gpsStatus.value) : "N/A");
            brainNumber(out, 58, "Satellites", state.satellites);
            brainDecimal(out, 72, "HDOP", state.hdop.valid, state.hdop.value, "", 132, 2);
            brainDecimal(out, 86, "Last fix age", state.fixAgeMs.valid, state.fixAgeMs.value / 1000.0f, " s");
            brainDecimal(out, 100, "Session coverage", state.gpsCoveragePercent.valid, state.gpsCoveragePercent.value, "%");
            break;
        case 3: {
            const auto& battery = state.batteryPercent;
            const auto& voltage = state.batteryMv;
            char power[24] = "N/A";
            if (battery.valid && voltage.valid)
                snprintf(power, sizeof(power), "%lu%% / %lu mV",
                         static_cast<unsigned long>(battery.value), static_cast<unsigned long>(voltage.value));
            else if (battery.valid) snprintf(power, sizeof(power), "%lu%% / N/A", static_cast<unsigned long>(battery.value));
            else if (voltage.valid) snprintf(power, sizeof(power), "N/A / %lu mV", static_cast<unsigned long>(voltage.value));
            brainText(out, 40, "Battery", power);
            brainNumber(out, 49, "Free heap", state.freeHeapBytes, " B");
            brainNumber(out, 58, "Session min heap", state.minimumHeapBytes, " B");
            brainNumber(out, 67, "Logging queue", state.queuePercent, "%");
            brainNumber(out, 76, "Dropped obs", state.droppedObservations);
            brainNumber(out, 85, "SD write errors", state.sdWriteErrors);
            brainNumber(out, 94, "Scan cycle", state.scanCycleMs, " ms");
            brainNumber(out, 103, "Mean scan cycle", state.averageScanCycleMs, " ms");
            break;
        }
        case 4: {
            const auto& config = profiles.configuration();
            brainText(out, 40, "Current profile", config.name);
            brainText(out, 50, "Selection", "MANUAL");
            const uint32_t elapsed = profiles.usage(now).activeMs / 1000;
            char value[24];
            snprintf(value, sizeof(value), "%luh %02lum %02lus", static_cast<unsigned long>(elapsed / 3600),
                     static_cast<unsigned long>(elapsed / 60 % 60), static_cast<unsigned long>(elapsed % 60));
            brainText(out, 60, "Time in profile", value);
            snprintf(value, sizeof(value), "%u ms", unsigned(config.scanRestMs));
            brainText(out, 70, "Passive cycle gap", value);
            snprintf(value, sizeof(value), "%u ms/ch + %u s",
                     unsigned(passiveWifi::channelDwellMs), unsigned(bleSurvey::listenSeconds));
            brainText(out, 80, "Wi-Fi + BLE listen", value);
            snprintf(value, sizeof(value), "%u / %u ms", unsigned(config.dashboardMs), unsigned(config.mapDisplayMs));
            brainText(out, 90, "Display waddle/map", value);
            snprintf(value, sizeof(value), "Scan + GPS %lu s", static_cast<unsigned long>(observationRouteFlushMs / 1000));
            brainText(out, 100, "SD flush", value);
            if (profiles.requested() != profiles.current()) {
                brainText(out, 110, "Queued", profileName(profiles.requested()));
            } else if (!profileSaved) {
                brainText(out, 110, "Save failed", "Until reboot");
            } else {
                snprintf(value, sizeof(value), "%u / %u ms", unsigned(config.telemetryUpdateMs),
                         unsigned(config.telemetryLogMs));
                brainText(out, 110, "Telemetry read/log", value);
            }
            break;
        }
        case 5: {
            const auto& recent = evaluation.record();
            const auto* latest = recent.reliability == ReliabilityConstraint::Failed ? &recent : evaluation.latestCompleted();
            const auto reward = evaluation.latestReward();
            char value[24];
            brainText(out, 39, "Active profile", profiles.configuration().name);
            snprintf(value, sizeof(value), "%lu / %lu s", static_cast<unsigned long>(evaluation.progressMs(now) / 1000),
                     static_cast<unsigned long>(evaluation.windowMs() / 1000));
            brainText(out, 48, "Window progress", value);
            if (reward.valid) snprintf(value, sizeof(value), "%.3f  %s", reward.value, profileName(evaluation.latestRewardProfile()));
            else strcpy(value, "N/A");
            brainText(out, 57, "Last reward V2", value, 12, 126);
            const auto reliability = latest ? latest->score(RewardPart::Reliability) : EvaluationScore{};
            const char* constraint = latest ? reliabilityName(latest->reliability) : "N/A";
            if (reliability.valid) snprintf(value, sizeof(value), "%.3f  %s", reliability.value, constraint);
            else snprintf(value, sizeof(value), "N/A  %s", constraint);
            brainText(out, 66, "Reliability / gate", value);
            const auto adequacy = latest ? latest->score(RewardPart::Adequacy) : EvaluationScore{};
            const auto efficiency = latest ? latest->score(RewardPart::Efficiency) : EvaluationScore{};
            const auto health = latest ? latest->score(RewardPart::Health) : EvaluationScore{};
            brainDecimal(out, 75, "Survey adequacy", adequacy.valid, adequacy.value, "", 132, 3);
            brainDecimal(out, 84, "Resource efficiency", efficiency.valid, efficiency.value, "", 132, 3);
            brainDecimal(out, 93, "Processing health", health.valid, health.value, "", 132, 3);
            brainDecimal(out, 102, "Reward confidence", reward.valid, evaluation.latestRewardConfidence(), "", 132, 3);
            snprintf(value, sizeof(value), "%lu / %lu", static_cast<unsigned long>(evaluation.completedCount()),
                     static_cast<unsigned long>(evaluation.attemptedCount()));
            brainText(out, 111, "Full / started windows", value);
            break;
        }
        case 6: {
            const auto& stats = learning.engine().statistics();
            const auto& counts = learning.totals();
            const auto& reward = learning.latestAccepted();
            char value[28];
            brainText(out, 39, "Mode", waddleBrain::learningModeName(learning.mode()));
            brainText(out, 48, "Active profile", profiles.configuration().name);
            contextLabel(value, sizeof(value), learningContext);
            brainText(out, 57, "Current context", value, 12, 126);
            brainDecimal(out, 66, "Last accepted", reward.valid, reward.value, "", 132, 3);
            snprintf(value, sizeof(value), "%llu", static_cast<unsigned long long>(counts.accepted()));
            brainText(out, 75, "Total accepted", value);
            snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counts.negative));
            brainText(out, 84, "Negative", value);
            snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counts.rejected));
            brainText(out, 93, "Rejected", value);
            snprintf(value, sizeof(value), "%u/%u  %.1f%%", unsigned(stats.exploredContexts),
                     unsigned(waddleBrain::contextCount), stats.actionCoverage() * 100.0f);
            brainText(out, 102, "Contexts / coverage", value);
            brainText(out, 111, "Autonomous control", "DISABLED");
            break;
        }
        case 7: {
            const auto& engine = learning.engine();
            const auto shown = learningContext.valid() ? learningContext : learning.latestAcceptedContext();
            const auto estimates = engine.estimates(shown);
            char value[28];
            contextLabel(value, sizeof(value), shown);
            brainText(out, 40, !learningContext.valid() && shown.valid() ? "Last trained" : "Mv/RF/Bat/GPS",
                      value, 12, 126);
            for (uint8_t i = 0; i < profileCount; ++i) {
                const auto& entry = estimates.actions[i].estimate;
                if (!estimates.valid) strcpy(value, "N/A");
                else if (!entry.experiences) strcpy(value, "UNTRAINED / 0");
                else snprintf(value, sizeof(value), "%.3f / %lu", entry.estimatedReward,
                              static_cast<unsigned long>(entry.experiences));
                brainText(out, 49 + 9 * i, profileName(static_cast<OperatingProfile>(i)), value);
            }
            brainText(out, 76, "Algorithm", "Contextual epsilon-greedy", 12, 75);
            snprintf(value, sizeof(value), "%u B", unsigned(engine.tableBytes()));
            brainText(out, 85, "Table memory", value);
            snprintf(value, sizeof(value), "%.0f%%", engine.configuration().epsilon * 100.0f);
            brainText(out, 94, "Exploration setting", value);
            const auto& counts = learning.sessionCounts();
            snprintf(value, sizeof(value), "%llu/%lu/%lu", static_cast<unsigned long long>(counts.accepted()),
                     static_cast<unsigned long>(counts.negative), static_cast<unsigned long>(counts.rejected));
            brainText(out, 103, "Waddle A/N/R", value, 12, 102);
            break;
        }
        case 8: {
            const bool enabled = learning.mode() == waddleBrain::LearningMode::Shadow;
            const auto* current = shadow.current();
            const auto* decision = enabled && current && current->validity != waddleBrain::ShadowValidity::Disabled
                ? current : nullptr;
            char value[28];
            brainText(out, 39, "Mode", waddleBrain::learningModeName(learning.mode()));
            contextLabel(value, sizeof(value), learningContext);
            brainText(out, 48, "Current context", value, 12, 126);
            brainText(out, 57, "Active profile", profiles.configuration().name);
            brainText(out, 66, "Suggested profile", decision ? profileName(decision->recommendation.profile) : "N/A");
            const char* reason = enabled ? "Waiting for next window" : "Shadow inactive";
            if (decision) {
                reason = decision->validity == waddleBrain::ShadowValidity::Stale ? "Stale: context changed"
                    : waddleBrain::shadowReasonText(decision->reason);
            }
            words(out, 12, 75, Ink, reason);
            words(out, 12, 84, Blue, "Conf");
            words(out, 45, 84, Ink, decision ? waddleBrain::shadowConfidenceName(decision->confidence) : "N/A");
            if (enabled && shadow.activeSession()) {
                const auto remaining = evaluation.windowMs() - evaluation.progressMs(now);
                snprintf(value, sizeof(value), "%lu s", static_cast<unsigned long>((remaining + 999) / 1000));
            } else strcpy(value, "N/A");
            words(out, 126, 84, Blue, "Next window");
            words(out, 198, 84, Ink, value);
            if (!decision) strcpy(value, "N/A");
            else {
                const auto& estimate = decision->recommendedEstimate();
                if (!estimate.experiences) strcpy(value, "UNTRAINED / 0");
                else if (!estimate.adaptive.samples) snprintf(value, sizeof(value), "%.3f prior", estimate.estimatedReward);
                else snprintf(value, sizeof(value), "%.3f / %.1f", estimate.adaptive.mean, estimate.adaptive.effective());
            }
            brainText(out, 93, "Recent / evidence", value);
            const auto& counts = shadow.sessionCounts();
            snprintf(value, sizeof(value), "%lu/%lu/%lu", static_cast<unsigned long>(counts.matched),
                     static_cast<unsigned long>(counts.differed), static_cast<unsigned long>(counts.followed));
            brainText(out, 102, "Match/Diff/Follow", value, 12, 120);
            brainText(out, 111, "Autonomous control", "DISABLED");
            break;
        }
        case 9: {
            using waddleBrain::ShadowCounts;
            struct Row { const char* label; uint32_t ShadowCounts::*field; };
            constexpr Row rows[] = {
                {"Total", &ShadowCounts::total}, {"Exploration", &ShadowCounts::exploration},
                {"Exploitation", &ShadowCounts::exploitation}, {"Fallback", &ShadowCounts::fallback},
                {"Matched at issue", &ShadowCounts::matched}, {"Different at issue", &ShadowCounts::differed},
                {"Context stale", &ShadowCounts::invalidated}, {"Followed by P", &ShadowCounts::followed},
            };
            const auto& session = shadow.sessionCounts();
            const auto& lifetime = shadow.lifetimeCounts();
            words(out, 124, 39, Olive, "WADDLE");
            words(out, 183, 39, Olive, "POWER ON");
            for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
                const int y = 48 + 9 * i;
                const auto field = rows[i].field;
                char value[16];
                words(out, 12, y, Blue, rows[i].label);
                snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(session.*field));
                words(out, 124, y, Ink, value);
                if (lifetime.*field <= 99999999u)
                    snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(lifetime.*field));
                else strcpy(value, ">99M");
                words(out, 183, y, Ink, value);
            }
            break;
        }
        case 10: {
            using namespace waddleBrain;
            const auto& decision = autonomous.decision();
            const bool enabled = learning.mode() == LearningMode::Autonomous;
            char value[28];
            brainText(out, 39, "Mode", learningModeName(learning.mode()));
            contextLabel(value, sizeof(value), learningContext);
            brainText(out, 48, "Current context", value, 12, 126);
            brainText(out, 57, "Active profile", profiles.configuration().name);
            brainText(out, 66, "Suggested profile",
                      decision.hasRecommendation ? profileName(decision.proposal.recommendation.profile) : "N/A");
            brainText(out, 75, "Pending transition", autonomous.pending() ? profileName(decision.requested) : "N/A");
            const auto reason = decision.proposal.recommendation.reason;
            const char* selection = reason == RecommendationReason::Exploration ? "Explore"
                : reason == RecommendationReason::Exploitation ? "Exploit" : "Fallback";
            if (decision.hasRecommendation)
                snprintf(value, sizeof(value), "%s / %s", selection, shadowConfidenceName(decision.proposal.confidence));
            else strcpy(value, "N/A");
            brainText(out, 84, "Type / confidence", value, 12, 120);
            words(out, 12, 93, Ink, autonomousReasonText(decision.reason));
            if (autonomous.running()) {
                const auto time = evaluation.windowMs() - evaluation.progressMs(now);
                snprintf(value, sizeof(value), "%lu s / %lu s", static_cast<unsigned long>((time + 999) / 1000),
                         static_cast<unsigned long>((autonomous.dwellRemaining(now) + 999) / 1000));
            } else strcpy(value, enabled ? "Waiting for waddle" : "N/A");
            brainText(out, 102, "Next / dwell", value, 12, 120);
            brainText(out, 111, "Outcome", decision.proposal.id ? autonomousOutcomeName(decision.outcome) : "N/A");
            break;
        }
        case 11: {
            using namespace waddleBrain;
            const auto& counts = autonomous.counts();
            const auto& decision = autonomous.decision();
            const auto restricted = autonomous.restrictedProfiles(now);
            char value[24];
            brainText(out, 40, "Reliability gate", autonomous.faulted() ? "FAULT" : "98% ACTIVE");
            snprintf(value, sizeof(value), "%s%s%s", restricted & profileAction(OperatingProfile::Economy) ? "Eco " : "",
                     restricted & profileAction(defaultProfile) ? "Bal " : "",
                     restricted & profileAction(OperatingProfile::Performance) ? "Perf" : "");
            brainText(out, 50, "Restricted", restricted ? value : "None");
            snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counts.decisions));
            brainText(out, 60, "Decisions", value);
            snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counts.applied));
            brainText(out, 70, "Applied", value);
            snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counts.blocked));
            brainText(out, 80, "Blocked", value);
            snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counts.overrides));
            brainText(out, 90, "P overrides", value);
            brainText(out, 100, "Manual override", decision.reason == AutoReason::ManualOverride ? "ACTIVE" : "P AVAILABLE");
            if (decision.hasRecommendation) words(out, 12, 110, Ink, shadowReasonText(decision.proposal.reason));
            break;
        }
        case brainPowerPage: {
            char value[32];
            brainText(out, 40, "Power / display", hardware.preferences.mode == devicePower::Mode::Idle
                ? (hardware.displayAwake ? "Idle / awake" : "Idle / asleep") : "Active / awake");
            snprintf(value, sizeof(value), "%s / %u MHz", devicePower::timeoutLabels[hardware.preferences.timeout], hardware.cpuMhz);
            brainText(out, 49, "Timeout / CPU", value);
            const auto seconds = [](uint64_t ms) { return static_cast<unsigned long long>(ms / 1000); };
            snprintf(value, sizeof(value), "%llu / %llu s", seconds(hardware.usage.awakeMs), seconds(hardware.usage.asleepMs));
            brainText(out, 58, "Screen on / off", value);
            snprintf(value, sizeof(value), "%llu / %llu s", seconds(hardware.usage.surveyMs), seconds(hardware.usage.companionMs));
            brainText(out, 67, "Survey / idle time", value);
            snprintf(value, sizeof(value), "%llu s", seconds(hardware.usage.awakeMs + hardware.usage.asleepMs));
            brainText(out, 76, "Uptime", value);
            brainText(out, 85, "GNSS", hardware.gps);
            if (hardware.batteryPercent >= 0 && hardware.millivolts > 0)
                snprintf(value, sizeof(value), "%d%% / %d mV", hardware.batteryPercent, hardware.millivolts);
            else if (hardware.millivolts > 0) snprintf(value, sizeof(value), "%d mV", hardware.millivolts);
            else strcpy(value, "Unavailable");
            brainText(out, 94, "Battery", value);
            snprintf(value, sizeof(value), "%lu / %lu", static_cast<unsigned long>(hardware.usage.draws),
                     static_cast<unsigned long>(hardware.usage.hiddenFrames));
            brainText(out, 103, "Draws / skipped", value);
            brainText(out, 112, "External power", hardware.vbus < 0 ? "Unknown" : hardware.vbus >= 4000 ? "Present" : "Absent");
            break;
        }
        case brainManagementPage: {
            using namespace waddleBrain;
            const auto& stats = learning.engine().statistics();
            char value[28];
            brainText(out, 40, "Storage", brainStatusText(brain.status()), 12, 78);
            snprintf(value, sizeof(value), "%llu", static_cast<unsigned long long>(learning.totals().accepted()));
            brainText(out, 49, "Lifetime samples", value);
            snprintf(value, sizeof(value), "%u/%u  %u/%u", unsigned(stats.exploredContexts), unsigned(contextCount),
                     unsigned(stats.exploredActions), unsigned(contextActionCount));
            brainText(out, 58, "Contexts / actions", value, 12, 126);
            snprintf(value, sizeof(value), "%.1f%%", stats.actionCoverage() * 100.0f);
            words(out, 12, 67, Blue, "Coverage");
            words(out, 70, 67, Ink, value);
            snprintf(value, sizeof(value), "%u", unsigned(brainFormatVersion));
            words(out, 130, 67, Blue, "Format");
            words(out, 178, 67, Ink, value);
            if (brain.generation()) snprintf(value, sizeof(value), "%u B", unsigned(brainFileBytes));
            else strcpy(value, "N/A");
            words(out, 12, 76, Blue, "File size");
            words(out, 72, 76, Ink, value);
            words(out, 130, 76, Blue, "Backup");
            words(out, 178, 76, Ink, brain.backupAvailable() ? "Yes" : "No");
            if (brain.hasSavedThisBoot())
                snprintf(value, sizeof(value), "%lu s ago", static_cast<unsigned long>((now - brain.lastSaveMs()) / 1000));
            else strcpy(value, "N/A this boot");
            brainText(out, 85, "Last save", value);
            brainText(out, 94, "Unsaved", brain.dirty() ? "YES" : "NO");
            if (brain.confirmation() != BrainCommand::None) {
                words(out, 12, 110, Amber, brainConfirmationText(brain.confirmation()));
                words(out, 6, 125, Ink, "Enter CONFIRM  Esc CANCEL");
            } else {
                if (brain.status() == BrainStatus::Exported && *brain.lastExport())
                    brainText(out, 103, "Exported file", brain.lastExport());
                else {
                    snprintf(value, sizeof(value), "%llu / %llu",
                             static_cast<unsigned long long>(learning.powerOnCounts().accepted()),
                             static_cast<unsigned long long>(learning.sessionCounts().accepted()));
                    brainText(out, 103, "Boot / waddle", value);
                }
                words(out, 6, 112, Ink, "S SAVE E EXPORT U IMPORT");
                words(out, 6, 125, Ink, "B RESTORE X RESET  , / PAGE");
            }
            snprintf(value, sizeof(value), "%u/%d", unsigned(page) + 1, brainPageCount);
            words(out, 210, 125, Blue, value);
            return;
        }
    }
    char pageLabel[6];
    snprintf(pageLabel, sizeof(pageLabel), "%u/%d", unsigned(page) + 1, brainPageCount);
    words(out, 6, 125, Ink, "I BACK");
    words(out, 85, 125, Ink, ", / PAGE");
    if (page == 4) words(out, 149, 125, Ink, "P PROFILE");
    if (page >= 6) words(out, 149, 125, Ink, "L MODE");
    words(out, 210, 125, Blue, pageLabel);
}

void composeSettings(lgfx::LGFXBase& out, int selected, int percent, bool recording,
                     const char* message, const char* duckName, devicePower::Preferences power) {
    words(out, 8, 7, Olive, "Settings", 2);
    drawBattery(out, percent, 187);
    out.drawFastHLine(8, 25, 224, color(out, Line));
    constexpr int visibleRows = 3;
    const int first = max(0, selected - visibleRows + 1);
    const int end = min(deviceSettings::rowCount, first + visibleRows);
    for (int i = first; i < end; ++i) {
        const int y = 31 + (i - first) * 24;
        const bool active = i == selected;
        out.fillRoundRect(8, y, 224, 21, 4, color(out, Paper));
        out.drawRoundRect(8, y, 224, 21, 4, color(out, active ? Olive : Line));
        words(out, 15, y + 7, active ? Olive : Ink, active ? ">" : " ");
        words(out, 29, y + 7, Ink, deviceSettings::rows[i].label);
        switch (deviceSettings::rows[i].setting) {
            case deviceSettings::Setting::Charging:
                words(out, 136, y + 7, Olive, recording ? "Save & start" : "Start");
                break;
            case deviceSettings::Setting::Theme:
                words(out, 136, y + 7, Blue, themes[themeIndex].name);
                out.fillRect(190, y + 6, 8, 9, color(out, Background));
                out.fillRect(200, y + 6, 8, 9, color(out, Line));
                out.fillRect(210, y + 6, 8, 9, color(out, Olive));
                break;
            case deviceSettings::Setting::DuckName:
                words(out, 136, y + 7, Blue, *duckName ? duckName : "Duck");
                break;
            case deviceSettings::Setting::DuckProfile:
                words(out, 136, y + 7, Blue, "Life and mood");
                break;
            case deviceSettings::Setting::Power:
                words(out, 136, y + 7, Blue, power.mode == devicePower::Mode::Active ? "Active" : "Idle");
                break;
            case deviceSettings::Setting::DisplayTimeout:
                words(out, 136, y + 7, Blue, devicePower::timeoutLabels[power.timeout]);
                break;
        }
    }
    if (*message) words(out, 8, 108, Amber, message);
    else if (deviceSettings::rows[selected].setting == deviceSettings::Setting::Theme)
        words(out, 8, 108, Blue, ", /  Change color");
    out.drawFastHLine(8, 119, 224, color(out, Line));
    words(out, 8, 124, Ink, "Esc Back     ; . Move     Ent Select");
}

void composeDuckName(lgfx::LGFXBase& out, const char* draft, const char* message) {
    words(out, 8, 7, Olive, "Duck name", 2);
    out.drawFastHLine(8, 25, 224, color(out, Line));
    words(out, 8, 34, Ink, "14 characters. Leave blank to reset.");
    out.fillRoundRect(8, 51, 224, 33, 4, color(out, Paper));
    out.drawRoundRect(8, 51, 224, 33, 4, color(out, Olive));
    words(out, 16, 60, *draft ? Ink : Blue, *draft ? draft : "Duck", 2);
    out.drawFastHLine(16 + strlen(draft) * 12, 77, 9, color(out, Olive));
    if (*message) words(out, 8, 99, Amber, message);
    out.drawFastHLine(8, 119, 224, color(out, Line));
    words(out, 8, 124, Ink, "Esc Cancel    Del Erase    Ent Save");
}

void drawSleepingDuck(lgfx::LGFXBase& out, uint32_t now) {
    constexpr int breaths[] = { 0, 3, 6, 3 };
    const int phase = (now / 500) % 4;
    out.fillEllipse(59, 105, 29, 3, color(out, 0));
    drawDuck(out, 29, 46, idlePoses[phase], sleepingFace, breaths[phase]);
    words(out, 52, 41 - phase, Blue, "z");
    words(out, 66, 37 - phase, Blue, "z");
    words(out, 81, 31 - phase, Olive, "z", 2);
}

void composeCharging(lgfx::LGFXBase& out, const ChargeStatus& battery, uint32_t now) {
    words(out, 10, 8, Amber, "Charging mode", 2);
    out.drawFastHLine(10, 27, 220, color(out, Line));
    out.drawFastVLine(120, 36, 70, color(out, Line));
    drawSleepingDuck(out, now);

    constexpr int readoutX = 130;
    char label[20];
    if (battery.percent >= 0) snprintf(label, sizeof(label), "%d%%", battery.percent);
    else strcpy(label, "--%");
    words(out, readoutX, 38, Amber, label, 3);
    out.fillRoundRect(readoutX, 66, 99, 8, 3, color(out, Paper));
    if (battery.percent > 0)
        out.fillRect(readoutX + 2, 68, (battery.percent * 95 + 99) / 100, 4, color(out, Olive));
    if (battery.millivolts > 0) snprintf(label, sizeof(label), "%d mV", battery.millivolts);
    else strcpy(label, "Voltage N/A");
    words(out, readoutX, 80, Blue, label);
    if (battery.minutesToFull > 0) {
        snprintf(label, sizeof(label), "~%d min to 100%%", battery.minutesToFull);
    } else if (battery.percent == 100) strcpy(label, "At full voltage");
    else if (battery.usbPower || battery.risingVoltage) strcpy(label, "Estimating time");
    else strcpy(label, "Power unconfirmed");
    words(out, readoutX, 93, Olive, label);
    if (battery.millivoltsPerMinute > 0) {
        snprintf(label, sizeof(label), "+%d mV/min", battery.millivoltsPerMinute);
        words(out, readoutX, 106, Blue, label);
    }

    out.drawFastHLine(10, 118, 220, color(out, Line));
    words(out, 10, 124, Blue, "Power switch ON");
    words(out, 155, 124, Amber, "Any key Back");
}

void applyTheme(const ThemeColors& theme) {
    if (applied == &theme) return;
    applied = &theme;
    palette[0] = theme.shadow;
    for (int i = 0; i < 6; ++i) palette[Background + i] = theme.ui[i];
    if (frameReady) {
        for (int i = 0; i < 16; ++i) {
            const auto rgb = palette[i];
            frame.setPaletteColor(i, uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb));
        }
    }
}

template <typename Compose>
void render(const ThemeColors& theme, Compose draw) {
    applyTheme(theme);
    lgfx::LGFXBase& out = frameReady ? static_cast<lgfx::LGFXBase&>(frame) : M5Cardputer.Display;
    if (!frameReady) out.startWrite();
    out.setTextFont(1);
    out.setTextWrap(false);
    out.fillScreen(color(out, Background));
    draw(out);
    if (frameReady) frame.pushSprite(0, 0);
    else out.endWrite();
}
}

void beginDashboard() {
    auto& lcd = M5Cardputer.Display;
    lcd.setRotation(0);
    if (lcd.width() < lcd.height()) lcd.setRotation(1);
    frame.setColorDepth(4);
    frameReady = frame.createSprite(width, height) && frame.createPalette(palette, sizeof(palette) / sizeof(palette[0]));
    if (!frameReady) frame.deleteSprite();
}

uint8_t dashboardThemeCount() { return sizeof(themes) / sizeof(themes[0]); }

void setDashboardTheme(uint8_t theme) { themeIndex = theme < dashboardThemeCount() ? theme : 0; }

void drawDashboard(const Dashboard& state) {
    render(themes[themeIndex], [&](lgfx::LGFXBase& out) { compose(out, state); });
}

void drawSettings(int selected, int batteryPercent, bool recording, const char* message, const char* duckName, devicePower::Preferences power) {
    render(themes[themeIndex], [&](lgfx::LGFXBase& out) { composeSettings(out, selected, batteryPercent, recording, message, duckName, power); });
}

void drawDuckName(const char* draft, const char* message) {
    render(themes[themeIndex], [&](lgfx::LGFXBase& out) { composeDuckName(out, draft, message); });
}

void drawDuckProfile(const waddleLife::History& h, waddleLife::Age age, waddleLife::Age away, waddleLife::Mood mood,
                     unsigned energy, int32_t food, int battery, const char* name, const char* preference,
                     int page, int selection, bool confirm, const char* message) {
    using namespace waddleLife;
    render(themes[themeIndex], [&](lgfx::LGFXBase& out) {
        const char* const headings[] = {"Duck profile", "Survey history", "Duck and brain", "Milestones", "Personalize", "Profile data"};
        words(out, 8, 7, Olive, headings[page], 2);
        drawBattery(out, battery, 187);
        out.drawFastHLine(8, 25, 224, color(out, Line));
        auto detail = [&](int row, const char* label, const char* value) {
            words(out, 8, 31 + row * 12, Blue, label);
            words(out, 137, 31 + row * 12, Ink, value);
        };
        char value[24];
        auto number = [&](int row, const char* label, uint64_t n) {
            snprintf(value, sizeof(value), "%llu", static_cast<unsigned long long>(n));
            detail(row, label, value);
        };
        auto duration = [&](int row, const char* label, uint64_t seconds) {
            if (seconds >= 3600) snprintf(value, sizeof(value), "%llu h %02u m", static_cast<unsigned long long>(seconds / 3600),
                                          unsigned(seconds / 60 % 60));
            else snprintf(value, sizeof(value), "%u m %02u s", unsigned(seconds / 60), unsigned(seconds % 60));
            detail(row, label, value);
        };
        auto distance = [&](int row, const char* label, uint64_t mm) {
            snprintf(value, sizeof(value), "%.2f km", double(mm) / 1000000);
            detail(row, label, value);
        };
        switch (page) {
            case 0:
                detail(0, "Name", *name ? name : "Duck");
                detail(1, "Mood", moodName(mood));
                snprintf(value, sizeof(value), "%ld", static_cast<long>(food));
                detail(2, "Food", value);
                number(3, "Fictional energy", energy);
                if (age.known) {
                    snprintf(value, sizeof(value), "%llu days", static_cast<unsigned long long>(age.seconds / daySeconds));
                    detail(4, "Calendar age", value);
                } else detail(4, "Calendar age", "Unavailable");
                if (away.known) duration(5, away.calendar ? "Last waddle ago" : "Away (on-time)", away.seconds);
                else detail(5, "Last waddle", "No record");
                break;
            case 1:
                snprintf(value, sizeof(value), "%lu / %lu", static_cast<unsigned long>(h.meaningful),
                         static_cast<unsigned long>(h.completed));
                detail(0, "Meaningful / saved", value);
                number(1, "Interrupted", h.interrupted);
                distance(2, "Verified distance", h.distanceMm);
                duration(3, "Survey time", h.surveySeconds);
                duration(4, "Longest outing", h.longestSeconds);
                duration(5, "Powered on", h.poweredSeconds);
                break;
            case 2:
                number(0, "Accepted outcomes", h.learned);
                number(1, "Confirmed terminal", h.terminal);
                number(2, "Exploration", h.probes);
                number(3, "Auto transitions", h.transitions);
                number(4, "Learning milestones", lessonBadgeCount(h.badges));
                detail(5, "Established now", preference);
                break;
            case 3: {
                const int first = selection < 4 ? 0 : selection - 3;
                for (int n = 0; n < 4; ++n) {
                    const int index = first + n;
                    words(out, 8, 31 + n * 12, index == selection ? Olive : Ink, index == selection ? ">" : " ");
                    words(out, 23, 31 + n * 12, Ink, badgeName(static_cast<Badge>(index)));
                    words(out, 155, 31 + n * 12, Blue, h.badges & (1u << index) ? "Earned" : "Locked");
                }
                number(4, "Earned", badgeCount(h.badges));
                char recent[36];
                snprintf(recent, sizeof(recent), "Latest: %s", badgeName(h.lastBadge));
                words(out, 8, 91, Blue, recent);
                break;
            }
            case 4: {
                const char* const toggles[] = {"Personality", "Animate duck", "Mood messages"};
                for (int i = 0; i < 3; ++i) {
                    words(out, 8, 31 + i * 14, Olive, selection == i ? ">" : " ");
                    words(out, 23, 31 + i * 14, Ink, toggles[i]);
                    words(out, 137, 31 + i * 14, Blue, h.options & (1u << i) ? "On" : "Off");
                }
                words(out, 8, 85, Blue, "Rename in Settings > Duck name");
                break;
            }
            case 5:
                number(0, "Times fed", h.fed);
                distance(1, "Longest by distance", h.longestMm);
                words(out, 8, 58, Blue, "E  Export snapshot to microSD");
                words(out, 8, 70, Amber, "X  Reset personal statistics");
                if (confirm) words(out, 8, 88, Amber, "Reset?  Ent Confirm   Esc Cancel");
                else words(out, 8, 88, Ink, "History tracked since 1.2.7");
                break;
        }
        if (*message) words(out, 8, 107, Amber, message);
        else if (page == 0) words(out, 8, 107, Olive, "Ent Feed    ", 1);
        else if (page == 3) words(out, 8, 107, Olive, "; . Browse milestones");
        else if (page == 4) words(out, 8, 107, Olive, "; . Select   Ent Toggle");
        if (page == 0 && !*message && (h.options & personalityBit) && (h.options & messagesBit))
            words(out, 80, 107, Blue, moodMessage(mood));
        out.drawFastHLine(8, 119, 224, color(out, Line));
        snprintf(value, sizeof(value), "Esc Back   , /  Pages");
        words(out, 8, 124, Ink, value);
        snprintf(value, sizeof(value), "%d/%d", page + 1, duckProfilePages);
        words(out, 208, 124, Blue, value);
    });
}

void drawCharging(const ChargeStatus& battery, uint32_t now) {
    render(chargingColors, [&](lgfx::LGFXBase& out) { composeCharging(out, battery, now); });
}

void drawRouteMap(const RouteTrack& route, bool recording, uint32_t elapsedSeconds, int speedTenths) {
    render(themes[themeIndex], [&](lgfx::LGFXBase& out) { composeRouteMap(out, route, recording, elapsedSeconds, speedTenths); });
}

void drawBrain(const TelemetrySnapshot& state, uint8_t page, int32_t food,
               const OperatingProfiles& profiles, uint32_t now, bool profileSaved,
               const PerformanceEvaluator& evaluation, const waddleBrain::LiveLearning& learning,
               waddleBrain::ContextKey learningContext, const waddleBrain::ShadowAdvisor& shadow,
               const waddleBrain::AutonomousController& autonomous, const waddleBrain::BrainStorage& brain,
                  const devicePower::Hardware& hardware) {
    render(themes[themeIndex], [&](lgfx::LGFXBase& out) {
        composeBrain(out, state, page, food, profiles, now, profileSaved, evaluation, learning, learningContext,
                     shadow, autonomous, brain, hardware);
    });
}
