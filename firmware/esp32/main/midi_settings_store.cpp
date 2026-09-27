#include "midi_settings_store.h"

#include "freertos/FreeRTOS.h"
#include "midi_out.h"
#include "nvs.h"
#include "nvs_flash.h"
namespace wavex_midi {
namespace {
portMUX_TYPE route_mux = portMUX_INITIALIZER_UNLOCKED;
ClockRouteStatus route;
uint8_t requested = kBoth;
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
}  // namespace wavex_midi
