#pragma once
#include "config/hardware_config.h"
#include "esp_lcd_types.h"

#include <cstdint>
namespace wavex_ui {
esp_lcd_panel_handle_t scanoutPanel();
struct ScanoutMetrics {
    uint64_t rotate_us = 0, repair_us = 0, present_us = 0;
    uint64_t rotated_pixels = 0, repaired_pixels = 0;
    uint32_t frames = 0;
};
// LVGL lock required; counters are enabled only in profiling builds.
ScanoutMetrics scanoutMetrics();
void resetScanoutMetrics();
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
uint32_t scanoutMismatchCount();  // compares actual front buffer, under LVGL lock
#endif
}  // namespace wavex_ui
