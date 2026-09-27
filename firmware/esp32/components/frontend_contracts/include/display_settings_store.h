#pragma once

#include "esp_err.h"

#include <cstdint>

namespace wavex_display {
struct SettingsStatus {
    uint8_t saved_brightness = 100;
    uint8_t saved_blank_minutes = 5;
    bool saving = false;
    esp_err_t error = ESP_OK;
};

void LoadSettings();
SettingsStatus ReadSettings();
inline bool ValidBlankMinutes(uint8_t minutes) {
    return minutes == 0 || minutes == 1 || minutes == 5 || minutes == 10 || minutes == 30;
}
bool SaveDisplay(uint8_t brightness, uint8_t blank_minutes);
bool SaveBrightness(uint8_t brightness);
// Application main loop only; NVS writes never run from the UI task.
void ServiceSettings();
}  // namespace wavex_display
