#include "PassiveWifi.h"
#include <WiFi.h>
#include <esp_wifi.h>

namespace passiveWifi {
static_assert(scanRunning == WIFI_SCAN_RUNNING, "Scan status must match the ESP32 Arduino core");

bool begin() {
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    return WiFi.mode(WIFI_STA);
}

void end() {
    WiFi.mode(WIFI_OFF);
}

bool startScan() {
    // The third argument always selects WIFI_SCAN_TYPE_PASSIVE in ESP32 Arduino.
    return WiFi.scanNetworks(true, true, true, channelDwellMs) == WIFI_SCAN_RUNNING;
}

int pollScan() { return WiFi.scanComplete(); }

void clearScan(bool cancel) {
    if (cancel) esp_wifi_scan_stop();
    WiFi.scanDelete();
}

Observation observation(uint8_t index) {
    return {WiFi.BSSID(index), WiFi.channel(index), WiFi.RSSI(index)};
}
}
