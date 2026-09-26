#include "display_settings_store.h"

#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace wavex_display {
namespace {
portMUX_TYPE mutex = portMUX_INITIALIZER_UNLOCKED;
SettingsStatus status;
uint8_t requested = 100;
constexpr char kNamespace[] = "wavex_display";
constexpr char kBrightness[] = "brightness_v1";
}  // namespace

void LoadSettings() {
    uint8_t value = 100;
    esp_err_t result = nvs_flash_init();
    nvs_handle_t handle;
    if (result == ESP_OK)
        result = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (result == ESP_OK) {
        result = nvs_get_u8(handle, kBrightness, &value);
        nvs_close(handle);
    }
    if (result == ESP_ERR_NVS_NOT_FOUND)
        result = ESP_OK;
    if (result == ESP_OK && (value < 10 || value > 100))
        result = ESP_ERR_INVALID_RESPONSE;
    if (result != ESP_OK)
        value = 100;
    portENTER_CRITICAL(&mutex);
    status.saved_brightness = value;
    status.error = result;
    portEXIT_CRITICAL(&mutex);
}

SettingsStatus ReadSettings() {
    portENTER_CRITICAL(&mutex);
    const auto result = status;
    portEXIT_CRITICAL(&mutex);
    return result;
}

bool SaveBrightness(uint8_t brightness) {
    if (brightness < 10 || brightness > 100)
        return false;
    portENTER_CRITICAL(&mutex);
    const bool accepted = !status.saving;
    if (accepted) {
        requested = brightness;
        status.saving = true;
    }
    portEXIT_CRITICAL(&mutex);
    return accepted;
}

void ServiceSettings() {
    portENTER_CRITICAL(&mutex);
    const bool pending = status.saving;
    const uint8_t value = requested;
    portEXIT_CRITICAL(&mutex);
    if (!pending)
        return;
    // NVS is shared with panel calibration and USB mode; never erase it on failure.
    esp_err_t result = nvs_flash_init();
    nvs_handle_t handle;
    if (result == ESP_OK)
        result = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_u8(handle, kBrightness, value);
        if (result == ESP_OK)
            result = nvs_commit(handle);
        nvs_close(handle);
    }
    portENTER_CRITICAL(&mutex);
    if (result == ESP_OK)
        status.saved_brightness = value;
    status.error = result;
    status.saving = false;
    portEXIT_CRITICAL(&mutex);
}
}  // namespace wavex_display
