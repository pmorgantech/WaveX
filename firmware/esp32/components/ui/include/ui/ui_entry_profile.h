#pragma once

#include "config/hardware_config.h"
#include "ui/ui_page.h"

#if WAVEX_UI_LATENCY_PROFILE_ENABLED
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

namespace wavex_ui {

// Serialized by the LVGL port lock. Nested tab entry belongs to its outer
// navigation; multiple switches before a refresh are measured together.
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
inline int64_t page_transition_started_us = 0;
#endif
inline void beginPageTransitionProfile() {
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    if (!page_transition_started_us)
        page_transition_started_us = esp_timer_get_time();
#endif
}

// Called under the LVGL port lock, exactly where the owner entered its page.
// Measures construction only, not later layout/render/scanout. A tab host's
// navigation record includes its child record; those times must not be summed.
inline void enterPageProfiled(UIPage& page, lv_obj_t* parent, const char* scope) {
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    const int64_t begin = esp_timer_get_time();
#else
    (void)scope;
#endif
    page.onEnter(parent);
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    const int64_t elapsed = esp_timer_get_time() - begin;
    ESP_LOGI("UI_ENTRY",
             "scope=%s page=%s us=%lld internal=%zu psram=%zu stack=%u task=%s",
             scope,
             page.name(),
             static_cast<long long>(elapsed),
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
             pcTaskGetName(nullptr));
#endif
}

}  // namespace wavex_ui
