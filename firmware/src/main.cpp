#include <M5Cardputer.h>
#include <SD.h>
#include <SPI.h>
#include <TinyGPSPlus.h>
#include <esp_system.h>
#include <mbedtls/md.h>
#include <stdio.h>
#include <time.h>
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
#include "SignalOverflow.h"
#include "UsbRecordings.h"
#include "WaddleLifeStore.h"
#include "WaddleMood.h"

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
enum class Screen { Dashboard, Map, Settings, Charging, Brain, DuckName, DuckProfile };
enum Key : uint32_t {
    Escape = 1 << 0, Up = 1 << 1, Down = 1 << 2, Left = 1 << 3,
    Right = 1 << 4, Enter = 1 << 5, Record = 1 << 6, Any = 1 << 7, MapKey = 1 << 8,
    BrainKey = 1 << 9, ProfileKey = 1 << 10, LearningKey = 1 << 11,
    SaveBrainKey = 1 << 12, ExportBrainKey = 1 << 13, ImportBrainKey = 1 << 14,
    RestoreBrainKey = 1 << 15, ResetBrainKey = 1 << 16
};

void drainGpsInput();

class SignalIndexFile : public SignalOverflow::Device {
public:
    bool read(uint16_t block, void* data) override { return access(block, data, nullptr); }
    bool write(uint16_t block, const void* data) override { return access(block, nullptr, data); }

    static void discardStale() { remove(path()); }

    void close() {
        if (!file) return;
        fclose(file);
        file = nullptr;
        discardStale();
    }

private:
    FILE* file = nullptr;
    static const char* path() { return "/sd/WWIDX.TMP"; }

    bool access(uint16_t block, void* output, const void* input) {
        if (!file) {
            file = fopen(path(), "w+b");
            if (!file) return false;
            if (setvbuf(file, nullptr, _IONBF, 0) != 0) return false;
        }
        const long offset = long(block - 1u) * SignalOverflow::blockBytes;
        // VFS may return short reads/writes. Never interpret them as a missing identifier.
        bool ok = fseek(file, offset, SEEK_SET) == 0;
        if (ok) ok = output ? fread(output, SignalOverflow::blockBytes, 1, file) == 1 :
                             fwrite(input, SignalOverflow::blockBytes, 1, file) == 1;
        if (Serial1.available()) drainGpsInput();
        return ok;
    }
};

TinyGPSPlus gps;
NmeaSurveyFields nmeaFields;
Measurement<uint32_t> gpsSatellites;
Measurement<float> gpsHdop;
EnvironmentalTelemetry telemetry(fixMaxAgeMs);
waddleBrain::EnvironmentalPerception perception;
PerformanceEvaluator performance;
waddleBrain::LiveLearning learning;
waddleBrain::ShadowAdvisor shadow;
waddleBrain::AutonomousController autonomous;
waddleBrain::BrainStorage brain;
waddleBrain::CardBrainFiles brainFiles(sdMountPoint);
waddleBrain::CardBrainFiles lifeFiles(sdMountPoint);
waddleLife::Life duckLife;
waddleLife::WaddleMood duckMood;
uint32_t lifeToken = 0, lastLifeTick = 0, lastLifeSave = 0, shownBadges = 0, warnedAt = 0, pressureAt = 0;
bool duckWarned = false, recentPressure = false, lastContextKnown = false;
uint8_t pressureWindows = 0;
waddleBrain::ContextKey moodContext, establishedContext;
OperatingProfile establishedProfile = OperatingProfile::Count;
int duckProfilePage = 0, profileSelection = 0;
bool resetLifePending = false;
waddleBrain::BrainCommand brainCommand = waddleBrain::BrainCommand::None;
bool saveBrainAfterWaddle = false;
waddleBrain::ContextSnapshot shadowStartSnapshot, pendingActionSnapshot;
uint32_t lastContextBatteryRead = 0;
uint32_t gpsPassCount = 0, gpsFailCount = 0;
devicePower::GpsService gpsService;
bool shadowWindowPending = false;
OperatingProfiles profiles;
bool profileSaved = true, applyingProfile = false;
bool reportedRadiosUnavailable = false;
auto& movement = telemetry.movement();
RouteTrack route;
SignalHistory signals;
SignalIndexFile indexFile;
SignalOverflow extendedIndex(indexFile);
devicePower::Controller power;
bool companionRadiosOff = false;
uint8_t idleBrightness = 0;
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
bool atlasUtcSaved = false;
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
int batteryPercent = -1, batteryMillivolts = -1;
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
bool indexLimited = false;
SignalHistory::Place roundPlace;
double longitudeScale = 1;

bool hasFix() {
    return gpsService.trusted() && gps.location.isValid() && gps.location.age() <= fixMaxAgeMs;
}

waddleBrain::ContextKey currentLearningContext(uint32_t now) {
    return perception.snapshot(now).key();
}

FILE* openSessionFile(const char* path) {
    char fullPath[sizeof(sdMountPoint) + sizeof(logPath) - 1];
    snprintf(fullPath, sizeof(fullPath), "%s%s", sdMountPoint, path);
    return fopen(fullPath, "w");
}

void noteSdError(uint32_t now, bool stopping = false) {
    using namespace waddleBrain;
    telemetry.noteSdWriteError(now);
    performance.observeSdError();
    const auto action = stopping ? FailureSafety::StopRecording :
        autonomous.running() ? FailureSafety::SuspendAutonomy : FailureSafety::None;
    performance.recordFailure(observeFailure(FailureType::StorageIo, now, 0, applyingProfile), action);
    autonomous.signalRecordingFault();
    if (recording) {
        duckWarned = true;
        warnedAt = now;
        duckMood.react(now, waddleLife::Mood::Worried);
    }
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
    const size_t length = formatEvaluationRow(row, sizeof(row), session, sessionStart, performance.record(), waddleBrain::learningDecisionName(learning.intakeStatus()));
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
    char row[1024], session[9];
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
    char row[1024], session[9];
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

void publishEvaluation(uint32_t now) {
    using namespace waddleBrain;
    const auto& evaluation = performance.record();
    if (autonomous.observeFailure(evaluation)) performance.markPublishedSafety(FailureSafety::StopAndCooldown);
    const bool hasLearningEvent = learning.process(evaluation);
    if (hasLearningEvent) brain.markDirty(now);
    const bool terminal = evaluation.attributedTerminal() && !evaluation.raw.sdErrors && !evaluation.raw.unconfirmed;
    const bool accepted = hasLearningEvent && (learning.event().decision == LearningDecision::Accepted ||
        learning.event().decision == LearningDecision::Negative);
    duckLife.learn(evaluation.sessionToken, evaluation.sequence, accepted, terminal, learning.mode() == LearningMode::Autonomous);
    if (terminal) {
        duckWarned = true;
        warnedAt = now;
        duckMood.react(now, waddleLife::Mood::Worried);
    } else if (evaluation.fullWindow) {
        const bool strain = evaluation.raw.longestPollGapMs >= 600 ||
            evaluation.raw.dropped || evaluation.raw.unconfirmed || evaluation.raw.sdErrors;
        if (!strain) pressureWindows = 0;
        else if (pressureWindows < 2) ++pressureWindows;
        const bool pressure = pressureWindows >= 2 || evaluation.raw.stallMs >= 2500;
        if (recentPressure && !pressure && accepted && now - pressureAt <= 125000)
            duckMood.react(now, waddleLife::Mood::Relieved);
        recentPressure = pressure;
        pressureAt = now;
    }
    if (evaluation.fullWindow && evaluation.reliability == ReliabilityConstraint::Failed && autonomous.running()) {
        autonomous.signalRecordingFault();
        performance.markPublishedSafety(FailureSafety::SuspendAutonomy);
    }
    const bool environmentChanged = evaluation.context.changes != 0 ||
        (evaluation.fullWindow && !evaluation.context.stable());
    const bool hasShadowEvent = shadow.closeWindow(evaluation.startMs, evaluation.sequence, environmentChanged);
    writeEvaluation(now);
    if (hasLearningEvent) writeLearningEvent(now);
    if (hasShadowEvent) writeShadowEvent(now, waddleBrain::ShadowEvent::EvaluationClosed);
    if (autonomous.linkEvaluation(evaluation.startMs, evaluation.sequence)) writeAutonomousEvent(now, "evaluation");
}

void observeDuckDecision(const waddleBrain::ShadowDecision& decision, bool automatic, uint32_t now) {
    using namespace waddleBrain;
    const bool exploring = decision.recommendation.reason == RecommendationReason::Exploration;
    const bool established = decision.context.valid() && decision.recommendation.strength == EvidenceStrength::Established &&
        decision.recommendation.reason == RecommendationReason::Exploitation;
    duckLife.decision(lifeToken, decision.id, automatic, exploring, established);
    if (established) {
        if (establishedProfile != decision.recommendation.profile || establishedContext.index != decision.context.index)
            duckMood.react(now, waddleLife::Mood::Confident);
        establishedProfile = decision.recommendation.profile;
        establishedContext = decision.context;
    } else {
        establishedProfile = OperatingProfile::Count;
        if (exploring) duckMood.react(now, waddleLife::Mood::Curious);
    }
}

void queueShadowWindow(const waddleBrain::ContextSnapshot& snapshot) {
    shadowStartSnapshot = snapshot;
    shadowWindowPending = learning.mode() == waddleBrain::LearningMode::Shadow ||
                          learning.mode() == waddleBrain::LearningMode::Autonomous;
}

void issueShadowDecision(uint32_t now) {
    if (!shadowWindowPending || learning.mode() != waddleBrain::LearningMode::Shadow) return;
    shadowWindowPending = false;
    const auto start = performance.windowStartMs();
    if (recording && now - start <= 1000 &&
        shadow.openWindow(start, now, shadowStartSnapshot.key(), profiles.current(), learning)) {
        if (!shadow.eventDecision().recommendation.isFallback()) brain.markDirty(now);
        observeDuckDecision(shadow.eventDecision(), false, now);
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
    const auto decisionSnapshot = safety ? perception.snapshot(now) : shadowStartSnapshot;
    const auto context = decisionSnapshot.key();
    const auto proposal = waddleBrain::makeProfileRecommendation(start, now, context, profiles.current(), learning, eligible);
    if (!proposal.recommendation.isFallback()) brain.markDirty(now);
    if (!autonomous.consider(proposal, now, available, profiles.requested() != profiles.current(), safety)) return;
    if (!safety) observeDuckDecision(autonomous.decision().proposal, true, now);
    if (autonomous.pending()) {
        pendingActionSnapshot = decisionSnapshot;
        const bool accepted = profiles.request(autonomous.decision().requested);
        autonomous.requestResult(accepted);
        if (!accepted) {
            profiles.cancelPending();
            performance.recordFailure(waddleBrain::observeFailure(waddleBrain::FailureType::ProfileTransition,
                                                                  now, 0, true));
        }
    }
    writeAutonomousEvent(now, safety ? "safety_fallback" : "decision");
    if (!autonomous.running()) learning.returnToManual();
}

void advanceEvaluation(uint32_t now) {
    if (performance.progressMs(now) < performance.windowMs()) return;
    const auto closing = perception.snapshot(now);
    if (!performance.advance(now, &closing)) return;
    const uint32_t start = performance.windowStartMs();
    const auto snapshot = now - start <= waddleBrain::contextSampleMs ? perception.snapshot(now) : waddleBrain::ContextSnapshot{};
    publishEvaluation(now);
    performance.setOpeningContext(snapshot);
    learning.openWindow(start, snapshot.key(), profiles.current());
    queueShadowWindow(snapshot);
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
    char row[768], session[9];
    memcpy(session, logPath + 1, sizeof(session) - 1);
    session[sizeof(session) - 1] = '\0';
    const size_t length = formatTelemetryRow(row, sizeof(row), session, now - sessionStart,
                                             telemetry.snapshot(), profiles.usage(now), event, perception.snapshot(now), previous,
                                             performance.attemptedCount());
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
    const auto gpsStatus = hasFix() ? GpsStatus::Fixed : hadGpsFix ? GpsStatus::Lost
        : receivedNmea && now - lastNmea <= fixMaxAgeMs ? GpsStatus::Searching : GpsStatus::NoData;
    telemetry.observeGps(now, gpsStatus, age);

    if ((!power.companion(recording, false) || power.screenAwake()) && now - lastImuSample >= imuSampleMs) {
        lastImuSample = now;
        if (M5.Imu.isEnabled() && (M5.Imu.update() & m5::IMU_Class::sensor_mask_accel)) {
            const auto& data = M5.Imu.getImuData();
            telemetry.observeAcceleration(now, data.accel.x, data.accel.y, data.accel.z);
        }
    }
    const bool contextBatteryDue = now - lastContextBatteryRead >= waddleBrain::contextBatterySampleMs;
    if (profileChanged || contextBatteryDue || now - lastBatteryRead >= 5000) {
        batteryPercent = M5Cardputer.Power.getBatteryLevel();
        const int millivolts = batteryMillivolts = M5Cardputer.Power.getBatteryVoltage();
        telemetry.observeBattery(now, batteryPercent, millivolts);
        if (profileChanged || now - lastBatteryRead >= 5000) {
            performance.observeBattery(batteryPercent, millivolts);
            lastBatteryRead = now;
        }
        if (contextBatteryDue) {
            perception.observeBattery(now, batteryPercent);
            lastContextBatteryRead = now;
        }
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
    const auto current = perception.snapshot(now);
    if (automatic && !autonomous.validatePending(now, current.key(), profiles.requested(),
                                                   availableProfiles())) {
        profiles.cancelPending();
        writeAutonomousEvent(now, "request_cancelled");
        return false;
    }
    if (profiles.requested() != profiles.current() &&
        (autonomous.restrictedProfiles(now) & waddleBrain::profileAction(profiles.requested()))) {
        profiles.cancelPending();
        status = "Profile cooling down";
        return false;
    }
    if (!profiles.applyPending(now, scanStage == ScanStage::Idle)) return false;
    applyingProfile = true;
    const auto opening = automatic ? pendingActionSnapshot : current;
    const auto context = opening.key();
    if (!automatic && shadow.manualTransition(previous, profiles.current(), context))
        writeShadowEvent(now, waddleBrain::ShadowEvent::Followed);
    if (performance.cut(now, EvaluationEnd::ProfileChange, profiles.current())) publishEvaluation(now);
    performance.setOpeningContext(opening);
    learning.openWindow(performance.windowStartMs(), context, profiles.current());
    queueShadowWindow(opening);
    if (automatic) {
        autonomous.transitionApplied(now, profiles.current(), performance.windowStartMs());
        if (autonomous.decision().outcome == waddleBrain::AutoOutcome::Applied) {
            brain.autonomousTransition(now);
            duckLife.transition(lifeToken, autonomous.decision().proposal.id);
        }
        shadowWindowPending = false;
        writeAutonomousEvent(now, "transition");
    } else {
        autonomous.noteActualTransition(now);
    }
    telemetry.setOperatingProfile(profiles.current());
    profileSaved = automatic || deviceSettings::saveProfile(profiles.current());
    if (!profileSaved)
        performance.recordFailure(waddleBrain::observeFailure(waddleBrain::FailureType::ProfileTransition,
                                                              millis(), 0, true));
    serviceTelemetry(now, previous);
    applyingProfile = false;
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

void finishSession(const char* message, bool saveDistance = true, bool userRequested = true) {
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
            noteSdError(now, true);
            interrupted = true;
        }
    }
    if (logFile && fclose(logFile) != 0 && !interrupted) {
        if (recording) noteSdError(now, true);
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
        if (userRequested && saveDistance)
            performance.recordFailure(waddleBrain::observeFailure(waddleBrain::FailureType::UserStop, now));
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
    if (recording) {
        const auto utc = surveyClock::utcSeconds();
        const auto fresh = surveyClock::utcFresh();
        duckLife.tick(now, utc, fresh);
        const auto& traveled = movement.statistics().distanceMeters;
        waddleLife::Outing outing;
        outing.elapsedMs = finishedElapsedMs;
        outing.meters = route.distanceMeters();
        outing.walking = traveled[unsigned(MovementMode::Warwalking)];
        outing.cycling = traveled[unsigned(MovementMode::Warcycling)];
        outing.driving = traveled[unsigned(MovementMode::Wardriving)];
        outing.resting = traveled[unsigned(MovementMode::Resting)];
        outing.interrupted = interrupted;
        outing.savedEvidence = scans || route.size();
        if (duckLife.finish(lifeToken, outing, fresh ? utc : 0)) duckMood.react(now, waddleLife::Mood::Proud);
        else if (interrupted) duckMood.react(now, waddleLife::Mood::Worried);
        lifeToken = 0;
        pressureWindows = 0;
        lastContextKnown = recentPressure = false;
    }
    autonomous.endSession();
    recording = false;
    discardScan = scanStage != ScanStage::Idle;
    evaluationCycleRunning = false;
    surveyClock::checkpoint();
    signals.clear();
    extendedIndex.clear();
    indexFile.close();
    status = message;
}

void storageError() {
    if (recording) noteSdError(millis(), true);
    finishSession("SD write failed", false, false);
    SD.end();
    sdMounted = false;
    brain.failedMount(millis());
}

bool mountCard() {
    if (!sdMounted) {
        sdMounted = SD.begin(sdCs, SPI, 4000000, sdMountPoint, 8);
        if (sdMounted) SignalIndexFile::discardStale();
    }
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

waddleLife::Snapshot duckSnapshot(uint32_t now) {
    waddleLife::Snapshot snapshot;
    snapshot.history = duckLife.history();
    snapshot.generation = duckLife.generation();
    snapshot.capturedUtc = surveyClock::utcFresh() ? surveyClock::utcSeconds() : 0;
    snapshot.food = surveyClock::foodPoints();
    snapshot.mood = duckMood.current(now);
    strcpy(snapshot.name, duckName);
    return snapshot;
}

void serviceDuck(uint32_t now) {
    using namespace waddleLife;
    if (now - lastLifeTick < 1000) return;
    lastLifeTick = now;
    const auto utc = surveyClock::utcSeconds();
    const bool fresh = surveyClock::utcFresh();
    duckLife.tick(now, utc, fresh);
    const auto& history = duckLife.history();
    MoodInput input;
    input.food = surveyClock::foodPoints();
    input.idle = duckLife.inactivity(utc, fresh);
    input.outings = history.meaningful;
    input.surveying = recording;
    input.surveyingSeconds = recording ? (now - sessionStart) / 1000 : 0;
    input.movement = movement.state().mode;
    input.charging = screen == Screen::Charging;
    input.gpsFix = !input.charging && hasFix();
    input.batteryLow = batteryPercent >= 0 && batteryPercent < 20;
    input.pressure = recording && recentPressure && now - pressureAt <= 90000;
    if (duckWarned && now - warnedAt >= 12000) duckWarned = false;
    input.warning = duckWarned;
    if (recording) {
        const auto key = currentLearningContext(now);
        input.contextKnown = key.valid();
        if (input.contextKnown) {
            const bool changed = !lastContextKnown || key.index != moodContext.index;
            uint64_t evidence = 0;
            for (uint8_t i = 0; i < profileCount; ++i)
                evidence += learning.engine().inspect(key, static_cast<OperatingProfile>(i))->experiences;
            input.unfamiliar = evidence < 9;
            if (changed && input.unfamiliar && input.surveyingSeconds >= 45) duckMood.react(now, Mood::Curious);
            moodContext = key;
        }
        lastContextKnown = input.contextKnown;
    } else lastContextKnown = false;
    duckMood.tick(now, input);
    if (history.badges & ~shownBadges) duckMood.react(now, Mood::Proud);
    shownBadges = history.badges;
    if (recording || scanStage != ScanStage::Idle || usbRecordings::busy() || !duckLife.dirty()) return;
    const auto elapsed = now - lastLifeSave;
    if (!duckLife.urgent() && elapsed < 300000) return;
    if (elapsed < 10000) return;
    lastLifeSave = now;
    auto snapshot = duckSnapshot(now);
    saveLife(duckLife, snapshot);
}

void enableSurveyRadios() {
    radioReady = passiveWifi::begin();
    bleSurvey::begin();
    companionRadiosOff = false;
}

void serviceCompanionRadios() {
    if (screen == Screen::Charging || recording || scanStage != ScanStage::Idle) return;
    if (power.companion(false, false)) {
        if (!companionRadiosOff) {
            passiveWifi::end();
            bleSurvey::end();
            radioReady = false;
            companionRadiosOff = true;
        }
    } else if (companionRadiosOff) enableSurveyRadios();
}

void startSession() {
    if (autonomous.restrictedProfiles(millis()) & waddleBrain::profileAction(profiles.current())) {
        status = "Profile cooling down";
        return;
    }
    if (companionRadiosOff) enableSurveyRadios();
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
    uint32_t sessionId = 0;
    for (int attempt = 0; attempt < 12; ++attempt) {
        sessionId = esp_random() & 0x0fffffffu;
        snprintf(path, sizeof(path), "/R%07lX.CSV", static_cast<unsigned long>(sessionId));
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
    atlasUtcSaved = false;
    telemetry.beginSession(sessionStart);
    perception.beginSession();
    profiles.beginSession(sessionStart);
    performance.beginSession(sessionStart, profiles.current(), sessionId + 1);
    const auto opening = perception.snapshot(sessionStart);
    performance.setOpeningContext(opening);
    brain.cancelConfirmation();
    learning.beginSession(sessionStart, opening.key(), profiles.current(), sessionId + 1);
    shadow.beginSession(sessionStart);
    autonomous.beginSession(sessionStart, sessionStart - profiles.usage(sessionStart).activeMs);
    lifeToken = sessionId + 1;
    duckLife.startOuting(lifeToken);
    establishedProfile = OperatingProfile::Count;
    const auto away = duckLife.inactivity(surveyClock::utcSeconds(), surveyClock::utcFresh());
    duckMood.react(sessionStart, (away.known && away.seconds >= waddleLife::daySeconds) ||
        duckLife.history().meaningful >= 10 ? waddleLife::Mood::Adventurous : waddleLife::Mood::Excited);
    queueShadowWindow(opening);
    learningLogFailed = false;
    shadowLogFailed = false;
    autonomousLogFailed = false;
    lastTelemetryWrite = sessionStart;
    telemetryFile = openSessionFile(telemetryPath);
    if (!telemetryFile || fputs(telemetryCsvHeader, telemetryFile) < 0) closeTelemetryLog(sessionStart, true);
    reportedRadiosUnavailable = false;
    evaluationFile = openSessionFile(evaluationPath);
    if (!evaluationFile || fputs(evaluationCsvHeader, evaluationFile) < 0) closeEvaluationLog(sessionStart, true);
    finishedElapsedMs = 0;
    lastScanEnd = sessionStart - profiles.configuration().scanRestMs;
    wifiTotal = bluetoothTotal = scans = 0;
    signals.clear();
    indexLimited = false;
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

bool logAtlasExposure(uint32_t now, const char* radio, unsigned detections) {
    // Scan procedure is fixed per radio in v1. Only count complete, geolocated scans.
    if (!scanStartHasFix || !hasFix() || !route.locationAvailable()) return true;
    if (!preparePrefix(now)) return false;
    char row[96];
    const int length = snprintf(row, sizeof(row), "# atlas_scan_v1=%s%s,%u\n", scanPrefix, radio, detections);
    return writeObservation(row, length, sizeof(row));
}

bool logAtlasUtc(uint32_t now) {
    if (atlasUtcSaved || !surveyClock::utcFresh()) return true;
    const uint32_t utc = surveyClock::utcSeconds(), elapsed = (now - sessionStart) / 1000;
    if (utc <= elapsed) return true;
    const time_t start = static_cast<time_t>(utc - elapsed);
    tm date{};
    if (!gmtime_r(&start, &date)) return true;
    char row[50];
    const size_t length = strftime(row, sizeof(row), "# session_start_utc=%Y-%m-%dT%H:%M:%SZ\n", &date);
    if (!writeObservation(row, length, sizeof(row))) return false;
    atlasUtcSaved = true;
    return true;
}

void noteDropped(uint32_t now, uint32_t count, waddleBrain::FailureType source) {
    if (!count) return;
    telemetry.noteDropped(now, count);
    performance.observeRecords(0, count);
    if (source != waddleBrain::FailureType::None)
        performance.recordFailure(waddleBrain::observeFailure(source, now, count));
}

bool recordIndexQuality(SignalHistory::Verdict verdict, uint32_t now) {
    if (verdict != SignalHistory::Unindexed || indexLimited) return true;
    indexLimited = true;
    telemetry.limitUniqueCounts();
    performance.recordFailure(waddleBrain::observeFailure(waddleBrain::FailureType::IndexCapacity, now, 1));
    static constexpr char annotation[] = "# signal_index=limited\n";
    return writeObservation(annotation, sizeof(annotation) - 1, sizeof(annotation));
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
    if (count > maxIndexedResults) noteDropped(now, count - maxIndexedResults, waddleBrain::FailureType::RadioBuffer);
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
            noteDropped(now, 1, waddleBrain::FailureType::Identifier);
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
        const auto novelty = signals.observe(key, roundPlace, longitudeScale, &extendedIndex);
        if (extendedIndex.statistics().blocks) {
            logRoutePoint(millis());
            if (!recording) return;
        }
        if (novelty == SignalHistory::Duplicate) continue;
        if (!recordIndexQuality(novelty, now) || !writeReading(scanPrefix, id, channelText, rssi, "wifi")) {
            noteDropped(now, 1, waddleBrain::FailureType::None);
            performance.observeRecords(0, 0, logged);
            storageError();
            return;
        }
        ++logged;
        if (novelty == SignalHistory::FirstSeen) ++unique;
    }
    telemetry.observeRadioScan(now, RadioSource::Wifi, stats);
    perception.observeScan(RadioSource::Wifi, stats.observations, now - scanStart, count > maxIndexedResults);
    performance.observeResultWork(micros() - workStart);
    if (count <= maxIndexedResults && !logAtlasExposure(now, "wifi", stats.observations)) {
        storageError();
        return;
    }
    saveDetections(logged, unique, wifiTotal, now);
}

void logBluetooth(uint32_t now) {
    const uint32_t workStart = micros();
    roundMeasured = true;
    unsigned logged = 0, unique = 0;
    const size_t count = bleSurvey::count();
    noteDropped(now, bleSurvey::overflowCount(), waddleBrain::FailureType::RadioBuffer);
    RadioScanStats stats;
    for (size_t i = 0; i < count; ++i) {
        const auto& result = bleSurvey::observation(i);
        char id[17];
        uint64_t key;
        stats.add(result.rssi);
        if (!networkId(result.address, 2, id, key)) {
            noteDropped(now, 1, waddleBrain::FailureType::Identifier);
            continue;
        }
        if (!preparePrefix(now)) {
            performance.observeRecords(0, 0, logged);
            storageError();
            return;
        }
        roundSawSignal = true;
        const auto novelty = signals.observe(key, roundPlace, longitudeScale, &extendedIndex);
        if (extendedIndex.statistics().blocks) {
            logRoutePoint(millis());
            if (!recording) return;
        }
        if (novelty == SignalHistory::Duplicate) continue;
        if (!recordIndexQuality(novelty, now) || !writeReading(scanPrefix, id, "", result.rssi, "ble")) {
            noteDropped(now, 1, waddleBrain::FailureType::None);
            performance.observeRecords(0, 0, logged);
            storageError();
            return;
        }
        ++logged;
        if (novelty == SignalHistory::FirstSeen) ++unique;
    }
    telemetry.observeRadioScan(now, RadioSource::Ble, stats);
    perception.observeScan(RadioSource::Ble, stats.observations, now - scanStart, bleSurvey::overflowCount() != 0);
    performance.observeResultWork(micros() - workStart);
    if (bleSurvey::overflowCount() == 0 && !logAtlasExposure(now, "ble", stats.observations)) {
        storageError();
        return;
    }
    saveDetections(logged, unique, bluetoothTotal, now);
}

void finishRound(uint32_t now) {
    if (recording && !discardScan) {
        telemetry.endScanCycle(now);
        perception.finishRound(now);
        if (evaluationCycleRunning) performance.observeScanCycle(millis() - evaluationCycleStart);
        if (indexLimited) status = "Count limited";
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
    if (recording) advanceEvaluation(millis());
    const uint32_t requestedAt = millis();
    if (recording && !discardScan && bleSurvey::start()) {
        performance.startRadio(requestedAt);
        beginScanCycle(now);
        beginRadioSample(now);
        bluetoothStart = now;
        scanStage = ScanStage::Bluetooth;
        status = "Listening for BLE";
    } else {
        if (recording && !discardScan)
            performance.recordFailure(waddleBrain::observeFailure(waddleBrain::FailureType::BleScan, requestedAt));
        finishRound(now);
    }
}

void serviceScan(uint32_t now) {
    if (scanStage == ScanStage::Bluetooth) {
        const auto scan = bleSurvey::state();
        if (scan == bleSurvey::State::Scanning) {
            if (now - bluetoothStart < bluetoothTimeoutMs) return;
            bleSurvey::disable();
        }
        if (recording && !discardScan) {
            performance.endRadio(now, RadioSource::Ble, scan == bleSurvey::State::Complete);
            if (scan == bleSurvey::State::Complete) logBluetooth(now);
            else {
                performance.observeScanFailure();
                performance.recordFailure(waddleBrain::observeFailure(waddleBrain::FailureType::BleScan,
                                                                      now, now - bluetoothStart));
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
            performance.endRadio(now, RadioSource::Wifi, count >= 0);
            if (count >= 0) logWifi(count, now);
            else {
                performance.observeScanFailure();
                performance.recordFailure(waddleBrain::observeFailure(waddleBrain::FailureType::WifiScan,
                                                                      now, now - scanStart));
                status = "Wi-Fi scan retry";
            }
        }
        passiveWifi::clearScan(count < 0);
        startBluetooth(now);
        return;
    }
    if (!recording || now - lastScanEnd < profiles.configuration().scanRestMs) return;
    discardScan = false;
    roundMeasured = roundSaved = roundSawSignal = false;
    perception.beginRound();
    beginRadioSample(now);
    if (radioReady && passiveWifi::startScan()) {
        performance.startRadio(now);
        beginScanCycle(now);
        scanStage = ScanStage::Wifi;
        status = "Listening for Wi-Fi";
    } else {
        if (radioReady) {
            performance.observeScanFailure();
            performance.recordFailure(waddleBrain::observeFailure(waddleBrain::FailureType::WifiScan, now));
        }
        status = "Wi-Fi scan retry";
        startBluetooth(now);
    }
}

void drainGpsInput() {
    const bool delayed = gpsService.startPoll(millis(), Serial1.available() > 0, waddleBrain::gpsSerialDelayMs);
    while (Serial1.available()) {
        const auto character = static_cast<char>(Serial1.read());
        nmeaFields.feed(character);
        if (gps.encode(character)) {
            receivedNmea = true;
            lastNmea = millis();
            if (gps.location.isUpdated()) gpsService.locationReceived(delayed);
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
    // Discard the update flag from the delayed batch, not the parser or satellite state.
    if (delayed && gps.location.isUpdated()) (void)gps.location.lat();
}

void beginGps() {
    Serial1.setRxBufferSize(4096);
    Serial1.begin(gpsBaud, SERIAL_8N1, gpsRx, gpsTx);
    gpsService.begin(millis());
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
    gpsPassCount = gpsFailCount = 0;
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
    if (power.companion(false, false)) companionRadiosOff = true;
    else enableSurveyRadios();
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

bool handleDuckProfileKeys(uint32_t pressed) {
    using namespace waddleLife;
    const auto now = millis();
    const bool idle = !recording && scanStage == ScanStage::Idle && !usbRecordings::busy();
    if (pressed & Escape) {
        if (resetLifePending) resetLifePending = false;
        else screen = Screen::Settings;
        settingsMessage = "";
        return true;
    }
    if (resetLifePending) {
        if (!(pressed & Enter)) return false;
        resetLifePending = false;
        if (!idle) { settingsMessage = "Stop the waddle first"; return true; }
        const auto previous = duckLife;
        duckLife.reset(now);
        auto snapshot = duckSnapshot(now);
        if (saveLife(duckLife, snapshot)) {
            shownBadges = 0;
            settingsMessage = "Personal statistics reset";
        } else {
            duckLife = previous;
            settingsMessage = "Reset could not be saved";
        }
        lastLifeSave = now;
        return true;
    }
    if (pressed & (Left | Right)) {
        duckProfilePage = (duckProfilePage + duckProfilePages + (pressed & Left ? -1 : 1)) % duckProfilePages;
        profileSelection = 0;
        settingsMessage = "";
        return true;
    }
    if ((pressed & (Up | Down)) && (duckProfilePage == 3 || duckProfilePage == 4)) {
        const int choices = duckProfilePage == 3 ? unsigned(Badge::Count) : 3;
        profileSelection = (profileSelection + choices + (pressed & Up ? -1 : 1)) % choices;
        return true;
    }
    if (duckProfilePage == 4 && (pressed & Enter)) {
        duckLife.toggle(uint8_t(1) << profileSelection);
        return true;
    }
    if (duckProfilePage == 0 && (pressed & Enter)) {
        if (!idle) settingsMessage = "Stop the waddle for a snack";
        else if (!duckLife.mealAllowed(now)) settingsMessage = "Snack is on cooldown";
        else {
            switch (surveyClock::feedDuck()) {
                case surveyClock::Snack::Full: settingsMessage = "Food bowl is full"; break;
                case surveyClock::Snack::StorageError: settingsMessage = "Food save failed"; break;
                case surveyClock::Snack::Served:
                    duckLife.fed(now);
                    duckMood.react(now, Mood::Grateful);
                    settingsMessage = "Thank you! +1 food";
                    break;
            }
        }
        return true;
    }
    if (duckProfilePage == 5 && (pressed & (ExportBrainKey | ResetBrainKey))) {
        if (!idle) settingsMessage = "Stop the waddle first";
        else if (pressed & ResetBrainKey) { resetLifePending = true; settingsMessage = ""; }
        else if (!mountCard()) settingsMessage = "SD unavailable";
        else {
            duckLife.tick(now, surveyClock::utcSeconds(), surveyClock::utcFresh());
            auto snapshot = duckSnapshot(now);
            if (saveLife(duckLife, snapshot)) settingsMessage = exportLife(lifeFiles, snapshot);
            else settingsMessage = "Profile save failed";
            lastLifeSave = now;
        }
        return true;
    }
    return false;
}

bool handleKeys(uint32_t pressed) {
    if (screen == Screen::DuckName) return handleDuckNameKeys(pressed);
    if (screen == Screen::DuckProfile) return handleDuckProfileKeys(pressed);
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
        profiles.requestNext(availableProfiles() & ~autonomous.restrictedProfiles(millis()));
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
        case deviceSettings::Setting::Power:
        case deviceSettings::Setting::DisplayTimeout: {
            if (!(pressed & (Left | Right | Enter))) return false;
            auto preferences = power.preferences();
            if (deviceSettings::rows[selectedSetting].setting == deviceSettings::Setting::Power)
                preferences.mode = preferences.mode == devicePower::Mode::Active ? devicePower::Mode::Idle : devicePower::Mode::Active;
            else {
                const int step = pressed & Left ? -1 : 1;
                preferences.timeout = (preferences.timeout + devicePower::timeoutCount + step) % devicePower::timeoutCount;
            }
            power.configure(millis(), preferences);
            settingsMessage = deviceSettings::savePower(preferences) ? "" : "Power kept for this boot";
            return true;
        }
        case deviceSettings::Setting::DuckProfile:
            if (!(pressed & Enter)) return false;
            duckProfilePage = profileSelection = 0;
            resetLifePending = false;
            settingsMessage = "";
            screen = Screen::DuckProfile;
            return true;
    }
    return false;
}

const char* gpsHardwareStatus(uint32_t now) {
    if (screen == Screen::Charging) return "Paused for charging";
    if (perception.gpsObservation() == waddleBrain::GpsEvidence::HostDelay) return "UART service delayed";
    if (!receivedNmea || now - lastNmea > fixMaxAgeMs) return "No receiver data";
    if (!hasFix()) return hadGpsFix ? "Stale position" : "Acquiring satellites";
    const bool few = gpsSatellites.valid && now - gpsSatellites.measuredAtMs <= fixMaxAgeMs && gpsSatellites.value < 4;
    const bool imprecise = gpsHdop.valid && now - gpsHdop.measuredAtMs <= fixMaxAgeMs && gpsHdop.value > 5;
    return few || imprecise ? "Weak reception" : "Fresh GPS fix";
}

void noteMapFrame(uint32_t now) {
    displayedRouteRevision = route.revision();
    displayedRecording = recording;
    displayedElapsedSeconds = elapsedSurveySeconds(now);
    displayedSpeedTenths = speedTenths();
}

void draw() {
    const uint32_t now = millis();
    const auto options = duckLife.history().options;
    const bool personality = options & waddleLife::personalityBit;
    const bool animate = !personality || (options & waddleLife::motionBit);
    if (screen == Screen::Charging) {
        drawCharging(charge.status(), animate ? now : 0);
        return;
    }
    if (screen == Screen::Map) {
        noteMapFrame(now);
        drawRouteMap(route, recording, displayedElapsedSeconds, displayedSpeedTenths);
        return;
    }
    if (screen == Screen::Brain) {
        const auto context = recording ? currentLearningContext(now) : waddleBrain::ContextKey{};
        drawBrain(telemetry.snapshot(), brainPage, surveyClock::foodPoints(), profiles, now, profileSaved,
                  performance, learning, context, shadow, autonomous, brain,
                  {power.statistics(), power.preferences(), power.screenAwake(), gpsHardwareStatus(now),
                   batteryPercent, batteryMillivolts, brainPage == brainPowerPage ? M5Cardputer.Power.getVBUSVoltage() : -1,
                   getCpuFrequencyMhz()});
        return;
    }
    const bool fix = hasFix();
    if (screen == Screen::DuckName) {
        drawDuckName(duckNameDraft, settingsMessage);
        return;
    }
    if (screen == Screen::DuckProfile) {
        const uint32_t utc = surveyClock::utcSeconds();
        const bool fresh = surveyClock::utcFresh();
        const auto preference = recording && lastContextKnown && moodContext.index == establishedContext.index
            ? establishedProfile : OperatingProfile::Count;
        drawDuckProfile(duckLife.history(), duckLife.age(utc, fresh), duckLife.inactivity(utc, fresh),
            duckMood.current(now), duckMood.feelings().energy, surveyClock::foodPoints(), batteryPercent,
            duckName, profileName(preference), duckProfilePage, profileSelection, resetLifePending, settingsMessage);
        return;
    }
    if (screen == Screen::Settings) {
        drawSettings(selectedSetting, batteryPercent, recording, settingsMessage, duckName, power.preferences());
        return;
    }
    const auto ble = bleSurvey::state();
    const bool bleReady = companionRadiosOff || bluetoothTotal != 0 ||
        (ble != bleSurvey::State::Unavailable && ble != bleSurvey::State::Configuring);
    const int satellites = gpsSatellites.valid && now - gpsSatellites.measuredAtMs <= fixMaxAgeMs
        ? int(gpsSatellites.value) : -1;
    drawDashboard({ now, wifiTotal, bluetoothTotal, scans, batteryPercent, satellites, bleReady, recording, fix, hadGpsFix && !fix,
                    receivedNmea && now - lastNmea <= fixMaxAgeMs, sdMounted, surveyClock::foodPoints(), surveyClock::foodProgress(),
                    logPath[0] ? logPath + 1 : "", usbRecordings::busy() ? "USB import" : status,
                    duckName, movement.state().mode, duckMood.current(now), options, indexLimited,
                    power.preferences().mode == devicePower::Mode::Idle });
}
void drawScheduledDashboard(uint32_t previousFrameAt) {
    using namespace waddleBrain;
    const auto started = millis();
    const auto activeCadence = profiles.configuration().dashboardMs;
    const auto baselineCadence = OperatingProfiles::available()[profileIndex(defaultProfile)].dashboardMs;
    const auto age = started - previousFrameAt;
    if (age < activeCadence || age >= baselineCadence || profiles.requested() != profiles.current()) {
        draw();
        return;
    }
    const auto before = perception.snapshot(started);
    draw();
    const auto ended = millis();
    if (ended - started <= criticalForegroundGapMs) return;
    ProfileWorkEvidence work;
    work.durationMs = ended - started;
    work.scheduleAgeMs = age;
    work.activeIntervalMs = activeCadence;
    work.baselineIntervalMs = baselineCadence;
    work.isolated = true;  // Only the foreground dashboard draw ran inside this span.
    const auto fault = observeScopedFailure(FailureType::ProfileDeadline, ended, work.durationMs, work);
    if (!performance.terminate(fault, before)) {
        performance.recordFailure(fault);
        return;
    }
    publishEvaluation(ended);
    cancelAutonomous(ended, AutoReason::ServiceDeadline, "profile_deadline");
    learning.returnToManual();
    finishSession("Survey paused: service deadline", true, false);
    if (!(autonomous.restrictedProfiles(ended) & profileAction(defaultProfile))) profiles.request(defaultProfile);
}
}  // namespace

void setup() {
    auto config = M5.config();
    M5Cardputer.begin(config, true);
    power.begin(millis(), deviceSettings::loadPower());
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
    uint64_t duckIdentity = 0;
    esp_fill_random(&duckIdentity, sizeof(duckIdentity));
    const auto lifeNow = millis();
    waddleLife::loadLife(duckLife, lifeNow, duckIdentity);
    shownBadges = duckLife.history().badges;
    lastLifeSave = lifeNow - 10000;
    profiles.restore(deviceSettings::loadProfile(), millis());
    telemetry.setOperatingProfile(profiles.current());
    if (power.companion(false, false)) companionRadiosOff = true;
    else enableSurveyRadios();
    lastBatteryRead = millis() - 5000;
    lastContextBatteryRead = millis() - waddleBrain::contextBatterySampleMs;
    lastTelemetryUpdate = millis() - profiles.configuration().telemetryUpdateMs;
    serviceTelemetry(millis());
    power.displayFrame(true);
    draw();
}

void loop() {
    autonomous.expireFailureHistory(millis());
    if (recording) performance.observeLoop(millis(), Serial1.available() > 0);
    M5Cardputer.update();
    const uint32_t pressed = readKeys();
    const auto input = power.poll(millis(), (keysDown & Any) != 0, screen == Screen::Charging, recording);
    if (input.sleep) {
        idleBrightness = M5Cardputer.Display.getBrightness();
        M5Cardputer.Display.setBrightness(0);
    }
    bool redraw = input.forward && handleKeys(pressed);
    redraw |= input.wake;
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
        drainGpsInput();
        const auto gpsPoll = gpsService.diagnostics();
        const uint32_t gpsPollGap = gpsPoll.gap;
        const bool delayedGps = gpsPoll.delayed;
        const uint32_t checksumsPassed = gps.passedChecksum() - gpsPassCount;
        const uint32_t checksumsFailed = gps.failedChecksum() - gpsFailCount;
        gpsPassCount = gps.passedChecksum();
        gpsFailCount = gps.failedChecksum();
        movement.update(millis());
        const uint32_t gpsNow = millis();
        perception.observeGps(gpsNow, receivedNmea ? gpsNow - lastNmea : UINT32_MAX,
                              gps.location.isValid() ? gps.location.age() : UINT32_MAX, delayedGps);
        perception.observeMovement(movement.state());
        if (hasFix()) hadGpsFix = true;
        if (gpsService.trusted()) surveyClock::sync(gps);
        if (recording) {
            const uint32_t now = millis();
            advanceEvaluation(now);
            performance.observeGpsStatus(now, perception.gpsObservation(), gpsPollGap);
            performance.observeGps(now, gps.location.age(), receivedNmea ? now - lastNmea : UINT32_MAX,
                                   checksumsPassed, checksumsFailed);
            if (performance.contextDue(now)) {
                const auto snapshot = perception.snapshot(now);
                performance.observeContext(now, movement.state(), telemetry.snapshot(), ESP.getFreeHeap(), snapshot);
                if (waddleBrain::learnsFromEvaluation(learning.mode())) {
                    if (shadow.observeContext(snapshot.key())) writeShadowEvent(now, waddleBrain::ShadowEvent::ContextStale);
                }
            }
        }
        if (recording && !logAtlasUtc(millis())) storageError();
        logRoutePoint(millis());
        const bool radiosUnavailable = recording && !radioReady && bleSurvey::state() == bleSurvey::State::Unavailable;
        if (radiosUnavailable && (!reportedRadiosUnavailable || autonomous.running())) {
            using namespace waddleBrain;
            performance.recordFailure(observeFailure(FailureType::RadiosUnavailable, millis()),
                autonomous.running() ? FailureSafety::SuspendAutonomy : FailureSafety::None);
            autonomous.signalRecordingFault();
        }
        reportedRadiosUnavailable = radiosUnavailable;
        serviceAutonomousFault(millis());
        issueAutonomousDecision(millis());
        const bool profileChanged = applyProfile(millis());
        redraw |= profileChanged;
        issueShadowDecision(millis());
        if (!profileChanged) {
            if (recording) advanceEvaluation(millis());
            serviceScan(millis());
            serviceTelemetry(millis());
        }
    }
    serviceCompanionRadios();
    usbRecordings::poll(recording, mountCard);
    redraw |= serviceBrain(millis());
    const uint32_t now = millis();
    const auto& config = profiles.configuration();
    serviceDuck(now);
    if (now - lastClockUpdate >= config.foodClockMs) {
        lastClockUpdate = now;
        surveyClock::update();
    }
    const bool due = (screen == Screen::Brain || screen == Screen::DuckProfile) ? now - lastDraw >= config.telemetryUpdateMs : screen == Screen::Map
        ? (displayedRouteRevision != route.revision() || displayedRecording != recording ||
           displayedElapsedSeconds != elapsedSurveySeconds(now) ||
           displayedSpeedTenths != speedTenths()) && now - lastDraw >= config.mapDisplayMs
        : now - lastDraw >= (screen == Screen::Charging ? 500 : recording ? config.dashboardMs : config.idleDisplayMs);
    const bool frame = redraw || due;
    const bool paint = power.displayFrame(frame);
    if (frame) {
        if (recording) {
            advanceEvaluation(now);
            performance.observeDisplayFrame();
        }
        const auto previousFrameAt = lastDraw;
        lastDraw = now;
        if (!paint) {
            if (screen == Screen::Map) noteMapFrame(now);
        } else if (recording && !redraw && screen == Screen::Dashboard &&
                   config.dashboardMs < OperatingProfiles::available()[profileIndex(defaultProfile)].dashboardMs)
            drawScheduledDashboard(previousFrameAt);
        else draw();
    }
    if (input.wake) M5Cardputer.Display.setBrightness(idleBrightness);
    const bool quiet = power.companion(recording, screen == Screen::Charging) &&
        !power.screenAwake() && scanStage == ScanStage::Idle && !usbRecordings::busy() && !Serial1.available();
    delay(screen == Screen::Charging ? 25 : quiet ? 20 : config.loopDelayMs);
}
