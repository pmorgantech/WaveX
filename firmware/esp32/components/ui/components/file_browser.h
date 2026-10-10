/**
 * @file file_browser.h
 * @brief File Browser Component for SD Card File Operations
 *
 * This component provides file browsing functionality for the SD card,
 * including directory listing, file filtering, and metadata display.
 */

#ifndef WAVEX_FILE_BROWSER_H
#define WAVEX_FILE_BROWSER_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "spi_protocol/protocol.h"

/* Keep headers C-friendly without forcing C linkage on downstream C++ headers */

typedef struct {
    bool is_directory;
    uint32_t size_bytes;
    char name[48];
    char path[96];
    // WAV metadata (only valid for audio files)
    uint32_t sample_rate;      // 0 if not a WAV file or unknown
    uint16_t channels;         // 0 if not a WAV file or unknown
    uint16_t bits_per_sample;  // 0 if not a WAV file or unknown
    uint32_t duration_ms;      // Duration in milliseconds (0 if unknown)
} wavex_file_entry_t;

namespace WaveX {
namespace Comm {
class ICommInterface;
}
}  // namespace WaveX

typedef struct {
    const char* root_path;
    // Applied on the Daisy before pagination; directories remain navigable.
    WaveX::Protocol::BrowseFilter filter;
    uint32_t max_entries;
    bool show_hidden;
    WaveX::Comm::ICommInterface* comm_interface;
} wavex_file_browser_config_t;

typedef void (*wavex_file_selected_cb_t)(const wavex_file_entry_t* entry, void* user_data);
typedef void (*wavex_file_selected_index_cb_t)(uint32_t file_index,
                                               const wavex_file_entry_t* entry,
                                               void* user_data);
typedef void (*wavex_directory_changed_cb_t)(const char* path, void* user_data);
// Whether a listed file gets the resident mark (a filled dot before its name): the
// Samples tab's Card view marks the files that are already in sample RAM.
typedef bool (*wavex_file_marked_cb_t)(const wavex_file_entry_t* entry, void* user_data);

struct BrowserInbox;

typedef struct {
    BrowserInbox* inbox;  // RX writes only this queue; remaining fields are UI-owned.
    lv_obj_t* container;
    lv_obj_t* list;
    // Breadcrumb row (44 px, above the list): path segment chips + separators
    // in `breadcrumb_chips` (rebuilt only when the directory changes) and a
    // persistent "n / total" / "No SD card" counter in `breadcrumb_counter`
    // (compare-before-set on every full rebuild AND every selection-only move,
    // since the position within the listing changes without the path doing so).
    lv_obj_t* breadcrumb;
    lv_obj_t* breadcrumb_chips;
    lv_obj_t* breadcrumb_counter;
    wavex_file_entry_t* entries;
    uint32_t entry_count;   // total navigable entries, not cache allocation size
    bool storage_mounted;   // last state reported by MSG_STORAGE_STATUS
    lv_obj_t* loading_row;  // pagination spinner row, or NULL
    uint32_t selected_index;
    // The entry index whose row is currently drawn as selected (UINT32_MAX
    // before the first draw). A selection-only move restyles just this row
    // and the new one - see update_visual_selection() - rather than every
    // visible row, so a partial move stays a bounded two-object repaint.
    uint32_t styled_selected_index;
    char current_path[96];
    wavex_file_browser_config_t config;
    wavex_file_selected_cb_t file_selected_cb;
    wavex_file_selected_index_cb_t file_selected_index_cb;
    wavex_directory_changed_cb_t dir_changed_cb;
    void* user_data;
    wavex_file_marked_cb_t marked_cb;
    void* marked_user_data;

    // Pagination state
    uint32_t request_id;  // one outstanding page; changes on every new request
    uint32_t request_started_ms;
    uint8_t request_attempts;
    bool browse_failed;  // failed listings never authorize selection
    uint32_t total_files;
    uint32_t current_page;
    uint32_t entries_per_page;  // typically 4
    // UI-domain state; RX publishes whole responses into inbox.
    bool pagination_in_progress;
    uint32_t loaded_entries;  // entries in the current 20-entry window
    bool directory_pending;

    // UI update flags (for thread-safe deferred updates)
    bool ui_update_pending;         // true if the list must be rebuilt
    bool selection_update_pending;  // true if only the highlight moved (viewport unchanged)

    // Scrolling/viewport state
    uint32_t first_visible_index;
    uint32_t visible_count;
} wavex_file_browser_t;

wavex_file_browser_t* wavex_file_browser_create(lv_obj_t* parent,
                                                const wavex_file_browser_config_t* config);
void wavex_file_browser_destroy(wavex_file_browser_t* browser);

bool wavex_file_browser_navigate_to(wavex_file_browser_t* browser, const char* path);
bool wavex_file_browser_navigate_up(wavex_file_browser_t* browser);
bool wavex_file_browser_refresh(wavex_file_browser_t* browser);
bool wavex_file_browser_set_filter(wavex_file_browser_t* browser,
                                   WaveX::Protocol::BrowseFilter filter);
bool wavex_file_browser_loading(wavex_file_browser_t* browser);

void wavex_file_browser_set_selection(wavex_file_browser_t* browser, uint32_t index);
void wavex_file_browser_move_selection(wavex_file_browser_t* browser, int delta);
void wavex_file_browser_move_page(wavex_file_browser_t* browser, int delta);
const wavex_file_entry_t* wavex_file_browser_get_selected(wavex_file_browser_t* browser);
uint32_t wavex_file_browser_get_selected_index(wavex_file_browser_t* browser);

// Move selection by one entry; both respect list boundaries and adjust scroll.
bool wavex_file_browser_navigate_up_entry(wavex_file_browser_t* browser);
bool wavex_file_browser_navigate_down_entry(wavex_file_browser_t* browser);

void wavex_file_browser_set_file_selected_callback(wavex_file_browser_t* browser,
                                                   wavex_file_selected_cb_t callback,
                                                   void* user_data);
void wavex_file_browser_set_file_selected_index_callback(wavex_file_browser_t* browser,
                                                         wavex_file_selected_index_cb_t callback,
                                                         void* user_data);
void wavex_file_browser_set_directory_changed_callback(wavex_file_browser_t* browser,
                                                       wavex_directory_changed_cb_t callback,
                                                       void* user_data);

/** Marks listed files for which `callback` returns true. Takes effect on the next row
 *  styling; call wavex_file_browser_restyle() after the answer changes. */
void wavex_file_browser_set_marked_callback(wavex_file_browser_t* browser,
                                            wavex_file_marked_cb_t callback,
                                            void* user_data);
/** Re-evaluates the marks of the rows on screen. UI task only. */
void wavex_file_browser_restyle(wavex_file_browser_t* browser);

// UI context (LVGL lock held): consume RX values, then apply and draw.
void wavex_file_browser_process_pending_updates(wavex_file_browser_t* browser);

const char* wavex_file_browser_get_current_path(wavex_file_browser_t* browser);
uint32_t wavex_file_browser_get_entry_count(wavex_file_browser_t* browser);

/** Last SD state reported by the backend. Defaults to true until told otherwise:
 *  the frontend cannot poll the slot, so "unknown" and "present" are the same
 *  thing until a MSG_STORAGE_STATUS arrives. */
bool wavex_file_browser_is_storage_mounted(wavex_file_browser_t* browser);

/** Shows or hides the pagination spinner row to match the in-flight state.
 *  UI task only. */
void wavex_file_browser_update_loading_row(wavex_file_browser_t* browser);
const wavex_file_entry_t* wavex_file_browser_get_entry(wavex_file_browser_t* browser,
                                                       uint32_t index);

#endif  // WAVEX_FILE_BROWSER_H
