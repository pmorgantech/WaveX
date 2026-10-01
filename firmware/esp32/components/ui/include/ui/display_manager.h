#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_types.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "ui/backlight_state.h"

#include <atomic>
#include <cstdint>

namespace wavex_ui {

/// Owns the LCD panel handle and the LVGL display it drives. Does not own
/// touch input or the LVGL tick - see the note on panel_handle_/display_
/// below for why those live elsewhere.
class DisplayManager {
   public:
    static DisplayManager& instance();

    esp_err_t init();
    void deinit();

    lv_display_t* display() const { return display_; }

    esp_err_t panelHandle(esp_lcd_panel_handle_t* out);

    /// Publishes the normal (awake) level; no hardware I/O in the caller.
    /// The service owner retries failed writes and restores this level on wake.
    esp_err_t requestBrightness(uint8_t percent);
    esp_err_t brightnessError() const { return brightness_error_.load(std::memory_order_acquire); }

    /// Safe from the LVGL input task and the UI task: records activity only.
    /// The UI task performs the I2C backlight write in serviceScreenBlanker().
    void noteUserActivity();

    /// UI-task service point for the five-minute blank/wake policy.
    void serviceScreenBlanker();
    // UI task only, after serviceScreenBlanker().
    bool screenBlanked() const { return backlight_.blanked(); }

   private:
    DisplayManager() = default;

    esp_err_t initLvglDisplay();
    static void touchActivityEventCb(lv_event_t* event);
    static uint32_t nowMs();

    // No touch handle or tick timer here: the BSP creates the GT911 driver,
    // MultiTouchInput registers its pointers, and esp_lvgl_port runs the tick.
    // Owning either here previously meant a second driver on the controller
    // and a doubled tick.
    esp_lcd_panel_handle_t panel_handle_ = nullptr;
    lv_display_t* display_ = nullptr;
    BacklightState backlight_;
    std::atomic<uint32_t> activity_ms_{0};
    std::atomic<uint8_t> requested_brightness_{100};
    std::atomic<esp_err_t> brightness_error_{ESP_OK};
};

}  // namespace wavex_ui
