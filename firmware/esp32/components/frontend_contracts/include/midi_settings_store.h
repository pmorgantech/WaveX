#pragma once
#include "esp_err.h"

#include <cstdint>
namespace wavex_midi {
struct ClockRouteStatus {
    uint8_t active = 3, saved = 3;  // bit 0 DIN, bit 1 USB; zero disables output
    bool saving = false;
    esp_err_t error = ESP_OK;
};
ClockRouteStatus ReadClockRoute();
bool SaveClockRoute(uint8_t ports);
// Startup / application service task only. No NVS access from LVGL or MIDI tasks.
void LoadClockRoute();
void ServiceClockRoute();
}  // namespace wavex_midi
