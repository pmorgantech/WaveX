#include "ui/rotated_scanout.h"

#include "../styles/ui_theme.h"
#include "config/hardware_config.h"
#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "ui/scanout_plan.h"

#include <atomic>

namespace wavex_ui {
namespace {
// Internal static storage: the ISR never touches PSRAM, LVGL or PPA state.
struct Scanout {
    esp_lcd_panel_handle_t panel = nullptr;
    lv_display_t* display = nullptr;
    ppa_client_handle_t ppa = nullptr;
    void* native[2]{};
    void* landscape = nullptr;
    uint32_t width = 0, height = 0, bytes = 0;
    ScanoutPlan plan{};
    ScanoutMetrics metrics{};
    std::atomic<uint32_t> completed{0};
    StaticSemaphore_t semaphore_storage{};
    SemaphoreHandle_t completion = nullptr;
};
DRAM_ATTR Scanout state;
static_assert(std::atomic<uint32_t>::is_always_lock_free);

bool IRAM_ATTR frameComplete(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) {
    state.completed.fetch_add(1, std::memory_order_release);
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(state.completion, &wake);
    return wake == pdTRUE;
}

int64_t profileNow() {
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    return esp_timer_get_time();
#else
    return 0;
#endif
}

esp_err_t transfer(const void* source, void* dest, ScanoutRect area, bool rotate) {
    const auto target = rotate ? area.rotate90(static_cast<int32_t>(state.width)) : area;
    ppa_srm_oper_config_t op{};
    op.in.buffer = source;
    op.in.pic_w = rotate ? state.width : state.height;
    op.in.pic_h = rotate ? state.height : state.width;
    op.in.block_w = static_cast<uint32_t>(area.x2 - area.x1 + 1);
    op.in.block_h = static_cast<uint32_t>(area.y2 - area.y1 + 1);
    op.in.block_offset_x = static_cast<uint32_t>(area.x1);
    op.in.block_offset_y = static_cast<uint32_t>(area.y1);
    op.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    op.out.buffer = dest;
    op.out.buffer_size = state.bytes;
    op.out.pic_w = state.height;
    op.out.pic_h = state.width;
    op.out.block_offset_x = static_cast<uint32_t>(target.x1);
    op.out.block_offset_y = static_cast<uint32_t>(target.y1);
    op.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    op.rotation_angle = rotate ? PPA_SRM_ROTATION_ANGLE_90 : PPA_SRM_ROTATION_ANGLE_0;
    op.scale_x = op.scale_y = 1.0f;
    op.mode = PPA_TRANS_MODE_BLOCKING;
    // IDF synchronizes the input rows C2M and invalidates output rows before
    // DMA. Native buffers are DMA-only: no dirty CPU lines can be discarded.
    return ppa_do_scale_rotate_mirror(state.ppa, &op);
}

esp_err_t present() {
    const auto native_dirty = state.plan.dirty.rotate90(static_cast<int32_t>(state.width));
    ESP_RETURN_ON_ERROR(esp_lcd_panel_draw_bitmap(state.panel,
                                                  0,
                                                  native_dirty.y1,
                                                  static_cast<int>(state.height),
                                                  native_dirty.y2 + 1,
                                                  state.native[state.plan.back()]),
                        "Scanout",
                        "submit");
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const uint32_t submitted = state.completed.load(std::memory_order_acquire);
    const TickType_t begin = xTaskGetTickCount();
    const TickType_t timeout = pdMS_TO_TICKS(100);
    while (!ScanoutPlan::retired(submitted, state.completed.load(std::memory_order_acquire))) {
        const TickType_t elapsed = xTaskGetTickCount() - begin;
        if (elapsed >= timeout)
            return ESP_ERR_TIMEOUT;
        xSemaphoreTake(state.completion, timeout - elapsed);
    }
    return ESP_OK;
}

void flush(lv_display_t* display, const lv_area_t* area, uint8_t*) {
    ESP_ERROR_CHECK(lv_display_get_rotation(display) == LV_DISPLAY_ROTATION_90
                        ? ESP_OK
                        : ESP_ERR_NOT_SUPPORTED);
    ESP_ERROR_CHECK(area->x1 >= 0 && area->y1 >= 0 && area->x2 < static_cast<int>(state.width) &&
                            area->y2 < static_cast<int>(state.height)
                        ? ESP_OK
                        : ESP_ERR_INVALID_ARG);
    state.plan.dirty.include({area->x1, area->y1, area->x2, area->y2});
    if (lv_display_flush_is_last(display)) {
        int64_t begin = profileNow();
        if (state.plan.needsRepair()) {
            const auto repair =
                state.plan.previous_dirty.rotate90(static_cast<int32_t>(state.width));
            ESP_ERROR_CHECK(transfer(
                state.native[state.plan.front], state.native[state.plan.back()], repair, false));
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
            state.metrics.repaired_pixels += repair.pixels();
#endif
        }
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
        state.metrics.repair_us += profileNow() - begin;
#endif
        begin = profileNow();
        const auto rotation = state.plan.rotationArea();
        ESP_ERROR_CHECK(transfer(state.landscape, state.native[state.plan.back()], rotation, true));
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
        state.metrics.rotate_us += profileNow() - begin;
        state.metrics.rotated_pixels += rotation.pixels();
#endif
        begin = profileNow();
        // Fail closed on an uncertain handoff: never reuse a possibly active
        // buffer after a timeout. ESP_ERROR_CHECK restarts rather than tearing.
        ESP_ERROR_CHECK(present());
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
        state.metrics.present_us += profileNow() - begin;
        ++state.metrics.frames;
#else
        (void)begin;
#endif
        state.plan.presented();
    }
    lv_display_flush_ready(display);
}

void wake(lv_event_t*) {
    lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, nullptr);
}
void release(lv_event_t*) {
    esp_lcd_dpi_panel_event_callbacks_t callbacks{};
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(state.panel, &callbacks, nullptr));
    ESP_ERROR_CHECK(ppa_unregister_client(state.ppa));
    heap_caps_free(state.landscape);
    state.landscape = nullptr;
    state.ppa = nullptr;
    state.display = nullptr;
    // BSP owns panel/framebuffers. Static ISR semaphore survives teardown.
}

lv_display_t* create(const lvgl_port_display_cfg_t* config) {
    static_assert(CONFIG_BSP_LCD_DPI_BUFFER_NUMS == 2, "Scanout requires two native framebuffers");
    if (state.display || state.panel == config->panel_handle ||
        config->color_format != LV_COLOR_FORMAT_RGB565 || config->flags.swap_bytes ||
        config->hres != UI_SCREEN_HEIGHT || config->vres != UI_SCREEN_WIDTH)
        return nullptr;
    state.panel = config->panel_handle;
    state.width = config->vres;
    state.height = config->hres;
    state.bytes = state.width * state.height * 2;
    state.plan = {};
    state.metrics = {};
    ESP_ERROR_CHECK(
        esp_lcd_dpi_panel_get_frame_buffer(state.panel, 2, &state.native[0], &state.native[1]));
    for (auto* buffer: state.native) {
        ESP_ERROR_CHECK(reinterpret_cast<uintptr_t>(buffer) % CONFIG_CACHE_L2_CACHE_LINE_SIZE == 0
                            ? ESP_OK
                            : ESP_ERR_INVALID_STATE);
    }
    if (!state.completion)
        state.completion = xSemaphoreCreateBinaryStatic(&state.semaphore_storage);
    state.landscape = heap_caps_aligned_calloc(
        CONFIG_CACHE_L2_CACHE_LINE_SIZE, 1, state.bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!state.landscape)
        return nullptr;
    ppa_client_config_t ppa{};
    ppa.oper_type = PPA_OPERATION_SRM;
    const auto result = ppa_register_client(&ppa, &state.ppa);
    if (result != ESP_OK) {
        heap_caps_free(state.landscape);
        state.landscape = nullptr;
        return nullptr;
    }
    state.display = lv_display_create(config->hres, config->vres);
    if (!state.display) {
        ppa_unregister_client(state.ppa);
        heap_caps_free(state.landscape);
        state.ppa = nullptr;
        state.landscape = nullptr;
        return nullptr;
    }
    lv_display_set_color_format(state.display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_rotation(state.display, LV_DISPLAY_ROTATION_90);
    lv_display_set_buffers(
        state.display, state.landscape, nullptr, state.bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
    // Same-image 1/4/16/32-tile comparison: 16 bounded the full-page
    // software working set best. Small damage still uses one tile.
    lv_display_set_tile_cnt(state.display, 16);
    lv_display_set_flush_cb(state.display, flush);
    lv_display_add_event_cb(state.display, wake, LV_EVENT_INVALIDATE_AREA, nullptr);
    lv_display_add_event_cb(state.display, wake, LV_EVENT_REFR_REQUEST, nullptr);
    lv_display_add_event_cb(state.display, release, LV_EVENT_DELETE, nullptr);
    esp_lcd_dpi_panel_event_callbacks_t callbacks{};
    callbacks.on_frame_buf_complete = frameComplete;
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(state.panel, &callbacks, nullptr));
    ESP_LOGI("Scanout", "landscape direct image + two native buffers; frame-complete handoff");
    return state.display;
}
}  // namespace
esp_lcd_panel_handle_t scanoutPanel() {
    return state.panel;
}
ScanoutMetrics scanoutMetrics() {
    return state.metrics;
}
void resetScanoutMetrics() {
    state.metrics = {};
}
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
uint32_t scanoutMismatchCount() {
    if (!state.display)
        return UINT32_MAX;
    const auto* front = static_cast<const uint16_t*>(state.native[state.plan.front]);
    const auto* image = static_cast<const uint16_t*>(state.landscape);
    ESP_ERROR_CHECK(
        esp_cache_msync(const_cast<uint16_t*>(front), state.bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C));
    uint32_t mismatches = 0;
    for (uint32_t y = 0; y < state.width; ++y)
        for (uint32_t x = 0; x < state.height; ++x)
            if (front[y * state.height + x] != image[x * state.width + state.width - 1 - y])
                ++mismatches;
    return mismatches;
}
#endif
}  // namespace wavex_ui

extern "C" lv_display_t* __real_lvgl_port_add_disp_dsi(const lvgl_port_display_cfg_t*,
                                                       const lvgl_port_display_dsi_cfg_t*);
extern "C" lv_display_t* __wrap_lvgl_port_add_disp_dsi(const lvgl_port_display_cfg_t* config,
                                                       const lvgl_port_display_dsi_cfg_t* dsi) {
#if WAVEX_DISPLAY_FRAME_HANDOFF_ENABLED
    (void)dsi;
    if (!config)
        return nullptr;
    lvgl_port_lock(0);
    auto* display = wavex_ui::create(config);
    lvgl_port_unlock();
    return display;
#else
    if (config)
        wavex_ui::state.panel = config->panel_handle;
    return __real_lvgl_port_add_disp_dsi(config, dsi);
#endif
}

extern "C" esp_err_t __real_lvgl_port_remove_disp(lv_display_t*);
extern "C" esp_err_t __wrap_lvgl_port_remove_disp(lv_display_t* display) {
    lvgl_port_lock(0);
    if (display && display == wavex_ui::state.display) {
        lv_display_delete(display);
        lvgl_port_unlock();
        return ESP_OK;
    }
    lvgl_port_unlock();
    return __real_lvgl_port_remove_disp(display);
}
