#include "comm/value_queue.h"

#include <new>
/**
 * @file file_browser.cpp
 * @brief File Browser Component Implementation
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../styles/ui_theme.h"
#include "comm/i_comm_interface.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "file_browser.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "inter_mcu.h"
#include "lvgl.h"
#include "spi_protocol/protocol.h"

#include <cstdio>
// Mark UI content changes so the main UI task triggers a refresh
#ifndef WAVEX_TEST_BUILD
#include "ui/ui_api.h"
#else
#include "../../../tests/mocks/esp32_mocks.h"
#endif

using namespace WaveX::Protocol;

// LVGL includes for thread safety
#include "esp_lvgl_port.h"

// NOTE: LVGL locks are handled by UI task loop - all UI updates use deferred update pattern

static const char* TAG = "FILE_BROWSER";

// ---------------------------------------------------------------------------
// Row rendering (WaveX UI v2, design 2d)
// ---------------------------------------------------------------------------
// One place, called from all three row-building sites. A row is 56px with a
// 10px radius; selection is a left accent bar plus a lifted fill, not a full
// ring, so restyling a row never has to touch its neighbours.

#define FB_ROW_H 56
#define FB_ROW_RADIUS 10
#define FB_ACCENT_BAR_W 4
#define FB_BREADCRUMB_H 44
#define FB_DURATION_COL_W 64

// Rows that are not file entries (the spinner, "No files found") carry this in
// their user_data so a tap on one is ignored rather than resolving to entry 0,
// which is what an unset user_data would look like.
static constexpr uint32_t FB_ROW_NOT_AN_ENTRY = UINT32_MAX;

// A spinner row pinned at the end of the list while a page is in flight
// (design 1b). Deliberately not the modal busy overlay: pagination must not
// block the list, and the rows already fetched stay usable while it loads.
static void fb_show_loading_row(wavex_file_browser_t* browser, bool show) {
    if (!browser || !browser->list) {
        return;
    }
    if (!show) {
        if (browser->loading_row && lv_obj_is_valid(browser->loading_row)) {
            lv_obj_del(browser->loading_row);
        }
        browser->loading_row = nullptr;
        return;
    }
    if (browser->loading_row && lv_obj_is_valid(browser->loading_row)) {
        lv_obj_move_foreground(browser->loading_row);
        return;  // already up
    }
    lv_obj_t* row = lv_obj_create(browser->list);
    lv_obj_set_user_data(row, (void*)(uintptr_t)FB_ROW_NOT_AN_ENTRY);
    lv_obj_set_size(row, lv_pct(100), FB_ROW_H);
    lv_obj_set_style_bg_color(row, UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* sp = lv_spinner_create(row);
    lv_obj_set_size(sp, 24, 24);
    lv_obj_align(sp, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_arc_color(sp, UI_COLOR_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);

    lv_obj_t* txt = lv_label_create(row);
    // "Loading...", not "Loading more...": the same row now also covers the
    // gap before the FIRST page of a fresh navigation arrives.
    lv_label_set_text(txt, "Loading...");
    lv_obj_set_style_text_font(txt, UI_FONT_SMALL, LV_PART_MAIN);
    lv_obj_set_style_text_color(txt, UI_COLOR_DIM, LV_PART_MAIN);
    lv_obj_align(txt, LV_ALIGN_LEFT_MID, 36, 0);

    browser->loading_row = row;
}

static void fb_format_duration(char* out, size_t n, uint32_t ms) {
    if (ms == 0) {
        out[0] = '\0';
        return;
    }
    const uint32_t total_s = ms / 1000;
    snprintf(out, n, "%lu:%02lu", (unsigned long)(total_s / 60), (unsigned long)(total_s % 60));
}

// "16b MO 44k": bits/channels/rate, the only fields FileEntryWire actually
// carries. Blank - never a guess - when the backend hasn't reported them
// (directories, and any file WAV metadata parsing left at zero).
static void fb_format_summary(char* out, size_t n, const wavex_file_entry_t* entry) {
    out[0] = '\0';
    if (!entry || entry->is_directory)
        return;
    if (!entry->bits_per_sample || !entry->channels || !entry->sample_rate)
        return;
    const char* ch = entry->channels == 1 ? "MO" : (entry->channels == 2 ? "ST" : "MC");
    snprintf(out,
             n,
             "%ub %s %luk",
             (unsigned)entry->bits_per_sample,
             ch,
             (unsigned long)(entry->sample_rate / 1000));
}

// Compare-before-set for a label's text. file_browser.cpp cannot call
// ui_controls.h's labelSet() (it is not part of this stub build - see
// firmware/esp32/tests/unit/ui/file_browser_test.cpp); this is the same
// dedupe, kept local.
static void fb_label_set(lv_obj_t* label, const char* text) {
    if (!label || !text)
        return;
    if (strcmp(lv_label_get_text(label), text) != 0)
        lv_label_set_text(label, text);
}

// Applies the row chrome: fill, the selected row's left accent bar, the name
// (FG, dim only for the ".." parent row), and the mono format/duration
// columns. `entry` may be null for placeholder rows ("No files found...").
static void fb_style_row(lv_obj_t* btn, const wavex_file_entry_t* entry, bool selected) {
    if (!btn) {
        return;
    }
    const bool is_parent = entry && strcmp(entry->name, "..") == 0;

    lv_obj_set_height(btn, FB_ROW_H);
    lv_obj_set_style_radius(btn, FB_ROW_RADIUS, LV_PART_MAIN);
    lv_obj_set_style_pad_left(btn, 14, LV_PART_MAIN);
    lv_obj_set_style_pad_right(btn, 16, LV_PART_MAIN);
    lv_obj_set_style_pad_column(btn, 12, LV_PART_MAIN);
    lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    // A lifted fill plus a left accent bar reads as "selected" without a
    // ring around every edge, so restyling a row never touches its
    // neighbours' shared border pixels.
    lv_obj_set_style_bg_color(btn, selected ? UI_COLOR_CARD_ALT : UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_side(
        btn, selected ? LV_BORDER_SIDE_LEFT : LV_BORDER_SIDE_NONE, LV_PART_MAIN);
    lv_obj_set_style_border_width(btn, selected ? FB_ACCENT_BAR_W : 0, LV_PART_MAIN);
    lv_obj_set_style_border_color(btn, UI_COLOR_ACCENT, LV_PART_MAIN);

    lv_obj_t* name_label = lv_obj_get_child(btn, 0);
    if (name_label) {
        lv_obj_set_style_text_font(name_label, UI_FONT_BODY, LV_PART_MAIN);
        lv_obj_set_style_text_color(
            name_label, is_parent ? UI_COLOR_DIM : UI_COLOR_FG, LV_PART_MAIN);
        if (entry) {
            if (is_parent) {
                fb_label_set(name_label, ".. Parent folder");
            } else if (entry->is_directory) {
                char dir_text[52];
                snprintf(dir_text, sizeof(dir_text), "%s/", entry->name);
                fb_label_set(name_label, dir_text);
            } else {
                fb_label_set(name_label, entry->name);
            }
        }
    }

    // Format and duration are always present (two more flex children after
    // the name), just blank for a directory/parent row or unknown metadata -
    // a stable child count keeps the index lookups below correct across
    // every restyle, not only the row's first build.
    char fmt[24];
    fb_format_summary(fmt, sizeof(fmt), entry);
    lv_obj_t* fmt_label = (lv_obj_get_child_cnt(btn) > 1) ? lv_obj_get_child(btn, 1) : nullptr;
    if (!fmt_label) {
        fmt_label = lv_label_create(btn);
        lv_obj_set_style_text_font(fmt_label, UI_FONT_MONO_MICRO, LV_PART_MAIN);
        lv_obj_set_style_text_color(fmt_label, UI_COLOR_DIMMER, LV_PART_MAIN);
    }
    fb_label_set(fmt_label, fmt);

    char dur[16] = "";
    if (entry && !entry->is_directory)
        fb_format_duration(dur, sizeof(dur), entry->duration_ms);
    lv_obj_t* dur_label = (lv_obj_get_child_cnt(btn) > 2) ? lv_obj_get_child(btn, 2) : nullptr;
    if (!dur_label) {
        dur_label = lv_label_create(btn);
        lv_obj_set_style_text_font(dur_label, UI_FONT_MONO_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(dur_label, UI_COLOR_DIM, LV_PART_MAIN);
        lv_obj_set_style_text_align(dur_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_set_width(dur_label, FB_DURATION_COL_W);
    }
    fb_label_set(dur_label, dur);
}

// ---------------------------------------------------------------------------
// Breadcrumb row (44px, above the list): "SD > Drums > Kicks" chips, plus a
// persistent "n / total" counter at the right.
// ---------------------------------------------------------------------------

// Chips are rebuilt only when the directory changes (i.e. only from a full
// listing rebuild - see update_file_browser_ui()), so this is not a per-tick
// cost. The root is always shown, labelled "SD" for the card it represents.
static void fb_rebuild_breadcrumb(wavex_file_browser_t* browser) {
    if (!browser || !browser->breadcrumb_chips)
        return;
    lv_obj_clean(browser->breadcrumb_chips);

    constexpr int kMaxSegments = 8;
    char segments[kMaxSegments][48];
    int segment_count = 0;
    // Manual split rather than strtok(_r): current_path is read-only here,
    // and this avoids relying on a POSIX reentrant-string extension in a
    // component that otherwise stays to the C/C++ standard library.
    const char* p = browser->current_path;
    if (*p == '/')
        ++p;
    while (*p && segment_count < kMaxSegments) {
        const char* start = p;
        while (*p && *p != '/')
            ++p;
        size_t len = static_cast<size_t>(p - start);
        if (len > 0) {
            if (len >= sizeof(segments[0]))
                len = sizeof(segments[0]) - 1;
            memcpy(segments[segment_count], start, len);
            segments[segment_count][len] = '\0';
            ++segment_count;
        }
        if (*p == '/')
            ++p;
    }

    const int total_chips = segment_count + 1;  // +1 for the "SD" root chip
    for (int i = 0; i < total_chips; ++i) {
        if (i > 0) {
            lv_obj_t* sep = lv_label_create(browser->breadcrumb_chips);
            lv_obj_set_style_text_font(sep, UI_FONT_SMALL, LV_PART_MAIN);
            lv_obj_set_style_text_color(sep, UI_COLOR_DIMMER, LV_PART_MAIN);
            lv_label_set_text(sep, ">");
        }
        const bool last = (i == total_chips - 1);
        lv_obj_t* chip = lv_obj_create(browser->breadcrumb_chips);
        lv_obj_remove_flag(chip, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(chip, UI_RADIUS_CHIP, LV_PART_MAIN);
        lv_obj_set_style_border_width(chip, 0, LV_PART_MAIN);
        lv_obj_set_style_bg_color(chip, last ? UI_COLOR_LINE : UI_COLOR_CARD_ALT, LV_PART_MAIN);
        lv_obj_set_style_pad_left(chip, 12, LV_PART_MAIN);
        lv_obj_set_style_pad_right(chip, 12, LV_PART_MAIN);
        lv_obj_set_width(chip, LV_SIZE_CONTENT);
        lv_obj_set_height(chip, FB_BREADCRUMB_H - 8);

        lv_obj_t* label = lv_label_create(chip);
        lv_obj_set_style_text_font(label, UI_FONT_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(label, last ? UI_COLOR_FG : UI_COLOR_DIM, LV_PART_MAIN);
        lv_label_set_text(label, i == 0 ? "SD" : segments[i - 1]);
        lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);
    }
}

// "n / total" in mono small, or "No SD card" when the card is absent - the
// existing listing counters (entry_count/selected_index), just drawn in the
// breadcrumb now instead of a separate status strip. Called after both a
// full rebuild and a selection-only move, since the position changes on
// every encoder step without the path doing so.
static void fb_update_counter(wavex_file_browser_t* browser) {
    if (!browser || !browser->breadcrumb_counter)
        return;
    char text[24];
    if (!browser->storage_mounted) {
        snprintf(text, sizeof(text), "No SD card");
    } else if (browser->entry_count == 0) {
        snprintf(text, sizeof(text), "0 / 0");
    } else {
        snprintf(text,
                 sizeof(text),
                 "%lu / %lu",
                 (unsigned long)(browser->selected_index + 1),
                 (unsigned long)browser->entry_count);
    }
    fb_label_set(browser->breadcrumb_counter, text);
}

struct BrowserInbox {
    struct Reply {
        size_t length = 0;
        uint8_t data[2048] = {};
    };
    WaveX::Comm::ValueQueue<Reply, 4> replies;
    WaveX::Comm::ValueQueue<bool, 4> storage;
};

// Browser instances are passed via user_data in callbacks - no global needed

static void file_list_event_cb(lv_event_t* e);
static bool refresh_file_list(wavex_file_browser_t* browser);
static bool parse_browse_response_with_pagination(const uint8_t* data,
                                                  size_t length,
                                                  wavex_file_entry_t* entries,
                                                  uint32_t* count,
                                                  uint32_t* total_files,
                                                  uint8_t* current_page_entries,
                                                  const char* current_path);
static bool send_browse_request(wavex_file_browser_t* browser,
                                uint8_t start_index,
                                bool retry = false);
static void update_visual_selection(wavex_file_browser_t* browser);
static void browse_resp_callback(const uint8_t* data, size_t length, void* user_data);
static void storage_status_callback(bool mounted, void* user_data);
static void apply_browse_response(const uint8_t* data, size_t length, void* user_data);
static void apply_storage_status(bool mounted, void* user_data);
static void update_file_browser_ui(wavex_file_browser_t* browser);

// UI dirty flags. RX callbacks publish only to BrowserInbox.
static inline void browser_set_ui_update(wavex_file_browser_t* browser) {
    __atomic_store_n(&browser->ui_update_pending, true, __ATOMIC_RELEASE);
}
static inline void browser_clear_ui_update(wavex_file_browser_t* browser) {
    __atomic_store_n(&browser->ui_update_pending, false, __ATOMIC_RELAXED);
}
static inline bool browser_ui_update_pending(const wavex_file_browser_t* browser) {
    return __atomic_load_n(&browser->ui_update_pending, __ATOMIC_ACQUIRE);
}

// Cheap sibling of the flag above for selection moves that leave the viewport
// where it is: the UI task only restyles the highlight instead of destroying
// and recreating every visible LVGL button. Same release/acquire discipline -
// selection can move from the UI task (encoder) and the LVGL task (softkeys).
static inline void browser_set_selection_update(wavex_file_browser_t* browser) {
    __atomic_store_n(&browser->selection_update_pending, true, __ATOMIC_RELEASE);
}
static inline void browser_clear_selection_update(wavex_file_browser_t* browser) {
    __atomic_store_n(&browser->selection_update_pending, false, __ATOMIC_RELAXED);
}
static inline bool browser_selection_update_pending(const wavex_file_browser_t* browser) {
    return __atomic_load_n(&browser->selection_update_pending, __ATOMIC_ACQUIRE);
}

// Pagination state is owned by the UI domain.
static inline void browser_set_pagination_in_progress(wavex_file_browser_t* browser) {
    __atomic_store_n(&browser->pagination_in_progress, true, __ATOMIC_RELEASE);
}
static inline void browser_clear_pagination_in_progress(wavex_file_browser_t* browser) {
    __atomic_store_n(&browser->pagination_in_progress, false, __ATOMIC_RELAXED);
}
static inline bool browser_pagination_in_progress(const wavex_file_browser_t* browser) {
    return __atomic_load_n(&browser->pagination_in_progress, __ATOMIC_ACQUIRE);
}

wavex_file_browser_t* wavex_file_browser_create(lv_obj_t* parent,
                                                const wavex_file_browser_config_t* config) {
    if (!parent || !config) {
        ESP_LOGE(TAG, "Invalid parameters");
        return NULL;
    }

    wavex_file_browser_t* browser = (wavex_file_browser_t*)malloc(sizeof(wavex_file_browser_t));
    if (!browser) {
        ESP_LOGE(TAG, "Failed to allocate file browser structure");
        return NULL;
    }

    memset(browser, 0, sizeof(wavex_file_browser_t));
    browser->inbox = new (std::nothrow) BrowserInbox;
    if (!browser->inbox) {
        free(browser);
        return nullptr;
    }
    browser->config = *config;
    browser->selected_index = 0;
    browser->styled_selected_index = FB_ROW_NOT_AN_ENTRY;  // nothing drawn as selected yet
    browser->storage_mounted = true;
    browser->first_visible_index = 0;
    browser->visible_count =
        8;  // Approximately 8 entries visible on screen (adjust based on screen size)

    browser->request_id = 0;
    browser->browse_failed = false;
    browser->request_attempts = 0;
    browser->total_files = 0;
    browser->current_page = 0;
    browser->entries_per_page =
        20;  // Daisy now sends 20 entries per page with flexible packet system
    browser_clear_pagination_in_progress(browser);
    browser->loaded_entries = 0;

    strncpy(browser->current_path,
            config->root_path ? config->root_path : "/",
            sizeof(browser->current_path) - 1);
    browser->current_path[sizeof(browser->current_path) - 1] = '\0';

    browser->entries =
        (wavex_file_entry_t*)malloc(config->max_entries * sizeof(wavex_file_entry_t));
    if (!browser->entries) {
        ESP_LOGE(TAG, "Failed to allocate entries array");
        delete browser->inbox;
        free(browser);
        return NULL;
    }

    // Create main container: a flex column so the 44px breadcrumb row and
    // the list divide the card's height exactly, with the list taking
    // whatever is left (flex_grow) instead of a hand-computed offset.
    // (page creation callbacks already have LVGL context)
    browser->container = lv_obj_create(parent);
    lv_obj_set_size(browser->container, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(browser->container, UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_width(browser->container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(browser->container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(browser->container, 5, LV_PART_MAIN);
    lv_obj_set_flex_flow(browser->container, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(browser->container, LV_OBJ_FLAG_SCROLLABLE);

    // Breadcrumb: chips (left, flex_grow so they get whatever room the
    // counter doesn't need) then the "n / total" counter (right, fixed).
    browser->breadcrumb = lv_obj_create(browser->container);
    // An invisible wrapper: fill matches the card it sits in (no
    // lv_obj_remove_style_all() - this stub build has no draw pipeline to
    // strip, and staying on the functions it already mocks is simpler).
    lv_obj_set_style_bg_color(browser->breadcrumb, UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_width(browser->breadcrumb, 0, LV_PART_MAIN);
    lv_obj_set_size(browser->breadcrumb, lv_pct(100), FB_BREADCRUMB_H);
    lv_obj_set_flex_flow(browser->breadcrumb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        browser->breadcrumb, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(browser->breadcrumb, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_right(browser->breadcrumb, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_column(browser->breadcrumb, 8, LV_PART_MAIN);
    lv_obj_remove_flag(browser->breadcrumb, LV_OBJ_FLAG_SCROLLABLE);

    browser->breadcrumb_chips = lv_obj_create(browser->breadcrumb);
    lv_obj_set_style_bg_color(browser->breadcrumb_chips, UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_width(browser->breadcrumb_chips, 0, LV_PART_MAIN);
    lv_obj_set_height(browser->breadcrumb_chips, FB_BREADCRUMB_H);
    lv_obj_set_flex_grow(browser->breadcrumb_chips, 1);
    lv_obj_set_flex_flow(browser->breadcrumb_chips, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        browser->breadcrumb_chips, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(browser->breadcrumb_chips, 8, LV_PART_MAIN);
    lv_obj_remove_flag(browser->breadcrumb_chips, LV_OBJ_FLAG_SCROLLABLE);

    browser->breadcrumb_counter = lv_label_create(browser->breadcrumb);
    lv_obj_set_style_text_font(browser->breadcrumb_counter, UI_FONT_MONO_SMALL, LV_PART_MAIN);
    lv_obj_set_style_text_color(browser->breadcrumb_counter, UI_COLOR_DIM, LV_PART_MAIN);
    lv_label_set_text(browser->breadcrumb_counter, "");

    browser->list = lv_list_create(browser->container);
    lv_obj_set_width(browser->list, lv_pct(100));
    lv_obj_set_flex_grow(browser->list, 1);  // remaining height below the breadcrumb
    lv_obj_set_style_bg_color(browser->list, UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_width(browser->list, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(browser->list, UI_PADDING_SMALL, LV_PART_MAIN);
    lv_obj_set_style_pad_row(browser->list, UI_PADDING_SMALL, LV_PART_MAIN);

    fb_rebuild_breadcrumb(browser);
    fb_update_counter(browser);

    // The row handler is attached per row in update_file_browser_ui(), on
    // LV_EVENT_SHORT_CLICKED - see the note there. Nothing is attached to the
    // list itself: a list-level LV_EVENT_CLICKED is exactly what did not work.

    if (config->comm_interface) {
        config->comm_interface->setBrowseResponseListener(browse_resp_callback, browser);
        // Re-list automatically when a card appears. The backend owns the card
        // slot; without this the browser only refreshes when the user leaves
        // the page and comes back.
        config->comm_interface->setStorageStatusListener(storage_status_callback, browser);
    } else {
        ESP_LOGE(TAG, "No comm interface provided to file browser");
        free(browser->entries);
        delete browser->inbox;
        free(browser);
        return NULL;
    }

    ESP_LOGI(TAG, "Calling refresh_file_list for path: %s", browser->current_path);
    if (!refresh_file_list(browser)) {
        ESP_LOGE(TAG, "Failed to refresh file list");
    }

    for (uint32_t i = 0; i < browser->entry_count; i++) {
        ESP_LOGI(TAG,
                 "Entry %d: %s (%s) - %s",
                 i,
                 browser->entries[i].name,
                 browser->entries[i].is_directory ? "DIR" : "FILE",
                 browser->entries[i].path);
    }
    return browser;
}

void wavex_file_browser_destroy(wavex_file_browser_t* browser) {
    if (!browser)
        return;

    // Deregister BEFORE freeing anything. Both listeners were registered with
    // `browser` as user_data and are invoked from the UART task, so without
    // this a browse response or an SD-eject notification arriving after the
    // page was popped would write through freed memory - reachable in practice
    // by pressing Back while a directory listing is still paginating.
    //
    // This is also why the clear has to be the blocking kind: ListenerSlot
    // holds its mutex across the invocation, so by the time these return, no
    // callback is still running and the free below is safe.
    if (browser->config.comm_interface) {
        browser->config.comm_interface->setBrowseResponseListener(nullptr, nullptr);
        browser->config.comm_interface->setStorageStatusListener(nullptr, nullptr);
    }

    if (browser->entries) {
        free(browser->entries);
    }

    if (browser->container) {
        // Page destruction should be called from LVGL context
        lv_obj_del(browser->container);
    }

    delete browser->inbox;
    free(browser);
    ESP_LOGI(TAG, "File browser destroyed");
}

bool wavex_file_browser_navigate_to(wavex_file_browser_t* browser, const char* path) {
    if (!browser || !path)
        return false;

    strncpy(browser->current_path, path, sizeof(browser->current_path) - 1);
    browser->current_path[sizeof(browser->current_path) - 1] = '\0';

    // Mark path update as pending (navigation may be called from non-LVGL context)
    browser_set_ui_update(browser);
    wavex_ui_mark_content_changed();

    browser->first_visible_index = 0;
    browser->selected_index = 0;

    bool success = refresh_file_list(browser);

    if (success && browser->dir_changed_cb) {
        browser->dir_changed_cb(browser->current_path, browser->user_data);
    }

    return success;
}

bool wavex_file_browser_navigate_up(wavex_file_browser_t* browser) {
    if (!browser)
        return false;

    if (strcmp(browser->current_path, "/") == 0) {
        ESP_LOGI(TAG, "Already at root directory, cannot navigate up");
        return false;
    }

    // Work on a copy so current_path is untouched if navigation fails.
    char parent_path[96];
    strncpy(parent_path, browser->current_path, sizeof(parent_path) - 1);
    parent_path[sizeof(parent_path) - 1] = '\0';

    char* last_slash = strrchr(parent_path, '/');
    if (last_slash && last_slash != parent_path) {
        *last_slash = '\0';
    } else {
        strcpy(parent_path, "/");
    }

    ESP_LOGI(TAG, "Navigating up: '%s' -> '%s'", browser->current_path, parent_path);

    return wavex_file_browser_navigate_to(browser, parent_path);
}

bool wavex_file_browser_refresh(wavex_file_browser_t* browser) {
    if (!browser)
        return false;

    return refresh_file_list(browser);
}

void wavex_file_browser_set_selection(wavex_file_browser_t* browser, uint32_t index) {
    if (!browser || index >= browser->entry_count)
        return;

    browser->selected_index = index;

    // Update viewport to ensure selected entry is visible
    uint32_t prev_first_visible = browser->first_visible_index;
    if (browser->selected_index < browser->first_visible_index) {
        browser->first_visible_index = browser->selected_index;
    } else {
        uint32_t last_visible_index = browser->first_visible_index + browser->visible_count - 1;
        if (browser->selected_index > last_visible_index) {
            browser->first_visible_index = browser->selected_index - (browser->visible_count - 1);
            if (browser->first_visible_index > browser->selected_index) {
                browser->first_visible_index = 0;
            }
        }
    }

    ESP_LOGD(TAG, "Selected entry %d: %s", index, browser->entries[index].name);

    // Mark the update as pending (selection may be changed from non-LVGL
    // context): full rebuild if the viewport scrolled, highlight-only if not.
    if (browser->first_visible_index != prev_first_visible) {
        browser_set_ui_update(browser);
    } else {
        browser_set_selection_update(browser);
    }
    wavex_ui_mark_content_changed();
}

const wavex_file_entry_t* wavex_file_browser_get_selected(wavex_file_browser_t* browser) {
    if (!browser || browser->selected_index >= browser->entry_count)
        return NULL;

    return &browser->entries[browser->selected_index];
}

// Called from the UI task only. pagination_in_progress is set from several
// places including the UART task, so the flag is polled here rather than the
// row being created at each of those sites - creating LVGL objects off the UI
// task is the mistake that froze the edit page.
void wavex_file_browser_update_loading_row(wavex_file_browser_t* browser) {
    if (!browser) {
        return;
    }
    fb_show_loading_row(browser, browser_pagination_in_progress(browser));
}

bool wavex_file_browser_is_storage_mounted(wavex_file_browser_t* browser) {
    return browser ? browser->storage_mounted : false;
}

uint32_t wavex_file_browser_get_selected_index(wavex_file_browser_t* browser) {
    if (!browser)
        return 0;

    return browser->selected_index;
}

bool wavex_file_browser_navigate_up_entry(wavex_file_browser_t* browser) {
    if (!browser || browser->entry_count == 0) {
        ESP_LOGD(TAG, "navigate_up: Invalid browser or no entries");
        return false;
    }

    // No wrap-around at the first entry.
    if (browser->selected_index == 0) {
        ESP_LOGD(TAG, "navigate_up: Already at first entry (index 0)");
        return false;
    }

    uint32_t new_index = browser->selected_index - 1;
    browser->selected_index = new_index;
    ESP_LOGD(TAG, "navigate_up: moved from %u to %u", browser->selected_index + 1, new_index);

    bool viewport_moved = false;
    if (browser->selected_index < browser->first_visible_index) {
        browser->first_visible_index = browser->selected_index;
        viewport_moved = true;
        ESP_LOGD(TAG, "navigate_up: scrolled viewport to %u", browser->first_visible_index);
    }

    if (browser->file_selected_index_cb && browser->entries) {
        browser->file_selected_index_cb(browser->selected_index,
                                        &browser->entries[browser->selected_index],
                                        browser->user_data);
    }

    // Full rebuild only when the viewport scrolled; otherwise just move the
    // highlight.
    if (viewport_moved) {
        browser_set_ui_update(browser);
    } else {
        browser_set_selection_update(browser);
    }
    wavex_ui_mark_content_changed();

    return true;
}

bool wavex_file_browser_navigate_down_entry(wavex_file_browser_t* browser) {
    if (!browser || browser->entry_count == 0) {
        ESP_LOGD(TAG, "navigate_down: Invalid browser or no entries");
        return false;
    }

    uint32_t last_index = browser->entry_count - 1;

    // No wrap-around at the last entry.
    if (browser->selected_index >= last_index) {
        ESP_LOGD(TAG, "navigate_down: Already at last entry (index %u)", browser->selected_index);
        return false;
    }

    uint32_t new_index = browser->selected_index + 1;
    browser->selected_index = new_index;
    ESP_LOGD(TAG, "navigate_down: moved from %u to %u", browser->selected_index - 1, new_index);

    bool viewport_moved = false;
    uint32_t last_visible_index = browser->first_visible_index + browser->visible_count - 1;
    if (browser->selected_index > last_visible_index) {
        browser->first_visible_index = browser->selected_index - (browser->visible_count - 1);
        // Unsigned subtraction above wraps instead of going negative; detect
        // that by comparing back against selected_index and clamp to 0.
        if (browser->first_visible_index > browser->selected_index) {
            browser->first_visible_index = 0;
        }
        viewport_moved = true;
        ESP_LOGD(TAG, "navigate_down: scrolled viewport to %u", browser->first_visible_index);
    }

    if (browser->file_selected_index_cb && browser->entries) {
        browser->file_selected_index_cb(browser->selected_index,
                                        &browser->entries[browser->selected_index],
                                        browser->user_data);
    }

    // Full rebuild only when the viewport scrolled; otherwise just move the
    // highlight.
    if (viewport_moved) {
        browser_set_ui_update(browser);
    } else {
        browser_set_selection_update(browser);
    }
    wavex_ui_mark_content_changed();

    return true;
}

void wavex_file_browser_set_file_selected_callback(wavex_file_browser_t* browser,
                                                   wavex_file_selected_cb_t callback,
                                                   void* user_data) {
    if (!browser)
        return;

    browser->file_selected_cb = callback;
    browser->user_data = user_data;
}

void wavex_file_browser_set_file_selected_index_callback(wavex_file_browser_t* browser,
                                                         wavex_file_selected_index_cb_t callback,
                                                         void* user_data) {
    if (!browser)
        return;

    browser->file_selected_index_cb = callback;
    browser->user_data = user_data;
}

void wavex_file_browser_set_directory_changed_callback(wavex_file_browser_t* browser,
                                                       wavex_directory_changed_cb_t callback,
                                                       void* user_data) {
    if (!browser)
        return;

    browser->dir_changed_cb = callback;
    browser->user_data = user_data;
}

const char* wavex_file_browser_get_current_path(wavex_file_browser_t* browser) {
    if (!browser)
        return NULL;

    return browser->current_path;
}

uint32_t wavex_file_browser_get_entry_count(wavex_file_browser_t* browser) {
    if (!browser)
        return 0;

    return browser->entry_count;
}

const wavex_file_entry_t* wavex_file_browser_get_entry(wavex_file_browser_t* browser,
                                                       uint32_t index) {
    if (!browser || index >= browser->entry_count)
        return NULL;

    return &browser->entries[index];
}

static void file_list_event_cb(lv_event_t* e) {
    lv_event_code_t code = lv_event_get_code(e);
    wavex_file_browser_t* browser = (wavex_file_browser_t*)lv_event_get_user_data(e);

    // Registered per row for SHORT_CLICKED; the CLICKED arm is kept so a
    // programmatic click or a non-scrollable future container still works.
    if (code == LV_EVENT_SHORT_CLICKED || code == LV_EVENT_CLICKED) {
        // The handler is attached to the row, so current_target is the row.
        // Use it rather than get_target: if the touch lands on the row's label
        // rather than its background, get_target reports the label, whose
        // user_data is unset and would decode as entry 0.
        lv_obj_t* btn = (lv_obj_t*)lv_event_get_current_target(e);

        // The entry index was stored on the button when the row was built.
        // Deriving it from the child position instead - which is what this did
        // - is only correct while the list starts at entry 0: rows exist only
        // for the visible window starting at first_visible_index, and the
        // pagination spinner is a child of the same list, so once the user had
        // scrolled, a tap selected the wrong file (or entered the wrong
        // directory).
        const uint32_t entry_index = (uint32_t)(uintptr_t)lv_obj_get_user_data(btn);
        if (entry_index == FB_ROW_NOT_AN_ENTRY) {
            return;  // spinner or placeholder row
        }

        if (entry_index < browser->entry_count) {
            const wavex_file_entry_t* entry = &browser->entries[entry_index];
            if (strcmp(entry->name, "..") == 0) {
                ESP_LOGI(TAG, "Parent directory entry clicked");
                wavex_file_browser_navigate_up(browser);
                return;
            }
        }

        if (entry_index < browser->entry_count) {
            wavex_file_browser_set_selection(browser, entry_index);

            if (browser->entries[entry_index].is_directory) {
                char new_path[256];
                // Avoid double slashes when constructing directory path
                if (strcmp(browser->current_path, "/") == 0) {
                    snprintf(new_path, sizeof(new_path), "/%s", browser->entries[entry_index].name);
                } else {
                    snprintf(new_path,
                             sizeof(new_path),
                             "%s/%s",
                             browser->current_path,
                             browser->entries[entry_index].name);
                }
                ESP_LOGD(TAG,
                         "Directory navigation: current='%s', name='%s' -> new_path='%s'",
                         browser->current_path,
                         browser->entries[entry_index].name,
                         new_path);
                wavex_file_browser_navigate_to(browser, new_path);
            } else {
                ESP_LOGI(TAG,
                         "File selected: %s, index=%d",
                         browser->entries[entry_index].name,
                         entry_index);

                if (browser->file_selected_index_cb) {
                    browser->file_selected_index_cb(
                        entry_index, &browser->entries[entry_index], browser->user_data);
                } else {
                    ESP_LOGW(TAG, "No callback set for file selection");
                }
            }
        }
    }
}

// Requests directory contents from Daisy; the response arrives asynchronously
// via browse_resp_callback.
static bool refresh_file_list(wavex_file_browser_t* browser) {
    if (!browser)
        return false;

    ESP_LOGI(TAG, "refresh_file_list called for path: %s", browser->current_path);

    browser->request_id = 0;
    browser->browse_failed = false;
    browser->request_attempts = 0;
    browser->total_files = 0;
    browser->current_page = 0;
    browser_set_pagination_in_progress(browser);
    browser->loaded_entries = 0;
    browser->entry_count = 0;

    // Mark UI update as pending (will clear list when processed in UI task)
    browser_set_ui_update(browser);
    wavex_ui_mark_content_changed();

    if (!send_browse_request(browser, 0)) {
        ESP_LOGE(TAG, "Failed to send browse request");
        browser_clear_pagination_in_progress(browser);
        browser->entry_count = 0;
        browser_set_ui_update(browser);
        wavex_ui_mark_content_changed();
        return false;
    } else {
        ESP_LOGI(TAG, "Sent browse request for page 0, waiting for response...");
        return true;
    }
}

static bool parse_browse_response_with_pagination(const uint8_t* data,
                                                  size_t length,
                                                  wavex_file_entry_t* entries,
                                                  uint32_t* count,
                                                  uint32_t* total_files,
                                                  uint8_t* current_page_entries,
                                                  const char* current_path) {
    if (!data || length < sizeof(BrowseRespHeader)) {
        ESP_LOGE(TAG,
                 "Browse response payload too short: %d bytes (need at least %d)",
                 (int)length,
                 (int)sizeof(BrowseRespHeader));
        *count = 0;
        *total_files = 0;
        *current_page_entries = 0;
        return false;
    }

    ESP_LOGD(TAG, "Parsing browse response payload: %d bytes", (int)length);

    // Parse payload directly: BrowseRespHeader + FileEntryWire entries
    const BrowseRespHeader* browse_header = (const BrowseRespHeader*)data;
    *total_files = browse_header->total_count;
    *current_page_entries = browse_header->n;

    ESP_LOGD(TAG,
             "Browse response: total_count=%lu, n_entries=%u",
             (unsigned long)*total_files,
             *current_page_entries);

    size_t expected_size =
        sizeof(BrowseRespHeader) + (*current_page_entries * sizeof(FileEntryWire));
    if (length < expected_size) {
        ESP_LOGE(TAG,
                 "Browse response payload too short: got %d bytes, expected %d",
                 (int)length,
                 (int)expected_size);
        *count = 0;
        *total_files = 0;
        *current_page_entries = 0;
        return false;
    }

    // The caller allocates one page. Keep its parsed count and the wire
    // count identical: the pagination copy/sort loops use the latter.
    if (*current_page_entries > *count) {
        ESP_LOGE(TAG, "Browse page exceeds destination capacity");
        *count = 0;
        *total_files = 0;
        *current_page_entries = 0;
        return false;
    }

    uint32_t parsed_count = 0;
    const FileEntryWire* wire_entries = (const FileEntryWire*)(data + sizeof(BrowseRespHeader));

    ESP_LOGD(TAG,
             "Starting file entry parsing: n_entries=%u, max_count=%u",
             *current_page_entries,
             *count);

    for (uint8_t i = 0; i < *current_page_entries && parsed_count < *count; i++) {
        const FileEntryWire* wire_entry = &wire_entries[i];
        wavex_file_entry_t* entry = &entries[parsed_count];

        entry->is_directory = wire_entry->is_dir != 0;
        entry->size_bytes = wire_entry->size_bytes;

        entry->sample_rate = wire_entry->sample_rate;
        entry->channels = wire_entry->channels;
        entry->bits_per_sample = wire_entry->bits_per_sample;
        entry->duration_ms = wire_entry->duration_ms;

        strncpy(entry->name, wire_entry->name, sizeof(entry->name) - 1);
        entry->name[sizeof(entry->name) - 1] = '\0';

        // Strip leading slash if present (Daisy sometimes includes it)
        if (entry->name[0] == '/') {
            memmove(entry->name, entry->name + 1, strlen(entry->name));
        }

        ESP_LOGD(TAG,
                 "Entry %d: Raw name from Daisy: '%.*s', after slash strip: '%s'",
                 i,
                 static_cast<int>(sizeof(wire_entry->name)),
                 wire_entry->name,
                 entry->name);

        const char* path_base = current_path ? current_path : "/";

        ESP_LOGD(TAG, "Entry %d: current_path='%s', entry->name='%s'", i, path_base, entry->name);

        // Ensure we don't have double slashes - remove trailing slash from
        // current_path if present. Local, not static: this parser runs on the
        // UART RX task, and a static buffer here was non-reentrant.
        char trimmed_base[96];
        const char* base_path = path_base;
        if (strlen(path_base) > 1 && path_base[strlen(path_base) - 1] == '/') {
            strncpy(trimmed_base, path_base, sizeof(trimmed_base) - 1);
            trimmed_base[sizeof(trimmed_base) - 1] = '\0';
            trimmed_base[strlen(trimmed_base) - 1] = '\0';  // Remove trailing slash
            base_path = trimmed_base;
        }

        // At root, "%s/%s" of "/" + name would produce "//name" - the
        // leading slash was already stripped from entry->name above, so
        // join with a single slash instead.
        int path_len;
        if (strcmp(base_path, "/") == 0) {
            path_len = snprintf(entry->path, sizeof(entry->path), "/%s", entry->name);
        } else {
            path_len = snprintf(entry->path, sizeof(entry->path), "%s/%s", base_path, entry->name);
        }
        ESP_LOGD(TAG,
                 "Path construction: base='%s', name='%s' -> path='%s'",
                 base_path,
                 entry->name,
                 entry->path);
        if (path_len >= (int)sizeof(entry->path)) {
            // Path was truncated, ensure null termination
            entry->path[sizeof(entry->path) - 1] = '\0';
            ESP_LOGW(TAG, "Path truncated for entry: %s", entry->name);
        }

        parsed_count++;

        // DEBUG, not INFO: this runs once per entry inside the browse callback,
        // which is now invoked with the listener mutex held. At 115200 baud a
        // 20-entry page of INFO lines is a few hundred ms of console-blocked
        // time, and a page deregistering in onExit would wait all of it.
        ESP_LOGD(TAG,
                 "Parsed entry %d: '%s' (%s) - %lu bytes",
                 i,
                 entry->name,
                 entry->is_directory ? "DIR" : "FILE",
                 (unsigned long)entry->size_bytes);
    }

    *count = parsed_count;
    return true;
}

static void fail_browse(wavex_file_browser_t* browser) {
    browser->request_id = 0;
    browser->browse_failed = true;
    browser->entry_count = browser->loaded_entries = 0;
    browser->selected_index = browser->first_visible_index = 0;
    browser_clear_pagination_in_progress(browser);
    browser_set_ui_update(browser);
}

static bool send_browse_request(wavex_file_browser_t* browser, uint8_t start_index, bool retry) {
    static uint32_t next_request_id = 0;  // UI-domain, survives browser recreation.
    if (!browser->config.comm_interface)
        return false;
    if (!retry)
        browser->request_attempts = 0;
    ++browser->request_attempts;
    browser->request_started_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    BrowsePageRequest request;
    if (++next_request_id == 0)
        ++next_request_id;
    request.request_id = next_request_id;
    request.start_index = start_index;
    request.filter = browser->config.filter;
    static_assert(sizeof(request.path) == sizeof(browser->current_path));
    memcpy(request.path, browser->current_path, sizeof(request.path));
    browser->request_id = request.request_id;
    if (browser->config.comm_interface->sendBrowsePageRequest(request) != ESP_OK) {
        browser->request_id = 0;
        // Queue rejection is retryable too. Keep a bounded pending attempt,
        // but no ID that an unrelated reply could satisfy.
    }
    return true;
}

static void browse_resp_callback(const uint8_t* data, size_t length, void* user_data) {
    auto* browser = static_cast<wavex_file_browser_t*>(user_data);
    if (!browser || !data || !length || length > sizeof(BrowserInbox::Reply::data))
        return;
    BrowserInbox::Reply reply;
    reply.length = length;
    memcpy(reply.data, data, length);
    browser->inbox->replies.Push(reply);
    wavex_ui_mark_content_changed();
}

static void apply_browse_response(const uint8_t* data, size_t length, void* user_data) {
    wavex_file_browser_t* browser = (wavex_file_browser_t*)user_data;
    if (!browser || !data || length == 0) {
        ESP_LOGE(TAG, "Invalid browse response callback parameters");
        return;
    }

    if (!IsValidBrowsePageResponse(data, length))
        return;
    BrowsePageHeader page;
    memcpy(&page, data, sizeof(page));
    if (!browser_pagination_in_progress(browser) || !browser->request_id ||
        page.request_id != browser->request_id ||
        page.start_index != browser->current_page * browser->entries_per_page ||
        page.filter != browser->config.filter)
        return;
    browser->request_id = 0;  // duplicates cannot append a second copy
    data += sizeof(page);
    length -= sizeof(page);

    ESP_LOGD(TAG, "Received browse response: %d bytes", (int)length);

    // Allocate on heap instead of stack to prevent stack overflow in uart_link task:
    // each entry is ~152 bytes, so 20 entries = ~3040 bytes - too large for task stack.
    wavex_file_entry_t* temp_entries = (wavex_file_entry_t*)malloc(20 * sizeof(wavex_file_entry_t));
    if (!temp_entries) {
        ESP_LOGE(TAG, "Failed to allocate memory for browse response parsing");
        fail_browse(browser);
        return;
    }

    uint32_t temp_count = 20;
    uint32_t total_files = 0;
    uint8_t current_page_entries = 0;

    bool parse_success = parse_browse_response_with_pagination(data,
                                                               length,
                                                               temp_entries,
                                                               &temp_count,
                                                               &total_files,
                                                               &current_page_entries,
                                                               browser->current_path);

    if (!parse_success) {
        free(temp_entries);
        ESP_LOGE(TAG, "Failed to parse browse response");
        fail_browse(browser);
        wavex_ui_mark_content_changed();
        return;
    }

    // An empty listing is authoritative, and it can arrive UNSOLICITED: the
    // Daisy sends one when the card is ejected or becomes unreadable. The
    // accumulate path below cannot express it - loaded_entries is only reset
    // by refresh_file_list(), so an unsolicited response would re-adopt the
    // stale count and leave the old files on screen, and if current_page were
    // non-zero it would not even mark a UI update. Handle it directly.
    if (total_files == 0 && current_page_entries == 0) {
        free(temp_entries);
        ESP_LOGD(TAG, "Empty browse response - clearing file list");
        browser->request_id = 0;
        browser->total_files = 0;
        browser->loaded_entries = 0;
        browser->entry_count = 0;
        browser->current_page = 0;
        browser->first_visible_index = 0;
        browser->selected_index = 0;
        browser_clear_pagination_in_progress(browser);
        browser_set_ui_update(browser);
        wavex_ui_mark_content_changed();
        return;
    }

    if (browser->current_page == 0) {
        browser->total_files = total_files;
        ESP_LOGD(TAG, "Total files in directory: %d", total_files);
    }

    // Sort ".." to the top if present (only on first page, and only if not at root).
    uint32_t start_index = browser->loaded_entries;
    uint32_t parent_dir_index = 0xFFFFFFFF;

    // First pass: find ".." entry position if on first page and not at root
    if (browser->current_page == 0 && strcmp(browser->current_path, "/") != 0) {
        for (uint32_t i = 0; i < current_page_entries; i++) {
            if (strcmp(temp_entries[i].name, "..") == 0) {
                parent_dir_index = i;
                break;
            }
        }
    }

    // Second pass: add entries, putting ".." first if found on first page
    uint32_t write_index = start_index;

    if (parent_dir_index != 0xFFFFFFFF && browser->current_page == 0 &&
        strcmp(browser->current_path, "/") != 0 && write_index < browser->config.max_entries) {
        browser->entries[write_index] = temp_entries[parent_dir_index];
        browser->loaded_entries++;
        write_index++;
    }

    for (uint32_t i = 0; i < current_page_entries && write_index < browser->config.max_entries;
         i++) {
        if (parent_dir_index != 0xFFFFFFFF && i == parent_dir_index) {
            continue;  // Skip ".." if already added at the top
        }
        browser->entries[write_index] = temp_entries[i];
        browser->loaded_entries++;
        write_index++;
    }

    ESP_LOGI(TAG,
             "Loaded page %d: %d entries, total loaded: %d/%d",
             browser->current_page,
             current_page_entries,
             browser->loaded_entries,
             browser->total_files);

    free(temp_entries);

    bool has_more_pages = (browser->loaded_entries < browser->total_files) &&
                          (browser->loaded_entries < browser->config.max_entries);

    // Update UI immediately after the first page loads rather than waiting for
    // pagination to finish, so the list is not blank while later pages stream in.
    if (browser->current_page == 0) {
        browser->entry_count = browser->loaded_entries;
        browser->first_visible_index = 0;

        // Default to first entry, or ".." if it was sorted there above.
        if (browser->selected_index >= browser->entry_count) {
            browser->selected_index = 0;
        }

        ESP_LOGI(TAG, "First page loaded: marking %d entries for UI update", browser->entry_count);

        // Rebuild after applying this complete page in the UI domain.
        browser_set_ui_update(browser);
        wavex_ui_mark_content_changed();

        if (browser->dir_changed_cb) {
            browser->dir_changed_cb(browser->current_path, browser->user_data);
        }
    }

    if (has_more_pages) {
        browser->current_page++;
        const uint32_t next_start =
            static_cast<uint32_t>(browser->current_page) * browser->entries_per_page;

        // The wire field is uint8_t, so pagination cannot address past entry
        // 255. Stop rather than truncate: wrapping would silently re-request
        // an earlier page and loop over it forever. Keep this guard even when
        // a caller configures a larger capacity than the supported listing.
        if (next_start > UINT8_MAX) {
            ESP_LOGW(TAG,
                     "Listing exceeds the %d entries the browse protocol can address; "
                     "showing the first %lu",
                     UINT8_MAX,
                     (unsigned long)browser->loaded_entries);
            browser_clear_pagination_in_progress(browser);
            browser->entry_count = browser->loaded_entries;
            browser_set_ui_update(browser);
            wavex_ui_mark_content_changed();
            return;
        }
        const uint8_t next_start_index = static_cast<uint8_t>(next_start);

        ESP_LOGD(TAG,
                 "Requesting next page: current_page=%d, entries_per_page=%d, start_index=%d",
                 browser->current_page,
                 browser->entries_per_page,
                 next_start_index);
        if (!send_browse_request(browser, next_start_index)) {
            ESP_LOGE(TAG, "Failed to request next page");
            browser_clear_pagination_in_progress(browser);
        }
        return;  // more pages requested; this function runs again when they arrive
    } else {
        browser_clear_pagination_in_progress(browser);
        browser->entry_count = browser->loaded_entries;

        if (browser->selected_index >= browser->entry_count) {
            browser->selected_index = 0;
        }

        ESP_LOGI(TAG, "Pagination complete: loaded %d entries", browser->entry_count);

        // The first-page branch above already applied these for page 0.
        if (browser->current_page > 0) {
            browser_set_ui_update(browser);
            wavex_ui_mark_content_changed();
        }

        // Appending the final page is not directory navigation. Re-notifying
        // UISampleBrowser here reset its selected file to ".." after a user
        // had already selected a first-page sample. The UI rebuild above
        // preserves selection and updates the listing without that reset.
    }
}

// Thread-safe function to process pending UI updates (called from UI task with LVGL lock)
void wavex_file_browser_process_pending_updates(wavex_file_browser_t* browser) {
    if (!browser) {
        ESP_LOGE(TAG, "process_pending_updates: browser is NULL!");
        return;
    }

    if (browser->inbox) {
        const bool lost =
            browser->inbox->replies.TakeOverflow() | browser->inbox->storage.TakeOverflow();
        if (lost) {
            browser->inbox->replies.Clear();
            browser->inbox->storage.Clear();
            fail_browse(browser);
            ESP_LOGE(TAG, "Browser response queue overflow; refresh required");
        } else {
            bool mounted;
            for (unsigned i = 0; i < 4 && browser->inbox->storage.Pop(mounted); ++i)
                apply_storage_status(mounted, browser);
            BrowserInbox::Reply reply;
            for (unsigned i = 0; i < 4 && browser->inbox->replies.Pop(reply); ++i)
                apply_browse_response(reply.data, reply.length, browser);
        }
    }

    // One page at a time, at most three attempts. Unsigned elapsed time also
    // works when the millisecond counter wraps. Every attempt has a new ID.
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    if (browser_pagination_in_progress(browser) && now - browser->request_started_ms >= 1500u) {
        if (browser->request_attempts >= 3) {
            fail_browse(browser);
        } else {
            const auto start =
                static_cast<uint8_t>(browser->current_page * browser->entries_per_page);
            if (!send_browse_request(browser, start, true))
                fail_browse(browser);
        }
    }

    bool full = browser_ui_update_pending(browser);
    bool selection_only = browser_selection_update_pending(browser);
    if (!full && !selection_only) {
        return;  // No update needed
    }

    if (full) {
        ESP_LOGD(TAG,
                 "Processing pending UI update for file browser with %d entries",
                 browser->entry_count);
        // A rebuild ends with update_visual_selection, so it satisfies any
        // concurrent highlight request too.
        browser_clear_ui_update(browser);
        browser_clear_selection_update(browser);

        // Update UI (caller must hold LVGL lock - this is called from UI task loop)
        update_file_browser_ui(browser);
    } else {
        // Selection moved within the current viewport: restyle the existing
        // buttons instead of destroying and recreating them.
        browser_clear_selection_update(browser);
        update_visual_selection(browser);
    }

    ESP_LOGD(TAG, "UI update complete");
}

// NOTE: Must be called with LVGL lock already held (from UI task loop)
static void update_file_browser_ui(wavex_file_browser_t* browser) {
    if (!browser || !browser->list)
        return;

    // The breadcrumb (path chips + "n / total"/"No SD card" counter) reflects
    // whatever brought this rebuild about - a directory change, a storage
    // transition or pagination completing - so it is rebuilt unconditionally
    // here rather than duplicated in each branch below.
    fb_rebuild_breadcrumb(browser);
    fb_update_counter(browser);

    // Clearing the list destroys the spinner row along with everything else,
    // so drop our handle to it. Leaving it dangling made fb_show_loading_row()
    // delete whatever LVGL later allocated at the same address - the pointer
    // compares "valid" again once the allocator reuses it.
    lv_obj_clean(browser->list);
    browser->loading_row = nullptr;

    if (browser->entry_count > 0 && browser->entries) {
        if (browser->first_visible_index >= browser->entry_count) {
            browser->first_visible_index = 0;
        }

        uint32_t start_index = browser->first_visible_index;
        uint32_t end_index = start_index + browser->visible_count;
        if (end_index > browser->entry_count) {
            end_index = browser->entry_count;
        }

        for (uint32_t i = start_index; i < end_index; i++) {
            if (!browser->entries[i].name[0]) {
                ESP_LOGW(TAG, "Skipping empty entry at index %d", i);
                continue;
            }

            lv_obj_t* btn = lv_list_add_btn(browser->list, NULL, browser->entries[i].name);
            if (!btn) {
                ESP_LOGE(TAG, "Failed to create button for entry %d", i);
                continue;
            }

            ui_theme_apply_button_style(btn, true);
            // fb_style_row() sets the row's full presentation, including the
            // displayed name (".. Parent folder", "name/" for a directory,
            // or the bare file name) - no separate text rewrite needed here.
            fb_style_row(btn, &browser->entries[i], i == browser->selected_index);

            // Entry index stored on the button; update_visual_selection() and
            // file_list_event_cb() read it back to map a row to its data.
            lv_obj_set_user_data(btn, (void*)(uintptr_t)i);
            // SHORT_CLICKED on the row, not CLICKED on the list.
            //
            // The list is scrollable, and LVGL suppresses LV_EVENT_CLICKED when
            // a press on a scrollable object is taken as the start of a scroll
            // gesture - which on a touch panel is most taps, because a finger
            // rarely lands and lifts without moving. The row still showed its
            // pressed style, so the tap looked registered while the selection
            // never moved. SHORT_CLICKED fires on a quick press-release and is
            // what UIMenuPage's items already use.
            lv_obj_add_event_cb(btn, file_list_event_cb, LV_EVENT_SHORT_CLICKED, browser);
        }

        // Every visible row was just built by fb_style_row() above with the
        // correct selected/unselected look already applied - a further pass
        // over every row here would repaint the whole viewport a second time
        // for nothing. Only remember what is now drawn as selected, so the
        // next selection-only move (update_visual_selection()) knows which
        // row to undo.
        browser->styled_selected_index = browser->selected_index;

        ESP_LOGD(TAG, "Updated file browser UI with %d entries", browser->entry_count);
    } else if (browser->entry_count == 0 && !browser_pagination_in_progress(browser)) {
        // No row is drawn as selected while the listing is empty/failed;
        // forget the old one so a later listing does not skip restyling it.
        browser->styled_selected_index = FB_ROW_NOT_AN_ENTRY;
        // Pagination finished and the directory is genuinely empty.
        lv_obj_t* btn = lv_list_add_btn(
            browser->list,
            NULL,
            browser->browse_failed ? "Browse failed - tap to retry" : "No files found...");
        if (browser->browse_failed) {
            lv_obj_add_event_cb(
                btn,
                [](lv_event_t* event) {
                    wavex_file_browser_refresh(
                        static_cast<wavex_file_browser_t*>(lv_event_get_user_data(event)));
                },
                LV_EVENT_SHORT_CLICKED,
                browser);
        }
        lv_obj_set_user_data(btn, (void*)(uintptr_t)FB_ROW_NOT_AN_ENTRY);
        ui_theme_apply_button_style(btn, false);
        lv_obj_set_style_text_color(btn, UI_COLOR_TEXT, LV_PART_MAIN);
        lv_obj_set_style_text_font(btn, UI_FONT_SMALL, LV_PART_MAIN);
        ESP_LOGI(TAG, "No files found in directory");
    } else {
        // entry_count is 0 and pagination is still in flight (entries is
        // always allocated once the browser exists, so the branches above
        // cover every other case): the first page of a fresh navigation
        // hasn't arrived yet. This used to show "Error loading files",
        // which flashed a false alarm on every directory change. Show the
        // loading spinner instead; the rebuild that comes with the first
        // page replaces it.
        fb_show_loading_row(browser, true);
    }

    wavex_ui_mark_content_changed();
}

// NOTE: Must be called with LVGL lock already held. Only called while the
// viewport is unchanged (browser_set_selection_update(), never
// browser_set_ui_update()), so the row for every in-range entry index is
// already a live child of the list - restyling touches exactly the
// previously-selected row (now unselected) and the newly-selected row, per
// the layout brief's "two rows per move, never a rebuild". child_count only
// covers the currently-visible rows, since off-screen entries have no LVGL
// object.
static void update_visual_selection(wavex_file_browser_t* browser) {
    if (!browser || !browser->list)
        return;

    if (browser->selected_index >= browser->entry_count) {
        browser->selected_index = 0;
    }

    const uint32_t old_index = browser->styled_selected_index;
    const uint32_t new_index = browser->selected_index;
    if (old_index != new_index) {
        const uint32_t child_count = lv_obj_get_child_cnt(browser->list);
        for (uint32_t i = 0; i < child_count; i++) {
            lv_obj_t* btn = lv_obj_get_child(browser->list, i);
            if (!btn)
                continue;
            const uint32_t entry_index = (uint32_t)(uintptr_t)lv_obj_get_user_data(btn);
            if (entry_index == old_index) {
                const wavex_file_entry_t* entry =
                    (entry_index < browser->entry_count) ? &browser->entries[entry_index] : nullptr;
                fb_style_row(btn, entry, false);
            } else if (entry_index == new_index) {
                const wavex_file_entry_t* entry =
                    (entry_index < browser->entry_count) ? &browser->entries[entry_index] : nullptr;
                fb_style_row(btn, entry, true);
            }
        }
        browser->styled_selected_index = new_index;
    }
    fb_update_counter(browser);
    wavex_ui_mark_content_changed();
}

// RX copies storage state; the UI applies it after releasing the queue lock.
static void storage_status_callback(bool mounted, void* user_data) {
    auto* browser = static_cast<wavex_file_browser_t*>(user_data);
    if (browser)
        browser->inbox->storage.Push(mounted);
    wavex_ui_mark_content_changed();
}

static void apply_storage_status(bool mounted, void* user_data) {
    wavex_file_browser_t* browser = (wavex_file_browser_t*)user_data;
    if (!browser) {
        return;
    }
    browser->storage_mounted = mounted;
    if (!mounted) {
        browser->inbox->replies.Clear();
        browser->browse_failed = false;
        browser->request_id = 0;
        browser->selected_index = browser->first_visible_index = 0;
        browser->entry_count = browser->loaded_entries = 0;
        browser_set_ui_update(browser);
        browser_clear_pagination_in_progress(browser);
        ESP_LOGI(TAG, "Storage lost - browser idle");
        return;
    }
    ESP_LOGI(TAG, "Storage available - re-listing '%s'", browser->current_path);
    refresh_file_list(browser);
}

bool wavex_file_browser_loading(wavex_file_browser_t* browser) {
    return browser && browser_pagination_in_progress(browser);
}
bool wavex_file_browser_set_filter(wavex_file_browser_t* browser, BrowseFilter filter) {
    if (!browser || !BrowseFilterValid(filter) || browser_pagination_in_progress(browser))
        return false;
    const auto previous = browser->config.filter;
    browser->config.filter = filter;
    if (wavex_file_browser_refresh(browser))
        return true;
    browser->config.filter = previous;
    return false;
}
