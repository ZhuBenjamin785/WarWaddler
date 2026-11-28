#include <esp_gap_ble_api.h>
#include <esp_wifi.h>

// These link-time gates also cover calls from the Arduino radio libraries.
// Keep the radio policy independent of the operating profile and scan scheduler.
extern "C" {
esp_err_t __real_esp_wifi_scan_start(const wifi_scan_config_t* config, bool block);
esp_err_t __real_esp_ble_gap_set_scan_params(esp_ble_scan_params_t* config);

esp_err_t __wrap_esp_wifi_scan_start(const wifi_scan_config_t* config, bool block) {
    if (!config || config->scan_type != WIFI_SCAN_TYPE_PASSIVE) return ESP_ERR_NOT_SUPPORTED;
    return __real_esp_wifi_scan_start(config, block);
}

esp_err_t __wrap_esp_ble_gap_set_scan_params(esp_ble_scan_params_t* config) {
    if (!config || config->scan_type != BLE_SCAN_TYPE_PASSIVE) return ESP_ERR_NOT_SUPPORTED;
    return __real_esp_ble_gap_set_scan_params(config);
}

esp_err_t __wrap_esp_wifi_connect() {
    // The Arduino STA code can attempt one reconnect after a failed connection.
    return ESP_ERR_NOT_SUPPORTED;
}
}
