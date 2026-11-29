#pragma once
#include "esp_wifi.h"
enum esp_ble_scan_type_t { BLE_SCAN_TYPE_PASSIVE, BLE_SCAN_TYPE_ACTIVE };
struct esp_ble_scan_params_t { esp_ble_scan_type_t scan_type; };
