#pragma once

#include <stdint.h>
#include "ChargeMonitor.h"
#include "Movement.h"
#include "WaddleLife.h"
#include "PowerMode.h"

class RouteTrack;
class OperatingProfiles;
class PerformanceEvaluator;
namespace waddleBrain { class LiveLearning; class ShadowAdvisor; class AutonomousController; class BrainStorage; struct ContextKey; }
struct TelemetrySnapshot;
constexpr int brainManagementPage = 12;
constexpr int brainPowerPage = brainManagementPage + 1;
constexpr int brainPageCount = brainPowerPage + 1;
constexpr int duckProfilePages = 6;

struct Dashboard {
    uint32_t now;
    uint32_t wifi;
    uint32_t bluetooth;
    uint32_t scans;
    int batteryPercent;
    int satellites;
    bool bleReady;
    bool recording;
    bool gpsFix;
    bool gpsLost;
    bool gpsData;
    bool sdReady;
    int32_t food;
    uint32_t foodProgress;
    const char* filename;
    const char* status;
    const char* duckName;
    MovementMode movement;
    waddleLife::Mood mood;
    uint8_t cosmeticOptions;
    bool indexLimited;
    bool idlePower;
};

void beginDashboard();
uint8_t dashboardThemeCount();
void setDashboardTheme(uint8_t theme);
void drawDashboard(const Dashboard& state);
void drawSettings(int selected, int batteryPercent, bool recording, const char* message, const char* duckName,
                  devicePower::Preferences power);
void drawDuckName(const char* draft, const char* message);
void drawDuckProfile(const waddleLife::History& history, waddleLife::Age age, waddleLife::Age away, waddleLife::Mood mood,
                     unsigned energy, int32_t food, int battery, const char* name, const char* preference,
                     int page, int selection, bool confirm, const char* message);
void drawCharging(const ChargeStatus& battery, uint32_t now);
void drawRouteMap(const RouteTrack& route, bool recording, uint32_t elapsedSeconds, int speedTenths);
void drawBrain(const TelemetrySnapshot& state, uint8_t page, int32_t food,
               const OperatingProfiles& profiles, uint32_t now, bool profileSaved,
               const PerformanceEvaluator& evaluation, const waddleBrain::LiveLearning& learning,
               waddleBrain::ContextKey learningContext, const waddleBrain::ShadowAdvisor& shadow,
               const waddleBrain::AutonomousController& autonomous, const waddleBrain::BrainStorage& brain,
               const devicePower::Hardware& hardware);
