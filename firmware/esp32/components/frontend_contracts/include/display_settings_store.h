#pragma once

#include "esp_err.h"

#include <cstdint>

namespace wavex_display {
struct SettingsStatus {
    uint8_t saved_brightness = 100;
    bool saving = false;
    esp_err_t error = ESP_OK;
};

void LoadSettings();
SettingsStatus ReadSettings();
bool SaveBrightness(uint8_t brightness);
// Application main loop only; NVS writes never run from the UI task.
void ServiceSettings();
}  // namespace wavex_display
