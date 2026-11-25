#pragma once
#include "esp_err.h"
#include "ui/panel/panel_led_frame.h"
namespace wavex_panel {
struct Status {
    bool ready = false;
    bool applied = false;
    uint32_t errors = 0, writes = 0;
    wavex_ui::PanelLedFrame frame;
    // Loop load for the console's PANEL verb. Measured as wall time from the
    // start of a pass to its delay, so preemption by higher-priority tasks is
    // included: an upper bound on the worker's CPU share.
    uint32_t load_permille = 0;  // busy share of the last whole 1 s window
    uint32_t max_pass_us = 0;    // longest pass since boot (encoders, pots, LEDs)
    uint32_t max_pots_us = 0;    // longest ServicePots() since boot (incl. NVS commits)
};
// Starts the panel worker (encoders, pots, LEDs). It runs for the
// application's lifetime.
esp_err_t Start();
// Value copies only: neither caller shares storage with the worker or DMA.
void Publish(const wavex_ui::PanelLedFrame& frame, uint32_t now_ms);
Status ReadStatus();
const char* BackendName();
}  // namespace wavex_panel
