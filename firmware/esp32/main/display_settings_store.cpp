#include "display_settings_store.h"

#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace wavex_display {
namespace {
portMUX_TYPE mutex = portMUX_INITIALIZER_UNLOCKED;
SettingsStatus status;
uint16_t requested = (5u << 8) | 100u;
constexpr char kNamespace[] = "wavex_display";
constexpr char kBrightness[] = "brightness_v1";
constexpr char kDisplay[] = "display_v2";
}  // namespace

void LoadSettings() {
    uint16_t value = (5u << 8) | 100u;
    esp_err_t result = nvs_flash_init();
    nvs_handle_t handle;
    if (result == ESP_OK)
        result = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (result == ESP_OK) {
        result = nvs_get_u16(handle, kDisplay, &value);
        if (result == ESP_ERR_NVS_NOT_FOUND) {
            uint8_t legacy = 100;
            result = nvs_get_u8(handle, kBrightness, &legacy);
            value = static_cast<uint16_t>((5u << 8) | legacy);
        }
        nvs_close(handle);
    }
    if (result == ESP_ERR_NVS_NOT_FOUND)
        result = ESP_OK;
    if (result == ESP_OK && ((value & 255u) < 10 || (value & 255u) > 100 ||
                             !ValidBlankMinutes(static_cast<uint8_t>(value >> 8))))
        result = ESP_ERR_INVALID_RESPONSE;
    if (result != ESP_OK)
        value = (5u << 8) | 100u;
    portENTER_CRITICAL(&mutex);
    status.saved_brightness = static_cast<uint8_t>(value);
    status.saved_blank_minutes = static_cast<uint8_t>(value >> 8);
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
    return SaveDisplay(brightness, ReadSettings().saved_blank_minutes);
}
bool SaveDisplay(uint8_t brightness, uint8_t blank_minutes) {
    if (brightness < 10 || brightness > 100 || !ValidBlankMinutes(blank_minutes))
        return false;
    portENTER_CRITICAL(&mutex);
    const bool accepted = !status.saving;
    if (accepted) {
        requested = static_cast<uint16_t>((uint16_t{blank_minutes} << 8) | brightness);
        status.saving = true;
    }
    portEXIT_CRITICAL(&mutex);
    return accepted;
}

void ServiceSettings() {
    portENTER_CRITICAL(&mutex);
    const bool pending = status.saving;
    const uint16_t value = requested;
    portEXIT_CRITICAL(&mutex);
    if (!pending)
        return;
    // NVS is shared with panel calibration and USB mode; never erase it on failure.
    esp_err_t result = nvs_flash_init();
    nvs_handle_t handle;
    if (result == ESP_OK)
        result = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_u16(handle, kDisplay, value);
        if (result == ESP_OK)
            result = nvs_commit(handle);
        nvs_close(handle);
    }
    portENTER_CRITICAL(&mutex);
    if (result == ESP_OK) {
        status.saved_brightness = static_cast<uint8_t>(value);
        status.saved_blank_minutes = static_cast<uint8_t>(value >> 8);
    }
    status.error = result;
    status.saving = false;
    portEXIT_CRITICAL(&mutex);
}
}  // namespace wavex_display
