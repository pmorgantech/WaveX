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

enum class VelocityCurve : uint8_t { Linear, Soft, Hard, Fixed100 };
struct VelocityStatus {
    VelocityCurve active = VelocityCurve::Linear, saved = VelocityCurve::Linear;
    bool saving = false;
    esp_err_t error = ESP_OK;
};
VelocityStatus ReadVelocity();
bool SaveVelocity(VelocityCurve curve);
void LoadVelocity();
void ServiceVelocity();
// Applied once at live MIDI admission, never to Track-addressed or sequenced notes.
uint8_t MapInputVelocity(uint8_t velocity);
}  // namespace wavex_midi
