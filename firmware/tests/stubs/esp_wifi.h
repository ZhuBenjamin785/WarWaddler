#pragma once
using esp_err_t = int;
constexpr esp_err_t ESP_ERR_NOT_SUPPORTED = 0x106;
enum wifi_scan_type_t { WIFI_SCAN_TYPE_ACTIVE, WIFI_SCAN_TYPE_PASSIVE };
struct wifi_scan_config_t { wifi_scan_type_t scan_type; };
