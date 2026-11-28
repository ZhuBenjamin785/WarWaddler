#include "BleSurvey.h"
#include <esp32-hal-bt.h>
#include <esp_bt_main.h>
#include <esp_gap_ble_api.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <string.h>

namespace bleSurvey {
namespace {
constexpr size_t capacity = 128;
Observation observations[capacity];
size_t used = 0;
uint32_t overflow = 0;
State current = State::Unavailable;
portMUX_TYPE stateLock = portMUX_INITIALIZER_UNLOCKED;

void updateState(State expected, State next) {
    portENTER_CRITICAL(&stateLock);
    if (current == expected) current = next;
    portEXIT_CRITICAL(&stateLock);
}

void collect(const esp_ble_gap_cb_param_t::ble_scan_result_evt_param& result) {
    if (result.rssi < -127 || result.rssi > 0) return;
    portENTER_CRITICAL(&stateLock);
    if (current == State::Scanning) {
        size_t index = 0;
        while (index < used && memcmp(observations[index].address, result.bda, 6) != 0) ++index;
        if (index < used) {
            if (result.rssi > observations[index].rssi) observations[index].rssi = result.rssi;
        } else if (used < capacity) {
            memcpy(observations[used].address, result.bda, 6);
            observations[used++].rssi = result.rssi;
        } else ++overflow;
    }
    portEXIT_CRITICAL(&stateLock);
}

void onEvent(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t* data) {
    if (event == ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT) {
        updateState(State::Configuring, data->scan_param_cmpl.status == ESP_BT_STATUS_SUCCESS
                                          ? State::Ready : State::Unavailable);
    } else if (event == ESP_GAP_BLE_SCAN_START_COMPLETE_EVT) {
        if (data->scan_start_cmpl.status != ESP_BT_STATUS_SUCCESS) updateState(State::Scanning, State::Failed);
    } else if (event == ESP_GAP_BLE_SCAN_RESULT_EVT) {
        if (data->scan_rst.search_evt == ESP_GAP_SEARCH_INQ_RES_EVT) collect(data->scan_rst);
        else if (data->scan_rst.search_evt == ESP_GAP_SEARCH_INQ_CMPL_EVT)
            updateState(State::Scanning, State::Complete);
    }
}
}

void begin() {
    if (!btStart()) return;
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_UNINITIALIZED && esp_bluedroid_init() != ESP_OK) return;
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_INITIALIZED && esp_bluedroid_enable() != ESP_OK) return;
    if (esp_ble_gap_register_callback(onEvent) != ESP_OK) return;
    static esp_ble_scan_params_t params{};
    params.scan_type = BLE_SCAN_TYPE_PASSIVE;
    params.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
    params.scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL;
    params.scan_interval = 0x80;  // 80 ms in 0.625 ms units.
    params.scan_window = 0x60;
    params.scan_duplicate = BLE_SCAN_DUPLICATE_ENABLE;
    updateState(State::Unavailable, State::Configuring);
    if (esp_ble_gap_set_scan_params(&params) != ESP_OK) updateState(State::Configuring, State::Unavailable);
}

void end() {
    portENTER_CRITICAL(&stateLock);
    const bool scanning = current == State::Scanning;
    current = State::Unavailable;
    used = 0;
    portEXIT_CRITICAL(&stateLock);
    if (scanning) esp_ble_gap_stop_scanning();
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_ENABLED) esp_bluedroid_disable();
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_INITIALIZED) esp_bluedroid_deinit();
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_UNINITIALIZED) btStop();
}

State state() {
    portENTER_CRITICAL(&stateLock);
    const State result = current;
    portEXIT_CRITICAL(&stateLock);
    return result;
}

bool start() {
    portENTER_CRITICAL(&stateLock);
    const bool ready = current == State::Ready || current == State::Complete || current == State::Failed;
    if (ready) {
        used = 0;
        overflow = 0;
        current = State::Scanning;
    }
    portEXIT_CRITICAL(&stateLock);
    if (!ready) return false;
    if (esp_ble_gap_start_scanning(listenSeconds) == ESP_OK) return true;
    updateState(State::Scanning, State::Failed);
    return false;
}

void disable() {
    updateState(State::Scanning, State::Unavailable);
    esp_ble_gap_stop_scanning();
}

size_t count() {
    portENTER_CRITICAL(&stateLock);
    const size_t result = current == State::Complete ? used : 0;
    portEXIT_CRITICAL(&stateLock);
    return result;
}

uint32_t overflowCount() {
    portENTER_CRITICAL(&stateLock);
    const uint32_t result = overflow;
    portEXIT_CRITICAL(&stateLock);
    return result;
}

const Observation& observation(size_t index) { return observations[index]; }
}
