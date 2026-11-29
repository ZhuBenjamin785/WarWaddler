#include "stubs/esp_gap_ble_api.h"
#include "stubs/esp_wifi.h"

namespace {
int wifiCalls = 0, bleCalls = 0;
}

extern "C" {
esp_err_t __wrap_esp_wifi_scan_start(const wifi_scan_config_t*, bool);
esp_err_t __wrap_esp_ble_gap_set_scan_params(esp_ble_scan_params_t*);
esp_err_t __wrap_esp_wifi_connect();

esp_err_t __real_esp_wifi_scan_start(const wifi_scan_config_t*, bool block) {
    ++wifiCalls;
    return block ? 2 : 0;
}

esp_err_t __real_esp_ble_gap_set_scan_params(esp_ble_scan_params_t*) {
    ++bleCalls;
    return 0;
}
}

int main() {
    wifi_scan_config_t wifi{WIFI_SCAN_TYPE_ACTIVE};
    esp_ble_scan_params_t ble{BLE_SCAN_TYPE_ACTIVE};
    if (__wrap_esp_wifi_scan_start(&wifi, false) != ESP_ERR_NOT_SUPPORTED ||
        __wrap_esp_wifi_scan_start(nullptr, false) != ESP_ERR_NOT_SUPPORTED ||
        __wrap_esp_ble_gap_set_scan_params(&ble) != ESP_ERR_NOT_SUPPORTED ||
        __wrap_esp_ble_gap_set_scan_params(nullptr) != ESP_ERR_NOT_SUPPORTED ||
        __wrap_esp_wifi_connect() != ESP_ERR_NOT_SUPPORTED || wifiCalls || bleCalls) return 1;
    wifi.scan_type = WIFI_SCAN_TYPE_PASSIVE;
    ble.scan_type = BLE_SCAN_TYPE_PASSIVE;
    if (__wrap_esp_wifi_scan_start(&wifi, true) != 2 || __wrap_esp_ble_gap_set_scan_params(&ble) != 0 ||
        wifiCalls != 1 || bleCalls != 1) return 1;
}
