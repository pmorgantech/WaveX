#pragma once
#include "esp_err.h"
#include "ui/panel/panel_led_frame.h"
namespace wavex_panel {
struct Status {
    bool ready = false;
    bool applied = false;
    uint32_t errors = 0, writes = 0;
    wavex_ui::PanelLedFrame frame;
};
// Starts the panel worker (encoders, pots, LEDs). It runs for the
// application's lifetime.
esp_err_t Start();
// Value copies only: neither caller shares storage with the worker or DMA.
void Publish(const wavex_ui::PanelLedFrame& frame, uint32_t now_ms);
Status ReadStatus();
const char* BackendName();
}  // namespace wavex_panel
