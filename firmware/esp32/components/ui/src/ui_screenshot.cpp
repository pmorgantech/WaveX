#include "ui/ui_screenshot.h"

#if WAVEX_ESP_SCREENSHOT_DEBUG

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "ui/ui_screenshot_stream.h"

#include <atomic>

namespace {

const char* TAG = "UI_SCREENSHOT";
enum class State : uint8_t {
    Idle,
    Requested,  // token seen; UI task should capture on next poll
    Captured,   // buffer ready; listener task prints and frees it
    Failed,
};

// atomic with release/acquire, not volatile: wavex_screenshot_poll() (UI task)
// fills s_pixels/s_w/s_h/s_stride and only then publishes Captured; the
// listener task must not observe Captured before those writes are visible.
// volatile guarantees neither the ordering nor the cross-core visibility this
// handoff needs (docs/esp32p4_coding_guide.md SS9).
std::atomic<State> s_state{State::Idle};

lv_draw_buf_t s_buf;
uint8_t* s_pixels = nullptr;  // PSRAM, aligned; valid in Captured state
uint32_t s_w = 0, s_h = 0, s_stride = 0;

// ---------------------------------------------------------------------------
// Dump path (console task context; UI task is NOT blocked by this)
// ---------------------------------------------------------------------------

// RLE: (count u8 >= 1, pixel u16 LE) pairs, row-major over w*h logical pixels
// (stride padding excluded). Flat UI compresses 30-100x, which is what makes
// a 115200-baud dump take seconds instead of minutes.
size_t rle_encode(uint8_t* dst, size_t cap) {
    size_t out = 0;
    for (uint32_t y = 0; y < s_h; y++) {
        const uint16_t* row = reinterpret_cast<const uint16_t*>(s_pixels + y * s_stride);
        uint32_t x = 0;
        while (x < s_w) {
            uint16_t px = row[x];
            uint32_t run = 1;
            while (x + run < s_w && row[x + run] == px && run < 255) {
                run++;
            }
            if (out + 3 > cap) {
                return 0;  // cannot happen with the sizing below; hard fail if it does
            }
            dst[out++] = static_cast<uint8_t>(run);
            dst[out++] = static_cast<uint8_t>(px & 0xFF);
            dst[out++] = static_cast<uint8_t>(px >> 8);
            x += run;
        }
    }
    return out;
}

void dump_and_release(WavexScreenshotWriteLine write_line) {
    // Worst-case RLE is 3 bytes per pixel (all runs of 1) - by construction
    // it cannot exceed that, so this allocation makes rle_encode total.
    const size_t cap = static_cast<size_t>(s_w) * s_h * 3;
    uint8_t* rle = static_cast<uint8_t*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
    if (!rle) {
        write_line("=== WAVEX SCREENSHOT ERROR rle-alloc ===");
        return;
    }
    const size_t rle_len = rle_encode(rle, cap);
    if (rle_len == 0) {
        heap_caps_free(rle);
        write_line("=== WAVEX SCREENSHOT ERROR rle-overflow ===");
        return;
    }
    const uint32_t crc = esp_rom_crc32_le(0, rle, rle_len);
    const bool sent =
        wavex_ui::WriteScreenshotFrame(rle, rle_len, s_w, s_h, crc, [write_line](const char* line) {
            if (!write_line(line))
                return false;
            // Preserve pacing without holding the UI or stdout lock between
            // lines. The console sink owns bounded TX backpressure.
            vTaskDelay(1);
            return true;
        });
    if (!sent) {
        // One best-effort error, no replay or successful END after data loss.
        write_line("=== WAVEX SCREENSHOT ERROR transport ===");
    }
    heap_caps_free(rle);
}

}  // namespace

bool wavex_screenshot_request() {
    State expected = State::Idle;
    if (!s_state.compare_exchange_strong(expected, State::Requested)) {
        return false;
    }
    ESP_LOGI(TAG, "Screenshot requested");
    return true;
}

bool wavex_screenshot_service(WavexScreenshotWriteLine write_line) {
    if (s_state == State::Captured) {
        dump_and_release(write_line);
        heap_caps_free(s_pixels);
        s_pixels = nullptr;
        s_state = State::Idle;
        return true;
    }
    if (s_state == State::Failed) {
        write_line("=== WAVEX SCREENSHOT ERROR capture ===");
        s_state = State::Idle;
        return true;
    }
    return false;
}

void wavex_screenshot_poll() {
    if (s_state != State::Requested) {
        return;
    }

    // Capture under the LVGL lock, in the UI task - the only context allowed
    // to touch LVGL. The expensive part (the serial dump) happens in the
    // listener task afterwards, so the UI stalls only for the render
    // (tens of milliseconds), not for the seconds of printing.
    lvgl_port_lock(portMAX_DELAY);
    lv_obj_t* scr = lv_screen_active();
    s_w = static_cast<uint32_t>(lv_obj_get_width(scr));
    s_h = static_cast<uint32_t>(lv_obj_get_height(scr));
    s_stride = lv_draw_buf_width_to_stride(s_w, LV_COLOR_FORMAT_RGB565);

    const size_t size = static_cast<size_t>(s_stride) * s_h;
    s_pixels = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, size, MALLOC_CAP_SPIRAM));
    if (!s_pixels) {
        lvgl_port_unlock();
        ESP_LOGW(TAG, "PSRAM alloc failed (%u bytes)", static_cast<unsigned>(size));
        s_state = State::Failed;
        return;
    }
    lv_draw_buf_init(&s_buf, s_w, s_h, LV_COLOR_FORMAT_RGB565, s_stride, s_pixels, size);

    const lv_result_t res = lv_snapshot_take_to_draw_buf(scr, LV_COLOR_FORMAT_RGB565, &s_buf);
    lvgl_port_unlock();

    if (res != LV_RESULT_OK) {
        heap_caps_free(s_pixels);
        s_pixels = nullptr;
        ESP_LOGW(TAG, "lv_snapshot_take_to_draw_buf failed");
        s_state = State::Failed;
        return;
    }
    s_state = State::Captured;
}

#endif  // WAVEX_ESP_SCREENSHOT_DEBUG
