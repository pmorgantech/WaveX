#include "midi_settings_store.h"

#include "freertos/FreeRTOS.h"
#include "midi_out.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <atomic>
namespace wavex_midi {
namespace {
portMUX_TYPE route_mux = portMUX_INITIALIZER_UNLOCKED;
ClockRouteStatus route;
uint8_t requested = kBoth;
portMUX_TYPE velocity_mux = portMUX_INITIALIZER_UNLOCKED;
VelocityStatus velocity_status;
VelocityCurve requested_curve = VelocityCurve::Linear;
std::atomic<VelocityCurve> active_curve{VelocityCurve::Linear};
bool ValidCurve(VelocityCurve curve) {
    return static_cast<uint8_t>(curve) <= static_cast<uint8_t>(VelocityCurve::Fixed100);
}
}  // namespace
ClockRouteStatus ReadClockRoute() {
    portENTER_CRITICAL(&route_mux);
    auto snapshot = route;
    portEXIT_CRITICAL(&route_mux);
    return snapshot;
}
bool SaveClockRoute(uint8_t ports) {
    if (ports & ~kBoth)
        return false;
    portENTER_CRITICAL(&route_mux);
    const bool accepted = !route.saving;
    if (accepted) {
        requested = ports;
        route.saving = true;
    }
    portEXIT_CRITICAL(&route_mux);
    return accepted;
}
void LoadClockRoute() {
    uint8_t value = kBoth;
    auto result = nvs_flash_init();
    nvs_handle_t handle;
    if (result == ESP_OK)
        result = nvs_open("wavex_midi", NVS_READONLY, &handle);
    if (result == ESP_OK) {
        result = nvs_get_u8(handle, "clock_ports_v1", &value);
        nvs_close(handle);
    }
    if (result == ESP_ERR_NVS_NOT_FOUND)
        result = ESP_OK;
    if (result == ESP_OK && (value & ~kBoth))
        result = ESP_ERR_INVALID_RESPONSE;
    if (result != ESP_OK)
        value = kBoth;
    SetClockPorts(value);
    portENTER_CRITICAL(&route_mux);
    route.active = route.saved = value;
    route.error = result;
    route.saving = false;
    portEXIT_CRITICAL(&route_mux);
}
void ServiceClockRoute() {
    portENTER_CRITICAL(&route_mux);
    const bool pending = route.saving;
    const auto value = requested;
    portEXIT_CRITICAL(&route_mux);
    if (!pending)
        return;
    auto result = nvs_flash_init();
    nvs_handle_t handle;
    if (result == ESP_OK)
        result = nvs_open("wavex_midi", NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_u8(handle, "clock_ports_v1", value);
        if (result == ESP_OK)
            result = nvs_commit(handle);
        nvs_close(handle);
    }
    // Apply only a confirmed save. Failure leaves the current route intact.
    if (result == ESP_OK)
        SetClockPorts(value);
    portENTER_CRITICAL(&route_mux);
    if (result == ESP_OK)
        route.active = route.saved = value;
    route.error = result;
    route.saving = false;
    portEXIT_CRITICAL(&route_mux);
}
VelocityStatus ReadVelocity() {
    portENTER_CRITICAL(&velocity_mux);
    auto snapshot = velocity_status;
    portEXIT_CRITICAL(&velocity_mux);
    return snapshot;
}
bool SaveVelocity(VelocityCurve curve) {
    if (!ValidCurve(curve))
        return false;
    portENTER_CRITICAL(&velocity_mux);
    const bool accepted = !velocity_status.saving;
    if (accepted) {
        requested_curve = curve;
        velocity_status.saving = true;
    }
    portEXIT_CRITICAL(&velocity_mux);
    return accepted;
}
void LoadVelocity() {
    uint8_t value = 0;
    auto result = nvs_flash_init();
    nvs_handle_t handle;
    if (result == ESP_OK)
        result = nvs_open("wavex_midi", NVS_READONLY, &handle);
    if (result == ESP_OK) {
        result = nvs_get_u8(handle, "velocity_v1", &value);
        nvs_close(handle);
    }
    if (result == ESP_ERR_NVS_NOT_FOUND)
        result = ESP_OK;
    if (result == ESP_OK && !ValidCurve(static_cast<VelocityCurve>(value)))
        result = ESP_ERR_INVALID_RESPONSE;
    if (result != ESP_OK)
        value = 0;
    const auto curve = static_cast<VelocityCurve>(value);
    active_curve.store(curve, std::memory_order_relaxed);
    portENTER_CRITICAL(&velocity_mux);
    velocity_status.active = velocity_status.saved = curve;
    velocity_status.error = result;
    velocity_status.saving = false;
    portEXIT_CRITICAL(&velocity_mux);
}
void ServiceVelocity() {
    portENTER_CRITICAL(&velocity_mux);
    const bool pending = velocity_status.saving;
    const auto curve = requested_curve;
    portEXIT_CRITICAL(&velocity_mux);
    if (!pending)
        return;
    auto result = nvs_flash_init();
    nvs_handle_t handle;
    if (result == ESP_OK)
        result = nvs_open("wavex_midi", NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_u8(handle, "velocity_v1", static_cast<uint8_t>(curve));
        if (result == ESP_OK)
            result = nvs_commit(handle);
        nvs_close(handle);
    }
    if (result == ESP_OK)
        active_curve.store(curve, std::memory_order_relaxed);
    portENTER_CRITICAL(&velocity_mux);
    if (result == ESP_OK)
        velocity_status.active = velocity_status.saved = curve;
    velocity_status.error = result;
    velocity_status.saving = false;
    portEXIT_CRITICAL(&velocity_mux);
}
uint8_t MapInputVelocity(uint8_t velocity) {
    // Preserve note-on-zero release semantics, and leave malformed MIDI for
    // admission validation rather than turning it into a valid press.
    if (!velocity || velocity > 127)
        return velocity;
    const unsigned v = velocity;
    switch (active_curve.load(std::memory_order_relaxed)) {
        case VelocityCurve::Soft:
            return 127 - ((127 - v) * (127 - v) + 63) / 127;
        case VelocityCurve::Hard: {
            const unsigned scaled = (v * v + 63) / 127;
            return scaled ? scaled : 1;
        }
        case VelocityCurve::Fixed100:
            return 100;
        case VelocityCurve::Linear:
            return velocity;
    }
    return velocity;
}
}  // namespace wavex_midi
