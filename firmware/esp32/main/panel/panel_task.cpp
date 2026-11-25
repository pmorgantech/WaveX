#include "panel_task.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_backend.h"
#include "panel/pot_service.h"
#include "panel_spi.h"
#include "pcnt_task.h"

#include <algorithm>
#include <atomic>
namespace wavex_panel {
namespace {
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
wavex_ui::PanelLedFrame published;
uint32_t published_at = 0;
Status status;
std::atomic<TaskHandle_t> task{nullptr};
uint32_t nowMs() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}
void run(void*) {
    // Start publishes the handle before the worker may finish.
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const auto& backend = SelectedLedBackend();
    InitPots();
    Status local;
    bool attempted = false;
    uint32_t checked_at = nowMs() - 20, attempted_at = 0;
    int64_t window_start = esp_timer_get_time(), window_busy = 0;
    for (;;) {
        const int64_t pass_start = esp_timer_get_time();
        pcnt_poll();
        const int64_t pots_start = esp_timer_get_time();
        ServicePots(static_cast<uint32_t>(pots_start / 1000));
        local.max_pots_us =
            std::max(local.max_pots_us, static_cast<uint32_t>(esp_timer_get_time() - pots_start));
        const uint32_t now = nowMs();
        if (static_cast<uint32_t>(now - checked_at) >= 20) {
            checked_at = now;
            wavex_ui::PanelLedFrame next;
            uint32_t heartbeat;
            portENTER_CRITICAL(&mux);
            next = published;
            heartbeat = published_at;
            portEXIT_CRITICAL(&mux);
            next = wavex_ui::FreshPanelLedFrame(next, nowMs(), heartbeat);
            // Init errors are retried at most once per second. A disabled or
            // deliberately stubbed backend leaves the encoder service alive.
            if (!local.ready && (!attempted || now - attempted_at >= 1000)) {
                attempted = true;
                attempted_at = now;
                const esp_err_t result = backend.init();
                local.ready = result == ESP_OK;
                local.applied = false;
                if (!local.ready) {
                    ++local.errors;
                    if (local.errors == 1)
                        ESP_LOGW(
                            "PANEL", "%s unavailable: %s", backend.name, esp_err_to_name(result));
                }
            }
            if (local.ready && (!local.applied || next != local.frame)) {
                if (backend.write(next) == ESP_OK) {
                    local.frame = next;
                    local.applied = true;
                    ++local.writes;
                } else {
                    ++local.errors;
                    local.applied = local.ready = false;
                    backend.shutdown();  // blank before retry; never advertise stale success
                    attempted_at = now;
                }
            }
            portENTER_CRITICAL(&mux);
            status = local;
            portEXIT_CRITICAL(&mux);
        }
        const int64_t pass_end = esp_timer_get_time();
        local.max_pass_us =
            std::max(local.max_pass_us, static_cast<uint32_t>(pass_end - pass_start));
        window_busy += pass_end - pass_start;
        if (pass_end - window_start >= 1000000) {
            local.load_permille =
                static_cast<uint32_t>(window_busy * 1000 / (pass_end - window_start));
            window_start = pass_end;
            window_busy = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}
}  // namespace
esp_err_t Start() {
    if (task.load())
        return ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&mux);
    published = {};
    published_at = 0;
    status = {};
    portEXIT_CRITICAL(&mux);
    TaskHandle_t handle = nullptr;
    if (xTaskCreate(run, "panel_task", 4096, nullptr, 5, &handle) != pdPASS)
        return ESP_ERR_NO_MEM;
    task.store(handle);
    xTaskNotifyGive(handle);
    return ESP_OK;
}
void Publish(const wavex_ui::PanelLedFrame& frame, uint32_t now_ms) {
    portENTER_CRITICAL(&mux);
    published = frame;
    published_at = now_ms;
    portEXIT_CRITICAL(&mux);
}
Status ReadStatus() {
    portENTER_CRITICAL(&mux);
    const Status result = status;
    portEXIT_CRITICAL(&mux);
    return result;
}
const char* BackendName() {
    return SelectedLedBackend().name;
}
}  // namespace wavex_panel
