#include <M5Cardputer.h>
#include <SD.h>
#include <SPI.h>
#include <TinyGPSPlus.h>
#include <esp_system.h>
#include <mbedtls/md.h>
#include <stdio.h>
#include <unistd.h>
#include "AutonomousController.h"
#include "BleSurvey.h"
#include "CardBrainFiles.h"
#include "DeviceSettings.h"
#include "DuckDashboard.h"
#include "EnvironmentalTelemetry.h"
#include "LiveLearning.h"
#include "PassiveWifi.h"
#include "PerformanceEvaluator.h"
#include "RouteTrack.h"
#include "ShadowAdvisor.h"
#include "SurveyClock.h"
#include "SignalHistory.h"
#include "UsbRecordings.h"

namespace {
constexpr int sdCs = 12;
constexpr int sdMosi = 14;
constexpr int sdClock = 40;
constexpr int sdMiso = 39;
constexpr int loraCs = 5;  // The expansion connector shares the microSD SPI bus.
constexpr int gpsRx = 15;
constexpr int gpsTx = 13;
constexpr uint32_t gpsBaud = 115200;
constexpr uint32_t fixMaxAgeMs = RouteTrack::maximumFixAgeMs;
constexpr uint32_t bluetoothTimeoutMs = 6500;
constexpr uint32_t chargeSampleMs = 2000;
constexpr uint32_t imuSampleMs = 50;
constexpr char sdMountPoint[] = "/sd";
constexpr size_t keySize = 32;
enum class ScanStage { Idle, Wifi, Bluetooth };
enum class Screen { Dashboard, Map, Settings, Charging, Brain, DuckName };
enum Key : uint32_t {
    Escape = 1 << 0, Up = 1 << 1, Down = 1 << 2, Left = 1 << 3,
    Right = 1 << 4, Enter = 1 << 5, Record = 1 << 6, Any = 1 << 7, MapKey = 1 << 8,
    BrainKey = 1 << 9, ProfileKey = 1 << 10, LearningKey = 1 << 11,
    SaveBrainKey = 1 << 12, ExportBrainKey = 1 << 13, ImportBrainKey = 1 << 14,
    RestoreBrainKey = 1 << 15, ResetBrainKey = 1 << 16
};

TinyGPSPlus gps;
NmeaSurveyFields nmeaFields;
Measurement<uint32_t> gpsSatellites;
Measurement<float> gpsHdop;
EnvironmentalTelemetry telemetry(fixMaxAgeMs);
PerformanceEvaluator performance;
waddleBrain::LiveLearning learning;
waddleBrain::ShadowAdvisor shadow;
waddleBrain::AutonomousController autonomous;
waddleBrain::BrainStorage brain;
waddleBrain::CardBrainFiles brainFiles(sdMountPoint);
waddleBrain::BrainCommand brainCommand = waddleBrain::BrainCommand::None;
bool saveBrainAfterWaddle = false;
waddleBrain::ContextKey shadowStartContext;
bool shadowWindowPending = false;
OperatingProfiles profiles;
bool profileSaved = true;
auto& movement = telemetry.movement();
RouteTrack route;
SignalHistory signals;
FILE* logFile = nullptr;
FILE* telemetryFile = nullptr;
FILE* evaluationFile = nullptr;
FILE* learningFile = nullptr;
bool learningLogFailed = false;
FILE* shadowFile = nullptr;
bool shadowLogFailed = false;
FILE* autonomousFile = nullptr;
bool autonomousLogFailed = false;
uint8_t sessionKey[keySize];
char logPath[14] = "";
const char* status = "No survey open";
bool sdMounted = false;
bool radioReady = false;
bool recording = false;
ScanStage scanStage = ScanStage::Idle;
bool discardScan = false;
Screen screen = Screen::Dashboard;
Screen settingsBack = Screen::Dashboard;
Screen brainBack = Screen::Dashboard;
uint8_t brainPage = 0;
uint32_t keysDown = 0;
uint8_t theme = 0, normalBrightness;
int selectedSetting = 0;
const char* settingsMessage = "";
char duckName[deviceSettings::duckNameCapacity]{};
char duckNameDraft[deviceSettings::duckNameCapacity]{};
uint64_t heldNameKeys = 0;
ChargeMonitor charge;
uint32_t lastChargeRead = 0;
bool receivedNmea = false;
bool hadGpsFix = false;
uint32_t sessionStart = 0;
uint32_t finishedElapsedMs = 0;
uint32_t lastRouteFlush = 0;
uint32_t displayedRouteRevision = 0;
uint32_t displayedElapsedSeconds = 0;
bool displayedRecording = false;
int displayedSpeedTenths = -1;
uint32_t lastClockUpdate = 0;
uint32_t scanStart = 0;
uint32_t evaluationCycleStart = 0;
bool evaluationCycleRunning = false;
uint32_t lastScanEnd = 0;
uint32_t lastDraw = 0;
uint32_t lastBatteryRead = 0;
uint32_t lastImuSample = 0;
uint32_t lastTelemetryUpdate = 0, lastTelemetryWrite = 0;
int batteryPercent = -1;
uint32_t lastNmea = 0;
uint32_t bluetoothStart = 0;
uint32_t wifiTotal = 0;
uint32_t bluetoothTotal = 0;
uint32_t scans = 0;
bool scanStartHasFix = false;
double scanLatitude = 0;
double scanLongitude = 0;
char scanPrefix[64];
bool scanSaved = false;
bool roundMeasured = false;
bool roundSaved = false;
bool roundSawSignal = false;
bool indexFull = false;
SignalHistory::Place roundPlace;
double longitudeScale = 1;

bool hasFix() {
    return gps.location.isValid() && gps.location.age() <= fixMaxAgeMs;
}

waddleBrain::ContextKey currentLearningContext(uint32_t now) {
    const auto input = waddleBrain::makeLiveContext(now, movement.state(), telemetry.snapshot(),
                                                   receivedNmea && now - lastNmea <= fixMaxAgeMs);
    return learning.engine().classify(input);
}

FILE* openSessionFile(const char* path) {
    char fullPath[sizeof(sdMountPoint) + sizeof(logPath) - 1];
    snprintf(fullPath, sizeof(fullPath), "%s%s", sdMountPoint, path);
    return fopen(fullPath, "w");
}

void noteSdError(uint32_t now) {
    telemetry.noteSdWriteError(now);
    performance.observeSdError();
    autonomous.signalRecordingFault();
}

void closeEvaluationLog(uint32_t now, bool failed = false) {
    const bool closeFailed = evaluationFile && fclose(evaluationFile) != 0;
    evaluationFile = nullptr;
    if (failed || closeFailed) noteSdError(now);
}

void writeEvaluation(uint32_t now) {
    if (!evaluationFile) return;
    char row[1024], session[9];
    memcpy(session, logPath + 1, sizeof(session) - 1);
    session[sizeof(session) - 1] = '\0';
    const size_t length = formatEvaluationRow(row, sizeof(row), session, sessionStart, performance.record());
    if (!length || fwrite(row, 1, length, evaluationFile) != length || fflush(evaluationFile) != 0) {
        closeEvaluationLog(now, true);
    }
}

void closeLearningLog(uint32_t now, bool failed = false) {
    const bool closeFailed = learningFile && fclose(learningFile) != 0;
    learningFile = nullptr;
    if (failed || closeFailed) {
        learningLogFailed = true;
        noteSdError(now);
    }
}

void writeLearningEvent(uint32_t now) {
    if (learningLogFailed) return;
    if (!learningFile) {
        char path[sizeof(logPath)];
        memcpy(path, logPath, sizeof(path));
        path[1] = 'L';
        learningFile = openSessionFile(path);
        if (!learningFile || fputs(waddleBrain::learningCsvHeader, learningFile) < 0) {
            closeLearningLog(now, true);
            return;
        }
    }
    char row[352], session[9];
    memcpy(session, logPath + 1, sizeof(session) - 1);
    session[sizeof(session) - 1] = '\0';
    const size_t length = waddleBrain::formatLearningEvent(row, sizeof(row), session, sessionStart, learning.event());
    if (!length || fwrite(row, 1, length, learningFile) != length || fflush(learningFile) != 0)
        closeLearningLog(now, true);
}

void closeShadowLog(uint32_t now, bool failed = false) {
    const bool closeFailed = shadowFile && fclose(shadowFile) != 0;
    shadowFile = nullptr;
    if (failed || closeFailed) {
        shadowLogFailed = true;
        noteSdError(now);
    }
}

void writeShadowEvent(uint32_t now, waddleBrain::ShadowEvent event) {
    if (shadowLogFailed) return;
    if (!shadowFile) {
        char path[sizeof(logPath)];
        memcpy(path, logPath, sizeof(path));
        path[1] = 'S';
        shadowFile = openSessionFile(path);
        if (!shadowFile || fputs(waddleBrain::shadowCsvHeader, shadowFile) < 0) {
            closeShadowLog(now, true);
            return;
        }
    }
    char row[448], session[9];
    memcpy(session, logPath + 1, sizeof(session) - 1);
    session[sizeof(session) - 1] = '\0';
    const auto length = waddleBrain::formatShadowEvent(row, sizeof(row), session, sessionStart, now,
                                                       event, shadow.eventDecision(), profiles.current());
    if (!length || fwrite(row, 1, length, shadowFile) != length || fflush(shadowFile) != 0)
        closeShadowLog(now, true);
}

void closeAutonomousLog(uint32_t now, bool failed = false) {
    const bool closeFailed = autonomousFile && fclose(autonomousFile) != 0;
    autonomousFile = nullptr;
    if (failed || closeFailed) {
        autonomousLogFailed = true;
        noteSdError(now);
    }
}

void writeAutonomousEvent(uint32_t now, const char* event) {
    if (autonomousLogFailed) return;
    if (!autonomousFile) {
        char path[sizeof(logPath)];
        memcpy(path, logPath, sizeof(path));
        path[1] = 'A';
        autonomousFile = openSessionFile(path);
        if (!autonomousFile || fputs(waddleBrain::autonomousCsvHeader, autonomousFile) < 0) {
            closeAutonomousLog(now, true);
            return;
        }
    }
    char row[448], session[9];
    memcpy(session, logPath + 1, sizeof(session) - 1);
    session[sizeof(session) - 1] = '\0';
    const auto length = waddleBrain::formatAutonomousEvent(row, sizeof(row), session, sessionStart, now,
                                                           event, autonomous.decision());
    if (!length || fwrite(row, 1, length, autonomousFile) != length || fflush(autonomousFile) != 0)
        closeAutonomousLog(now, true);
}

uint8_t availableProfiles() {
    uint8_t mask = 0;
    for (uint8_t i = 0; i < profileCount; ++i) {
        if (OperatingProfiles::valid(static_cast<OperatingProfile>(i))) mask |= 1u << i;
    }
    return mask;
}

void cancelAutonomous(uint32_t now, waddleBrain::AutoReason reason, const char* event) {
    if (autonomous.pending()) profiles.cancelPending();
    if (autonomous.leave(now, profiles.current(), reason)) writeAutonomousEvent(now, event);
    shadowWindowPending = false;
}

void serviceAutonomousFault(uint32_t now) {
    if (learning.mode() != waddleBrain::LearningMode::Autonomous || !autonomous.running() || !autonomous.faulted()) return;
    cancelAutonomous(now, waddleBrain::AutoReason::RecordingFault, "recording_fault");
    learning.returnToManual();
}

void publishEvaluation(uint32_t now, waddleBrain::FailureAttribution attribution = waddleBrain::FailureAttribution::Unconfirmed) {
    const auto& evaluation = performance.record();
    const bool confirmed = autonomous.observeFailure(evaluation, attribution);
    const bool hasLearningEvent = learning.process(evaluation, confirmed ? attribution : waddleBrain::FailureAttribution::Unconfirmed);
    if (hasLearningEvent) brain.markDirty(now);
    if (evaluation.fullWindow && evaluation.reliability == ReliabilityConstraint::Failed && !confirmed)
        autonomous.signalRecordingFault();
    bool environmentChanged = evaluation.context.changes != 0;
    if (const auto* decision = shadow.current()) {
        const auto evaluated = learning.engine().classifyEvaluation(evaluation);
        environmentChanged |= evaluation.fullWindow && decision->context.valid() && evaluated.valid() &&
                              decision->context.index != evaluated.index;
    }
    const bool hasShadowEvent = shadow.closeWindow(evaluation.startMs, evaluation.sequence, environmentChanged);
    writeEvaluation(now);
    if (hasLearningEvent) writeLearningEvent(now);
    if (hasShadowEvent) writeShadowEvent(now, waddleBrain::ShadowEvent::EvaluationClosed);
    if (autonomous.linkEvaluation(evaluation.startMs, evaluation.sequence)) writeAutonomousEvent(now, "evaluation");
}

void queueShadowWindow(waddleBrain::ContextKey context) {
    shadowStartContext = context;
    shadowWindowPending = learning.mode() == waddleBrain::LearningMode::Shadow ||
                          learning.mode() == waddleBrain::LearningMode::Autonomous;
}

void issueShadowDecision(uint32_t now) {
    if (!shadowWindowPending || learning.mode() != waddleBrain::LearningMode::Shadow) return;
    shadowWindowPending = false;
    const auto start = performance.windowStartMs();
    if (recording && now - start <= 1000 &&
        shadow.openWindow(start, now, shadowStartContext, profiles.current(), learning)) {
        if (!shadow.eventDecision().recommendation.isFallback()) brain.markDirty(now);
        writeShadowEvent(now, waddleBrain::ShadowEvent::Decision);
    }
}

void issueAutonomousDecision(uint32_t now) {
    if (!recording || learning.mode() != waddleBrain::LearningMode::Autonomous || autonomous.pending() ||
        autonomous.faulted()) return;
    const bool safety = autonomous.needsSafetyFallback(now, profiles.current());
    if (!shadowWindowPending && !safety) return;
    shadowWindowPending = false;
    const auto start = performance.windowStartMs();
    if (!safety && now - start > 1000) return;
    const auto available = availableProfiles();
    const auto eligible = available & ~autonomous.restrictedProfiles(now);
    const auto context = safety ? currentLearningContext(now) : shadowStartContext;
    const auto proposal = waddleBrain::makeProfileRecommendation(start, now, context, profiles.current(), learning, eligible);
    if (!proposal.recommendation.isFallback()) brain.markDirty(now);
    if (!autonomous.consider(proposal, now, available, profiles.requested() != profiles.current(), safety)) return;
    if (autonomous.pending()) {
        const bool accepted = profiles.request(autonomous.decision().requested);
        autonomous.requestResult(accepted);
        if (!accepted) profiles.cancelPending();
    }
    writeAutonomousEvent(now, safety ? "safety_fallback" : "decision");
    if (!autonomous.running()) learning.returnToManual();
}

void advanceEvaluation(uint32_t now) {
    if (!performance.advance(now)) return;
    const uint32_t start = performance.windowStartMs();
    const auto context = now - start <= 1000 ? currentLearningContext(now) : waddleBrain::ContextKey{};
    publishEvaluation(now);
    learning.openWindow(start, context);
    queueShadowWindow(context);
}

bool writeObservation(const char* row, int length, size_t capacity) {
    return length > 0 && static_cast<size_t>(length) < capacity &&
        fwrite(row, 1, length, logFile) == static_cast<size_t>(length);
}

bool syncObservations() {
    const uint32_t before = micros();
    // Use checked versions of the same flush and sync performed by Arduino File::flush().
    const bool saved = fflush(logFile) == 0 && fsync(fileno(logFile)) == 0;
    performance.observeSdSync(micros() - before);
    return saved;
}

void refreshTelemetry(uint32_t now) {
    if (now - gpsSatellites.measuredAtMs > fixMaxAgeMs) gpsSatellites.valid = false;
    if (now - gpsHdop.measuredAtMs > fixMaxAgeMs) gpsHdop.valid = false;
    telemetry.observeHeap(now, ESP.getFreeHeap());
    telemetry.updateSnapshot(now, gpsSatellites, gpsHdop);
    lastTelemetryUpdate = now;
}

void closeTelemetryLog(uint32_t now, bool failed = false) {
    const bool closeFailed = telemetryFile && fclose(telemetryFile) != 0;
    telemetryFile = nullptr;
    if (failed || closeFailed) noteSdError(now);
}

void writeTelemetrySnapshot(uint32_t now, TelemetryEvent event = TelemetryEvent::Snapshot,
                            OperatingProfile previous = OperatingProfile::Count) {
    if (!telemetryFile) return;
    char row[576], session[9];
    memcpy(session, logPath + 1, sizeof(session) - 1);
    session[sizeof(session) - 1] = '\0';
    const size_t length = formatTelemetryRow(row, sizeof(row), session, now - sessionStart,
                                             telemetry.snapshot(), profiles.usage(now), event, previous);
    if (!length || fwrite(row, 1, length, telemetryFile) != length || fflush(telemetryFile) != 0) {
        closeTelemetryLog(now, true);
        return;
    }
    lastTelemetryWrite = now;
}

void serviceTelemetry(uint32_t now, OperatingProfile previous = OperatingProfile::Count) {
    const auto& config = profiles.configuration();
    const bool profileChanged = previous != OperatingProfile::Count;
    // Read metadata without consuming the location update used by route logging.
    const uint32_t age = gps.location.age();
    const auto gpsStatus = age <= fixMaxAgeMs ? GpsStatus::Fixed : hadGpsFix ? GpsStatus::Lost
        : receivedNmea && now - lastNmea <= fixMaxAgeMs ? GpsStatus::Searching : GpsStatus::NoData;
    telemetry.observeGps(now, gpsStatus, age);

    if (now - lastImuSample >= imuSampleMs) {
        lastImuSample = now;
        if (M5.Imu.isEnabled() && (M5.Imu.update() & m5::IMU_Class::sensor_mask_accel)) {
            const auto& data = M5.Imu.getImuData();
            telemetry.observeAcceleration(now, data.accel.x, data.accel.y, data.accel.z);
        }
    }
    if (profileChanged || now - lastBatteryRead >= 5000) {
        batteryPercent = M5Cardputer.Power.getBatteryLevel();
        const int millivolts = M5Cardputer.Power.getBatteryVoltage();
        telemetry.observeBattery(now, batteryPercent, millivolts);
        performance.observeBattery(batteryPercent, millivolts);
        lastBatteryRead = now;
    }
    const bool snapshotDue = recording && telemetryFile && now - lastTelemetryWrite >= config.telemetryLogMs;
    if (profileChanged || snapshotDue || now - lastTelemetryUpdate >= config.telemetryUpdateMs) refreshTelemetry(now);
    if (profileChanged && recording) writeTelemetrySnapshot(now, TelemetryEvent::ProfileTransition, previous);
    else if (snapshotDue) writeTelemetrySnapshot(now);
}

bool applyProfile(uint32_t now) {
    if (recording && scanStage == ScanStage::Idle && profiles.requested() != profiles.current()) {
        // Publish a due reliability result before committing a queued change.
        advanceEvaluation(now);
        serviceAutonomousFault(now);
        now = millis();
    }
    const auto previous = profiles.current();
    const bool automatic = autonomous.pending();
    if (automatic && !autonomous.validatePending(now, currentLearningContext(now), profiles.requested(),
                                                   availableProfiles())) {
        profiles.cancelPending();
        writeAutonomousEvent(now, "request_cancelled");
        return false;
    }
    if (!profiles.applyPending(now, scanStage == ScanStage::Idle)) return false;
    const auto context = currentLearningContext(now);
    if (!automatic && shadow.manualTransition(previous, profiles.current(), context))
        writeShadowEvent(now, waddleBrain::ShadowEvent::Followed);
    if (performance.cut(now, EvaluationEnd::ProfileChange, profiles.current())) publishEvaluation(now);
    learning.openWindow(performance.windowStartMs(), context);
    queueShadowWindow(context);
    if (automatic) {
        autonomous.transitionApplied(now, profiles.current(), performance.windowStartMs());
        if (autonomous.decision().outcome == waddleBrain::AutoOutcome::Applied) brain.autonomousTransition(now);
        shadowWindowPending = false;
        writeAutonomousEvent(now, "transition");
    } else {
        autonomous.noteActualTransition(now);
    }
    telemetry.setOperatingProfile(profiles.current());
    profileSaved = automatic || deviceSettings::saveProfile(profiles.current());
    serviceTelemetry(now, previous);
    return true;
}

uint32_t elapsedSurveySeconds(uint32_t now) {
    return (recording ? now - sessionStart : finishedElapsedMs) / 1000;
}

int speedTenths() {
    const auto& state = movement.state();
    return state.gpsValid ? int(state.speedMph * 10 + 0.5f) : -1;
}

bool writeSessionSummary() {
    char line[80];
    const auto millimeters = static_cast<unsigned long long>(llround(route.distanceMeters() * 1000));
    int length = snprintf(line, sizeof(line), "# route_distance_mm=%llu\n", millimeters);
    if (!writeObservation(line, length, sizeof(line))) return false;

    const auto& stats = movement.statistics();
    char average[16] = "n/a", maximum[16] = "n/a";
    if (stats.movingMs) snprintf(average, sizeof(average), "%.2f", stats.averageMovingMph());
    if (stats.hasSpeed) snprintf(maximum, sizeof(maximum), "%.2f", stats.maximumMph);
    length = snprintf(line, sizeof(line), "# movement_speed_mph=%s,%s\n", average, maximum);
    if (!writeObservation(line, length, sizeof(line))) return false;
    for (uint8_t i = 0; i < movementModeCount; ++i) {
        const auto distance = static_cast<unsigned long long>(llround(stats.distanceMeters[i] * 1000));
        length = snprintf(line, sizeof(line), "# movement_mode=%s,%lu,%llu\n",
                          movementModeName(static_cast<MovementMode>(i)),
                          static_cast<unsigned long>(stats.durationMs[i]), distance);
        if (!writeObservation(line, length, sizeof(line))) return false;
    }
    return true;
}

void finishSession(const char* message, bool saveDistance = true) {
    const uint32_t now = millis();
    bool interrupted = !saveDistance;
    if (recording) {
        finishedElapsedMs = now - sessionStart;
        refreshTelemetry(now);
        telemetry.endSession(now);
        profiles.endSession(now);
    }
    if (recording && logFile && saveDistance) {
        if (!writeSessionSummary() || !syncObservations()) {
            message = "SD write failed";
            noteSdError(now);
            interrupted = true;
        }
    }
    if (logFile && fclose(logFile) != 0 && !interrupted) {
        if (recording) noteSdError(now);
        message = "SD write failed";
        interrupted = true;
    }
    logFile = nullptr;
    if (recording) writeTelemetrySnapshot(now, TelemetryEvent::SessionEnd);
    closeTelemetryLog(now);
    if (recording) {
        if (interrupted) autonomous.signalRecordingFault();
        serviceAutonomousFault(now);
        if (autonomous.pending()) cancelAutonomous(now, waddleBrain::AutoReason::SessionEnded, "session_ended");
        if (!interrupted) advanceEvaluation(now);
        if (performance.cut(now, interrupted ? EvaluationEnd::Interrupted : EvaluationEnd::SessionEnd,
                            profiles.current())) publishEvaluation(now);
    }
    learning.endSession();
    shadow.endSession();
    shadowWindowPending = false;
    closeEvaluationLog(now);
    closeLearningLog(now);
    closeShadowLog(now);
    serviceAutonomousFault(now);
    closeAutonomousLog(now);
    if (learning.mode() == waddleBrain::LearningMode::Autonomous && autonomous.faulted()) {
        autonomous.leave(now, profiles.current(), waddleBrain::AutoReason::RecordingFault);
        learning.returnToManual();
    }
    if (recording && !interrupted && (scans || route.size())) brain.waddleCompleted(now);
    if (recording && brain.dirty() && !interrupted) saveBrainAfterWaddle = true;
    if (interrupted) saveBrainAfterWaddle = false;
    autonomous.endSession();
    recording = false;
    discardScan = scanStage != ScanStage::Idle;
    evaluationCycleRunning = false;
    surveyClock::checkpoint();
    signals.clear();
    status = message;
}

void storageError() {
    if (recording) noteSdError(millis());
    finishSession("SD write failed", false);
    SD.end();
    sdMounted = false;
    brain.failedMount(millis());
}

bool mountCard() {
    if (!sdMounted) sdMounted = SD.begin(sdCs, SPI, 4000000, sdMountPoint, 7);
    return sdMounted;
}

void restoreBrainAfterMount(uint32_t now) {
    using namespace waddleBrain;
    if (recording || brain.dirty() || brain.generation() || brain.status() != BrainStatus::NoCard) return;
    const auto before = learning.mode();
    if (brain.load(brainFiles, learning) && before == LearningMode::Autonomous)
        cancelAutonomous(now, AutoReason::ModeExit, "mode_exit");
}

bool serviceBrain(uint32_t now) {
    using namespace waddleBrain;
    if (scanStage != ScanStage::Idle || usbRecordings::busy()) return false;
    BrainCommand action = brainCommand;
    brainCommand = BrainCommand::None;
    if (action == BrainCommand::None && brain.confirmation() == BrainCommand::None && (saveBrainAfterWaddle ||
        brain.autosaveDue(now, recording && learnsFromEvaluation(learning.mode())))) action = BrainCommand::Save;
    if (action == BrainCommand::None) return false;
    if (action == BrainCommand::Save) saveBrainAfterWaddle = false;
    const auto modeBefore = learning.mode();
    const auto confirmation = brain.confirmation();
    const bool manualOnly = action == BrainCommand::Import || action == BrainCommand::Restore ||
                            action == BrainCommand::Reset || action == BrainCommand::Confirm;
    const bool mounted = recording && manualOnly ? sdMounted : mountCard();
    if (mounted) restoreBrainAfterMount(now);
    const bool done = brain.execute(action, recording, mounted, now, brainFiles, learning);
    if (done && action == BrainCommand::Confirm && confirmation != BrainCommand::None &&
        modeBefore == LearningMode::Autonomous) cancelAutonomous(now, AutoReason::ModeExit, "mode_exit");
    return screen == Screen::Brain && brainPage == brainManagementPage;
}

void startSession() {
    if (!radioReady && bleSurvey::state() == bleSurvey::State::Unavailable) {
        status = "Radios unavailable";
        return;
    }
    if (!mountCard()) {
        status = "SD mount failed";
        return;
    }
    restoreBrainAfterMount(millis());
    char path[sizeof(logPath)], telemetryPath[sizeof(logPath)], evaluationPath[sizeof(logPath)],
         learningPath[sizeof(logPath)], shadowPath[sizeof(logPath)], autonomousPath[sizeof(logPath)];
    bool available = false;
    for (int attempt = 0; attempt < 12; ++attempt) {
        snprintf(path, sizeof(path), "/R%07lX.CSV",
                 static_cast<unsigned long>(esp_random() & 0x0fffffff));
        memcpy(telemetryPath, path, sizeof(telemetryPath));
        memcpy(evaluationPath, path, sizeof(evaluationPath));
        memcpy(learningPath, path, sizeof(learningPath));
        memcpy(shadowPath, path, sizeof(shadowPath));
        memcpy(autonomousPath, path, sizeof(autonomousPath));
        telemetryPath[1] = 'T';
        evaluationPath[1] = 'E';
        learningPath[1] = 'L';
        shadowPath[1] = 'S';
        autonomousPath[1] = 'A';
        if (!SD.exists(path) && !SD.exists(telemetryPath) && !SD.exists(evaluationPath) &&
            !SD.exists(learningPath) && !SD.exists(shadowPath) && !SD.exists(autonomousPath)) {
            available = true;
            break;
        }
    }
    if (!available) {
        status = "No free filename";
        return;
    }
    logFile = openSessionFile(path);
    if (!logFile) {
        finishSession("SD create failed");
        SD.end();
        sdMounted = false;
        return;
    }
    static const char header[] = "elapsed_ms,latitude,longitude,network_id,channel,rssi_dbm,radio\n# route_track=1\n";
    if (!writeObservation(header, sizeof(header) - 1, sizeof(header)) || !syncObservations()) {
        storageError();
        return;
    }
    memcpy(logPath, path, strlen(path) + 1);
    esp_fill_random(sessionKey, sizeof(sessionKey));
    sessionStart = millis();
    telemetry.beginSession(sessionStart);
    profiles.beginSession(sessionStart);
    performance.beginSession(sessionStart, profiles.current());
    const auto context = currentLearningContext(sessionStart);
    brain.cancelConfirmation();
    learning.beginSession(sessionStart, context);
    shadow.beginSession(sessionStart);
    autonomous.beginSession(sessionStart, sessionStart - profiles.usage(sessionStart).activeMs);
    queueShadowWindow(context);
    learningLogFailed = false;
    shadowLogFailed = false;
    autonomousLogFailed = false;
    lastTelemetryWrite = sessionStart;
    telemetryFile = openSessionFile(telemetryPath);
    if (!telemetryFile || fputs(telemetryCsvHeader, telemetryFile) < 0) closeTelemetryLog(sessionStart, true);
    evaluationFile = openSessionFile(evaluationPath);
    if (!evaluationFile || fputs(evaluationCsvHeader, evaluationFile) < 0) closeEvaluationLog(sessionStart, true);
    finishedElapsedMs = 0;
    lastScanEnd = sessionStart - profiles.configuration().scanRestMs;
    wifiTotal = bluetoothTotal = scans = 0;
    route.reset();
    lastRouteFlush = sessionStart;
    status = "Survey armed";
    recording = true;
}

bool networkId(const uint8_t* address, uint8_t radio, char (&identifier)[17], uint64_t& key) {
    unsigned char digest[32];
    uint8_t input[7] = { radio };
    memcpy(input + 1, address, 6);
    const auto* sha = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (mbedtls_md_hmac(sha, sessionKey, sizeof(sessionKey), input, sizeof(input), digest) != 0) {
        return false;
    }
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < 8; ++i) {
        identifier[2 * i] = hex[digest[i] >> 4];
        identifier[2 * i + 1] = hex[digest[i] & 15];
    }
    identifier[16] = '\0';
    memcpy(&key, digest, sizeof(key));
    return true;
}

bool writeReading(const char* prefix, const char* id, const char* channel, int rssi, const char* radio) {
    char row[100];
    const int length = snprintf(row, sizeof(row), "%s%s,%s,%d,%s\n", prefix, id, channel, rssi, radio);
    return writeObservation(row, length, sizeof(row));
}

void logRoutePoint(uint32_t now) {
    if (!recording) return;
    if (!hasFix()) {
        route.loseFix();
        return;
    }
    if (route.size() && !gps.location.isUpdated()) return;
    const uint32_t age = gps.location.age();
    const uint32_t sinceStart = now - sessionStart;
    const uint32_t elapsed = sinceStart >= age ? sinceStart - age : 0;
    const double latitude = gps.location.lat(), longitude = gps.location.lng();
    const auto previousDistance = route.distanceMeters();
    if (!route.observe(elapsed, latitude, longitude, age)) return;
    movement.addDistance(route.distanceMeters() - previousDistance);
    // Odd milliseconds keep track points separate from radio samples at the same instant.
    const auto time = static_cast<unsigned long>(elapsed | 1u);
    char row[96];
    const bool broken = route.point(route.size() - 1).breakBefore;
    const int length = broken
        ? snprintf(row, sizeof(row), "# route_break_ms=%lu\n%lu,%.6f,%.6f,,,,\n", time, time, latitude, longitude)
        : snprintf(row, sizeof(row), "%lu,%.6f,%.6f,,,,\n", time, latitude, longitude);
    if (!writeObservation(row, length, sizeof(row))) {
        storageError();
        return;
    }
    if (route.size() == 1 || broken || now - lastRouteFlush >= observationRouteFlushMs) {
        if (!syncObservations()) {
            storageError();
            return;
        }
        lastRouteFlush = now;
    }
    if (ferror(logFile)) {
        storageError();
        return;
    }
}

void beginRadioSample(uint32_t now) {
    scanStart = now;
    scanStartHasFix = hasFix() && route.locationAvailable();
    if (scanStartHasFix) {
        scanLatitude = gps.location.lat();
        scanLongitude = gps.location.lng();
    }
    scanSaved = false;
    roundPlace = {};
    *scanPrefix = '\0';
}

bool preparePrefix(uint32_t now) {
    if (*scanPrefix) return true;
    const uint32_t elapsed = (scanStart - sessionStart + (now - scanStart) / 2) & ~1u;
    const bool fixNow = hasFix() && route.locationAvailable();
    int length;
    if (scanStartHasFix || fixNow) {
        double latitude = scanStartHasFix ? scanLatitude : gps.location.lat();
        double longitude = scanStartHasFix ? scanLongitude : gps.location.lng();
        if (scanStartHasFix && fixNow) {
            latitude = (latitude + gps.location.lat()) / 2;
            double delta = gps.location.lng() - longitude;
            if (delta > 180) delta -= 360;
            if (delta < -180) delta += 360;
            longitude += delta / 2;
            if (longitude > 180) longitude -= 360;
            if (longitude < -180) longitude += 360;
        }
        length = snprintf(scanPrefix, sizeof(scanPrefix), "%lu,%.6f,%.6f,",
                          static_cast<unsigned long>(elapsed), latitude, longitude);
        roundPlace.set(latitude, longitude);
        longitudeScale = cos(latitude * 0.017453292519943295);
    } else length = snprintf(scanPrefix, sizeof(scanPrefix), "%lu,,,", static_cast<unsigned long>(elapsed));
    return length > 0 && static_cast<size_t>(length) < sizeof(scanPrefix);
}

void noteDropped(uint32_t now, uint32_t count) {
    telemetry.noteDropped(now, count);
    performance.observeRecords(0, count);
}

void saveDetections(unsigned logged, unsigned unique, uint32_t& total, uint32_t now) {
    if (!logged) return;
    if (!syncObservations()) {
        performance.observeRecords(0, 0, logged);
        storageError();
        return;
    }
    performance.observeRecords(logged, 0);
    if (!scanSaved) ++scans;
    scanSaved = true;
    roundSaved = true;
    const bool first = wifiTotal == 0 && bluetoothTotal == 0;
    total += unique;
    telemetry.observeDiscoveries(now, unique);
    surveyClock::markDetections(unique, first);
    status = roundPlace.valid() ? "Mapped scan saved" : "Saved without GPS";
}

void logWifi(int count, uint32_t now) {
    const uint32_t workStart = micros();
    roundMeasured = true;
    unsigned logged = 0, unique = 0;
    // Arduino ESP32's result accessors in this core take an 8-bit index.
    constexpr int maxIndexedResults = UINT8_MAX + 1;
    if (count > maxIndexedResults) noteDropped(now, count - maxIndexedResults);
    RadioScanStats stats;
    for (int i = 0; i < count && i < maxIndexedResults; ++i) {
        const auto index = static_cast<uint8_t>(i);
        const auto observation = passiveWifi::observation(index);
        const uint8_t* address = observation.address;
        char id[17];
        uint64_t key;
        const int channel = observation.channel;
        const int rssi = observation.rssi;
        if (!address || channel < 1 || channel > 14 || rssi < -127 || rssi > 0) continue;
        stats.add(rssi);
        if (!networkId(address, 1, id, key)) {
            noteDropped(now, 1);
            continue;
        }
        char channelText[3];
        snprintf(channelText, sizeof(channelText), "%d", channel);
        if (!preparePrefix(now)) {
            performance.observeRecords(0, 0, logged);
            storageError();
            return;
        }
        roundSawSignal = true;
        const auto novelty = signals.observe(key, roundPlace, longitudeScale);
        if (novelty == SignalHistory::Full) {
            indexFull = true;
            noteDropped(now, 1);
        }
        if (novelty == SignalHistory::Duplicate || novelty == SignalHistory::Full) continue;
        if (!writeReading(scanPrefix, id, channelText, rssi, "wifi")) {
            noteDropped(now, 1);
            performance.observeRecords(0, 0, logged);
            storageError();
            return;
        }
        ++logged;
        if (novelty == SignalHistory::FirstSeen) ++unique;
    }
    telemetry.observeRadioScan(now, RadioSource::Wifi, stats);
    performance.observeResultWork(micros() - workStart);
    saveDetections(logged, unique, wifiTotal, now);
}

void logBluetooth(uint32_t now) {
    const uint32_t workStart = micros();
    roundMeasured = true;
    unsigned logged = 0, unique = 0;
    const size_t count = bleSurvey::count();
    noteDropped(now, bleSurvey::overflowCount());
    RadioScanStats stats;
    for (size_t i = 0; i < count; ++i) {
        const auto& result = bleSurvey::observation(i);
        char id[17];
        uint64_t key;
        stats.add(result.rssi);
        if (!networkId(result.address, 2, id, key)) {
            noteDropped(now, 1);
            continue;
        }
        if (!preparePrefix(now)) {
            performance.observeRecords(0, 0, logged);
            storageError();
            return;
        }
        roundSawSignal = true;
        const auto novelty = signals.observe(key, roundPlace, longitudeScale);
        if (novelty == SignalHistory::Full) {
            indexFull = true;
            noteDropped(now, 1);
        }
        if (novelty == SignalHistory::Duplicate || novelty == SignalHistory::Full) continue;
        if (!writeReading(scanPrefix, id, "", result.rssi, "ble")) {
            noteDropped(now, 1);
            performance.observeRecords(0, 0, logged);
            storageError();
            return;
        }
        ++logged;
        if (novelty == SignalHistory::FirstSeen) ++unique;
    }
    telemetry.observeRadioScan(now, RadioSource::Ble, stats);
    performance.observeResultWork(micros() - workStart);
    saveDetections(logged, unique, bluetoothTotal, now);
}

void finishRound(uint32_t now) {
    if (recording && !discardScan) {
        telemetry.endScanCycle(now);
        if (evaluationCycleRunning) performance.observeScanCycle(millis() - evaluationCycleStart);
        if (indexFull) status = "Signal index full";
        else if (roundSawSignal && !roundSaved) status = "Signals already seen";
        else if (roundMeasured && !roundSaved && !roundSawSignal) status = "No signals nearby";
    }
    scanStage = ScanStage::Idle;
    evaluationCycleRunning = false;
    lastScanEnd = now;
}

void beginScanCycle(uint32_t now) {
    telemetry.beginScanCycle(now);
    if (!evaluationCycleRunning) {
        evaluationCycleStart = now;
        evaluationCycleRunning = true;
    }
}

void startBluetooth(uint32_t now) {
    if (recording && !discardScan && bleSurvey::start()) {
        beginScanCycle(now);
        beginRadioSample(now);
        bluetoothStart = now;
        scanStage = ScanStage::Bluetooth;
        status = "Listening for BLE";
    } else finishRound(now);
}

void serviceScan(uint32_t now) {
    if (scanStage == ScanStage::Bluetooth) {
        const auto scan = bleSurvey::state();
        if (scan == bleSurvey::State::Scanning) {
            if (now - bluetoothStart < bluetoothTimeoutMs) return;
            bleSurvey::disable();
        }
        if (recording && !discardScan) {
            if (scan == bleSurvey::State::Complete) logBluetooth(now);
            else {
                performance.observeScanFailure();
                status = roundSaved ? "Wi-Fi saved" : "BLE scan retry";
            }
        }
        finishRound(now);
        return;
    }
    if (scanStage == ScanStage::Wifi) {
        const int count = passiveWifi::pollScan();
        if (count == passiveWifi::scanRunning) return;
        if (recording && !discardScan) {
            if (count >= 0) logWifi(count, now);
            else {
                performance.observeScanFailure();
                status = "Wi-Fi scan retry";
            }
        }
        passiveWifi::clearScan(count < 0);
        startBluetooth(now);
        return;
    }
    if (!recording || now - lastScanEnd < profiles.configuration().scanRestMs) return;
    discardScan = false;
    roundMeasured = roundSaved = roundSawSignal = indexFull = false;
    beginRadioSample(now);
    if (radioReady && passiveWifi::startScan()) {
        beginScanCycle(now);
        scanStage = ScanStage::Wifi;
        status = "Listening for Wi-Fi";
    } else {
        if (radioReady) performance.observeScanFailure();
        status = "Wi-Fi scan retry";
        startBluetooth(now);
    }
}

void beginGps() {
    Serial1.setRxBufferSize(4096);
    Serial1.begin(gpsBaud, SERIAL_8N1, gpsRx, gpsTx);
}

void startCharging() {
    if (usbRecordings::busy()) {
        settingsMessage = "Finish USB import first";
        return;
    }
    if (recording) finishSession(scans || route.size() ? "Saved to microSD" : "No scans saved");
    if (scanStage == ScanStage::Wifi) passiveWifi::clearScan(true);
    scanStage = ScanStage::Idle;
    bleSurvey::end();
    passiveWifi::end();
    radioReady = false;
    Serial1.end();
    gps = TinyGPSPlus{};
    nmeaFields = NmeaSurveyFields{};
    gpsSatellites.valid = gpsHdop.valid = false;
    movement.suspendGps(millis());
    receivedNmea = false;
    hadGpsFix = false;
    normalBrightness = M5Cardputer.Display.getBrightness();
    M5Cardputer.Display.setBrightness(min(normalBrightness, uint8_t(18)));
    charge = ChargeMonitor{};
    lastChargeRead = millis() - chargeSampleMs;
    screen = Screen::Charging;
}

void stopCharging(bool unplugged) {
    M5Cardputer.Display.setBrightness(normalBrightness);
    beginGps();
    radioReady = passiveWifi::begin();
    bleSurvey::begin();
    screen = Screen::Settings;
    settingsMessage = unplugged ? "Power removed" : "";
}

uint32_t readKeys() {
    auto& keyboard = M5Cardputer.Keyboard;
    uint32_t result = keyboard.isPressed() ? Any : 0;
    for (const auto& point : keyboard.keyList()) {
        if (point.x < 0 || point.y < 0) continue;
        switch (keyboard.getKeyValue(point).value_first) {
            case 0x1b: case '`': result |= Escape; break;
            case ';': result |= Up; break;
            case '.': result |= Down; break;
            case ',': result |= Left; break;
            case '/': result |= Right; break;
            case KEY_ENTER: result |= Enter; break;
            case 'r': result |= Record; break;
            case 'm': result |= MapKey; break;
            case 'i': result |= BrainKey; break;
            case 'p': result |= ProfileKey; break;
            case 'l': result |= LearningKey; break;
            case 's': result |= SaveBrainKey; break;
            case 'e': result |= ExportBrainKey; break;
            case 'u': result |= ImportBrainKey; break;
            case 'b': result |= RestoreBrainKey; break;
            case 'x': result |= ResetBrainKey; break;
        }
    }
    const uint32_t pressed = result & ~keysDown;
    keysDown = result;
    return pressed;
}

uint64_t nameKeyMask(int x, int y) {
    // The Cardputer keyboard exposes four rows of fourteen physical positions.
    return x >= 0 && x < 14 && y >= 0 && y < 4 ? uint64_t{1} << (y * 14 + x) : 0;
}

bool handleDuckNameKeys(uint32_t pressed) {
    if (pressed & Escape) {
        settingsMessage = "";
        screen = Screen::Settings;
        return true;
    }
    if (pressed & Enter) {
        const char* first = duckNameDraft;
        while (*first == ' ') ++first;
        const char* last = first + strlen(first);
        while (last > first && last[-1] == ' ') --last;
        char name[deviceSettings::duckNameCapacity]{};
        memcpy(name, first, last - first);
        if (strcmp(duckName, name) != 0 && !deviceSettings::saveDuckName(name)) {
            settingsMessage = "Could not save name. Try again.";
            return true;
        }
        strcpy(duckName, name);
        settingsMessage = *name ? "Duck name saved" : "Duck name reset";
        screen = Screen::Settings;
        return true;
    }

    auto& keyboard = M5Cardputer.Keyboard;
    const auto& modifiers = keyboard.keysState();
    uint64_t current = 0;
    size_t length = strlen(duckNameDraft);
    bool redraw = false;
    for (const auto& point : keyboard.keyList()) {
        const uint64_t key = nameKeyMask(point.x, point.y);
        if (!key) continue;
        current |= key;
        if (heldNameKeys & key) continue;
        const auto value = keyboard.getKeyValue(point);
        if (value.value_first == KEY_BACKSPACE) {
            if (length) duckNameDraft[--length] = '\0';
        } else {
            const char character = modifiers.shift || keyboard.capslocked() ? value.value_second : value.value_first;
            if (modifiers.ctrl || modifiers.alt || !deviceSettings::duckNameCharacter(character)) continue;
            if (length + 1 == sizeof(duckNameDraft)) {
                settingsMessage = "Name is full (14 characters)";
                redraw = true;
                continue;
            }
            duckNameDraft[length++] = character;
            duckNameDraft[length] = '\0';
        }
        settingsMessage = "";
        redraw = true;
    }
    heldNameKeys = current;
    return redraw;
}

bool handleKeys(uint32_t pressed) {
    if (screen == Screen::DuckName) return handleDuckNameKeys(pressed);
    if (!pressed) return false;
    if (screen == Screen::Charging) {
        if (pressed & (Any | Escape)) {
            stopCharging(false);
            return true;
        }
        return false;
    }
    if (pressed & ProfileKey) {
        if (learning.mode() == waddleBrain::LearningMode::Autonomous) {
            const auto now = millis();
            if (recording) advanceEvaluation(now);
            cancelAutonomous(now, waddleBrain::AutoReason::ManualOverride, "manual_override");
            learning.returnToManual();
        }
        profiles.requestNext();
        return true;
    }
    if (pressed & LearningKey) {
        const auto now = millis();
        if (recording) advanceEvaluation(now);
        if (learning.mode() == waddleBrain::LearningMode::Shadow && shadow.leaveShadowMode())
            writeShadowEvent(now, waddleBrain::ShadowEvent::ModeExit);
        if (learning.mode() == waddleBrain::LearningMode::Autonomous)
            cancelAutonomous(now, waddleBrain::AutoReason::ModeExit, "mode_exit");
        learning.toggle();
        if (learning.mode() == waddleBrain::LearningMode::Autonomous) autonomous.enable();
        shadowWindowPending = false;
        return true;
    }
    if (pressed & BrainKey) {
        if (screen == Screen::Brain) {
            brain.cancelConfirmation();
            brainCommand = waddleBrain::BrainCommand::None;
            screen = brainBack;
        }
        else {
            brainBack = screen;
            screen = Screen::Brain;
        }
        return true;
    }
    if (screen == Screen::Brain) {
        if (brainPage == brainManagementPage) {
            using waddleBrain::BrainCommand;
            BrainCommand action = BrainCommand::None;
            if (pressed & SaveBrainKey) action = BrainCommand::Save;
            else if (pressed & ExportBrainKey) action = BrainCommand::Export;
            else if (pressed & ImportBrainKey) action = BrainCommand::Import;
            else if (pressed & RestoreBrainKey) action = BrainCommand::Restore;
            else if (pressed & ResetBrainKey) action = BrainCommand::Reset;
            else if ((pressed & Enter) && brain.confirmation() != BrainCommand::None)
                action = BrainCommand::Confirm;
            else if ((pressed & Escape) && (brainCommand != BrainCommand::None || brain.confirmation() != BrainCommand::None)) {
                brain.cancelConfirmation();
                brainCommand = BrainCommand::None;
                return true;
            }
            if (action != BrainCommand::None) {
                brainCommand = action;
                return true;
            }
        }
        if (pressed & Escape) {
            screen = brainBack;
            return true;
        }
        if (pressed & (Left | Right | Up | Down)) {
            brain.cancelConfirmation();
            brainCommand = waddleBrain::BrainCommand::None;
            const int direction = pressed & (Left | Up) ? -1 : 1;
            brainPage = (brainPage + brainPageCount + direction) % brainPageCount;
            return true;
        }
    }
    if (pressed & Escape) {
        if (screen == Screen::Settings) screen = settingsBack;
        else {
            settingsBack = screen;
            screen = Screen::Settings;
        }
        settingsMessage = "";
        return true;
    }
    if (screen == Screen::Dashboard || screen == Screen::Map || screen == Screen::Brain) {
        if ((pressed & MapKey) && screen != Screen::Brain) {
            screen = screen == Screen::Map ? Screen::Dashboard : Screen::Map;
            return true;
        }
        if (!(pressed & Record)) return false;
        if (recording) finishSession(scans || route.size() ? "Saved to microSD" : "No scans saved");
        else {
            usbRecordings::reset();
            startSession();
        }
        return true;
    }
    if (pressed & (Up | Down)) {
        const int direction = pressed & Up ? -1 : 1;
        selectedSetting = (selectedSetting + deviceSettings::rowCount + direction) % deviceSettings::rowCount;
        settingsMessage = "";
        return true;
    }
    switch (deviceSettings::rows[selectedSetting].setting) {
        case deviceSettings::Setting::Charging:
            if (!(pressed & Enter)) return false;
            startCharging();
            return true;
        case deviceSettings::Setting::Theme: {
            if (!(pressed & (Left | Right | Enter))) return false;
            const int direction = pressed & Left ? -1 : 1;
            const int count = dashboardThemeCount();
            theme = (theme + count + direction) % count;
            setDashboardTheme(theme);
            settingsMessage = deviceSettings::saveTheme(theme) ? "" : "Theme kept for this boot";
            return true;
        }
        case deviceSettings::Setting::DuckName:
            if (!(pressed & Enter)) return false;
            strcpy(duckNameDraft, duckName);
            heldNameKeys = 0;
            for (const auto& point : M5Cardputer.Keyboard.keyList())
                heldNameKeys |= nameKeyMask(point.x, point.y);
            settingsMessage = "";
            screen = Screen::DuckName;
            return true;
    }
    return false;
}

void draw() {
    const uint32_t now = millis();
    if (screen == Screen::Charging) {
        drawCharging(charge.status(), now);
        return;
    }
    if (screen == Screen::Map) {
        displayedElapsedSeconds = elapsedSurveySeconds(now);
        displayedRecording = recording;
        displayedSpeedTenths = speedTenths();
        drawRouteMap(route, recording, displayedElapsedSeconds, displayedSpeedTenths);
        displayedRouteRevision = route.revision();
        return;
    }
    if (screen == Screen::Brain) {
        const auto context = recording ? currentLearningContext(now) : waddleBrain::ContextKey{};
        drawBrain(telemetry.snapshot(), brainPage, surveyClock::foodPoints(), profiles, now, profileSaved,
                  performance, learning, context, shadow, autonomous, brain);
        return;
    }
    const bool fix = hasFix();
    if (screen == Screen::DuckName) {
        drawDuckName(duckNameDraft, settingsMessage);
        return;
    }
    if (screen == Screen::Settings) {
        drawSettings(selectedSetting, batteryPercent, recording, settingsMessage, duckName);
        return;
    }
    const auto ble = bleSurvey::state();
    const bool bleReady = ble != bleSurvey::State::Unavailable && ble != bleSurvey::State::Configuring;
    const int satellites = gpsSatellites.valid && now - gpsSatellites.measuredAtMs <= fixMaxAgeMs
        ? int(gpsSatellites.value) : -1;
    drawDashboard({ now, wifiTotal, bluetoothTotal, scans, batteryPercent, satellites, bleReady, recording, fix, hadGpsFix && !fix,
                    receivedNmea && now - lastNmea <= fixMaxAgeMs, sdMounted, surveyClock::foodPoints(), surveyClock::foodProgress(),
                    logPath[0] ? logPath + 1 : "", usbRecordings::busy() ? "USB import" : status,
                    duckName, movement.state().mode });
}
}  // namespace

void setup() {
    auto config = M5.config();
    M5Cardputer.begin(config, true);
    beginDashboard();
    theme = deviceSettings::loadTheme();
    deviceSettings::loadDuckName(duckName);
    if (theme >= dashboardThemeCount()) theme = 0;
    setDashboardTheme(theme);
    usbRecordings::begin();
    pinMode(loraCs, OUTPUT);
    digitalWrite(loraCs, HIGH);
    SPI.begin(sdClock, sdMiso, sdMosi, sdCs);
    if (mountCard()) brain.load(brainFiles, learning);
    else brain.failedMount(millis());
    status = waddleBrain::brainStatusText(brain.status());
    beginGps();
    surveyClock::begin();
    profiles.restore(deviceSettings::loadProfile(), millis());
    telemetry.setOperatingProfile(profiles.current());
    radioReady = passiveWifi::begin();
    bleSurvey::begin();
    lastBatteryRead = millis() - 5000;
    lastTelemetryUpdate = millis() - profiles.configuration().telemetryUpdateMs;
    serviceTelemetry(millis());
    draw();
}

void loop() {
    if (recording) performance.observeLoop(millis(), Serial1.available() > 0);
    M5Cardputer.update();
    bool redraw = handleKeys(readKeys());
    if (screen == Screen::Charging) {
        const uint32_t now = millis();
        if (now - lastChargeRead >= chargeSampleMs) {
            lastChargeRead = now;
            const int vbus = M5Cardputer.Power.getVBUSVoltage();
            const bool usbPower = vbus >= 0 ? vbus >= 4000 : Serial.isPlugged();
            charge.sample(now, M5Cardputer.Power.getBatteryVoltage(), usbPower);
            if (charge.status().unplugged) {
                stopCharging(true);
                redraw = true;
            }
        }
    }
    if (screen != Screen::Charging) {
        const uint32_t checksumsPassed = gps.passedChecksum();
        const uint32_t checksumsFailed = gps.failedChecksum();
        while (Serial1.available()) {
            const auto character = static_cast<char>(Serial1.read());
            nmeaFields.feed(character);
            if (gps.encode(character)) {
                receivedNmea = true;
                lastNmea = millis();
                if (gps.speed.isUpdated()) {
                    const auto mph = gps.speed.mph();
                    if (nmeaFields.speedValid() && gps.speed.age() <= fixMaxAgeMs && hasFix()) {
                        movement.observeSpeed(lastNmea, mph);
                    }
                }
                if (gps.satellites.isUpdated()) {
                    const auto value = gps.satellites.value();
                    gpsSatellites.valid = nmeaFields.satellitesValid() && value <= 99;
                    if (gpsSatellites.valid) gpsSatellites.set(value, lastNmea);
                }
                if (gps.hdop.isUpdated()) {
                    const float value = gps.hdop.hdop();
                    gpsHdop.valid = nmeaFields.hdopValid() && value > 0;
                    if (gpsHdop.valid) gpsHdop.set(value, lastNmea);
                }
            }
        }
        movement.update(millis());
        if (hasFix()) hadGpsFix = true;
        surveyClock::sync(gps);
        if (recording) {
            const uint32_t now = millis();
            advanceEvaluation(now);
            performance.observeGps(now, gps.location.age(), receivedNmea ? now - lastNmea : UINT32_MAX,
                                   gps.passedChecksum() - checksumsPassed, gps.failedChecksum() - checksumsFailed);
            if (performance.contextDue(now)) {
                performance.observeContext(now, movement.state(), telemetry.snapshot(), ESP.getFreeHeap());
                if (waddleBrain::learnsFromEvaluation(learning.mode())) {
                    const auto context = currentLearningContext(now);
                    learning.observeContext(context);
                    if (shadow.observeContext(context)) writeShadowEvent(now, waddleBrain::ShadowEvent::ContextStale);
                }
            }
        }
        logRoutePoint(millis());
        if (recording && learning.mode() == waddleBrain::LearningMode::Autonomous &&
            !radioReady && bleSurvey::state() == bleSurvey::State::Unavailable)
            autonomous.signalRecordingFault();
        serviceAutonomousFault(millis());
        issueAutonomousDecision(millis());
        const bool profileChanged = applyProfile(millis());
        redraw |= profileChanged;
        issueShadowDecision(millis());
        if (!profileChanged) {
            serviceScan(millis());
            serviceTelemetry(millis());
        }
    }
    usbRecordings::poll(recording, mountCard);
    redraw |= serviceBrain(millis());
    const uint32_t now = millis();
    const auto& config = profiles.configuration();
    if (now - lastClockUpdate >= config.foodClockMs) {
        lastClockUpdate = now;
        surveyClock::update();
    }
    const bool due = screen == Screen::Brain ? now - lastDraw >= config.telemetryUpdateMs : screen == Screen::Map
        ? (displayedRouteRevision != route.revision() || displayedRecording != recording ||
           displayedElapsedSeconds != elapsedSurveySeconds(now) ||
           displayedSpeedTenths != speedTenths()) && now - lastDraw >= config.mapDisplayMs
        : now - lastDraw >= (screen == Screen::Charging ? 500 : recording ? config.dashboardMs : config.idleDisplayMs);
    if (redraw || due) {
        lastDraw = now;
        draw();
    }
    delay(screen == Screen::Charging ? 25 : config.loopDelayMs);
}
