// WaveX UI Sample Browser Implementation
#include "ui/ui_sample_browser.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <strings.h>

#include "../components/envelope_cache.h"
#include "../components/envelope_panel.h"
#include "../components/ui_controls.h"
#include "../components/waveform_view.h"
#include "../styles/ui_theme.h"
#include "comm/i_comm_interface.h"
#include "debug/console_command.h"
#include "esp_lvgl_port.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_sample.h"
#include "ui/current_track.h"
#include "ui/sample_load_failure.h"
#include "ui/ui_api.h"
#include "ui/ui_busy_overlay.h"
#include "ui/ui_play_page.h"
#include "ui/ui_sample_browser_picker.h"

#include "wav/resident_sample_policy.hpp"
#include <algorithm>

static const char* TAG = "UI_SAMPLE_BROWSER";

namespace wavex_ui {

namespace {
// WaveX UI v2, design 2d - page-relative (the content area already starts
// below the header). Content is UI_CONTENT_WIDTH x UI_CONTENT_HEIGHT
// (1280x637); left is the file list card, right is a fixed 440px column
// (detail card over the LOAD TO card).
constexpr int kListX = UI_PAGE_PAD;
constexpr int kListY = UI_PAGE_PAD;
constexpr int kRightW = 440;
constexpr int kListW = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE - kRightW;
constexpr int kListH = UI_CONTENT_HEIGHT - UI_HINT_HEIGHT - 2 * UI_PAGE_PAD;
constexpr int kDetailX = kListX + kListW + UI_GUTTER_WIDE;
constexpr int kDetailY = UI_PAGE_PAD;
constexpr int kDetailW = kRightW;
constexpr int kLoadH = 170;  // LOAD TO card: caps label + stepper row + warning line
constexpr int kDetailH = kListH - kLoadH - UI_GUTTER_WIDE;
constexpr int kLoadY = kDetailY + kDetailH + UI_GUTTER_WIDE;

// One line of UI_FONT_TITLE. The headline is clipped to this so it cannot
// wrap into the waveform panel.
constexpr int kHeadlineH = 32;

// Voice Browser's tag-filter caption, in the gap between the headline
// and the waveform (blank for the plain Sample Browser).
constexpr int kFilterY = kHeadlineH + 16;

// Waveform preview, below the tag-filter gap.
constexpr int kWaveX = 16;
constexpr int kWaveY = kFilterY + 30;
constexpr int kWaveW = kDetailW - 32;
constexpr int kWaveH = 190;
// Inside the panel's 1 px border. The view is built at this size in pixels
// so it knows its column count - one per pixel - and asks for exactly that.
constexpr int kWaveInnerW = kWaveW - 2;
constexpr int kWaveInnerH = kWaveH - 2;

constexpr uint32_t kWaveTimeoutMs = 3000;
constexpr uint8_t kWaveMaxRetries = 2;

// Format/Length/Size grid: dim UI_FONT_SMALL labels, mono UI_FONT_SMALL
// values, one row each. metadata_label_ (directory info, voice probe
// results) occupies the same area and is shown instead when the grid does
// not apply - see updateMetadata()/processDeferredUpdates_().
constexpr int kGridY = kWaveY + kWaveH + 18;
constexpr int kGridLabelW = 84;
constexpr int kGridRowH = 28;
// metadata_label_ shares the grid's area but can run longer (voice
// probe text adds a warning paragraph per issue) - bound it to what is
// actually left inside the card so LV_LABEL_LONG_DOT truncates a whole
// line rather than the card border cutting the last one in half.
constexpr int kMetadataH = kDetailH - kGridY - 16;

// LOAD TO card interior: caps label + stepper share one row, the warning
// line sits below it.
constexpr int kLoadRowY = 20;
constexpr int kLoadStepperW = 220;
constexpr int kLoadWarnY = kLoadRowY + UI_CONTROL_HEIGHT + 12;

bool isVoiceFile(const char* name) {
    return WaveX::Protocol::IsVoiceFileName(name);
}

// The destination card's tap opens the Track picker. Deferred: push() exits this page
// and deletes the card while LVGL is still dispatching the card's own event.
void openTrackPickerAsync(void*) {
    UINavigator::instance().openTrackPicker();
}

// A listed file already in sample RAM gets the dot (Card view of Sample -> Samples).
bool fileIsResident(const wavex_file_entry_t* entry, void*) {
    if (!entry || entry->is_directory || !entry->path[0])
        return false;
    WaveX::Protocol::SampleMetadata meta;
    return inter_mcu_find_sample_meta_by_name(entry->path, &meta) &&
           (meta.flags & WaveX::Protocol::SAMPLE_META_RESIDENT);
}

void formatBytes(uint32_t bytes, char* out, size_t out_size) {
    if (bytes < 1024u) {
        snprintf(out, out_size, "%lu B", (unsigned long)bytes);
    } else if (bytes < 1024u * 1024u) {
        snprintf(out, out_size, "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        snprintf(out, out_size, "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
}

}  // namespace

// Active instance for callbacks
UISampleBrowser* UISampleBrowser::s_active_instance_ = nullptr;

UISampleBrowser::UISampleBrowser(WaveX::Comm::ICommInterface& comm_interface,
                                 SampleBrowserState& persistent_state,
                                 bool voices,
                                 uint8_t pool_slot,
                                 std::function<void(uint16_t)> picked,
                                 const char* destination)
    : comm_interface_(&comm_interface),
      persistent_state_(persistent_state),
      voices_(voices),
      pool_import_slot_(pool_slot),
      picked_(std::move(picked)),
      pick_destination_(destination ? destination : "") {}

UISampleBrowser::~UISampleBrowser() {
    // Cleanup is done in onExit()
}

void UISampleBrowser::onEnter(lv_obj_t* parent) {
    pick_finished_ = false;
    picked_sample_ = 0;
    // NOTE: onEnter is called from UINavigator::push/pop which already holds LVGL lock
    // No need to acquire lock here

    ESP_LOGI(TAG,
             "=== SAMPLE BROWSER ON_ENTER: Starting initialization, persistent_state.is_playing=%d",
             persistent_state_.is_playing ? 1 : 0);

    root_ = lv_obj_create(parent);
    lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(root_, UI_COLOR_CONTENT, LV_PART_MAIN);
    lv_obj_set_style_border_width(root_, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(root_, 0, LV_PART_MAIN);
    lv_obj_align(root_, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_set_style_pad_all(root_, 0, LV_PART_MAIN);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // Left card (radius UI_RADIUS_PANEL): file_browser_ draws its own
    // breadcrumb (path chips + "n / total" counter) and list inside it - see
    // file_browser.cpp. This page only sizes and places the card.
    browser_container_ = cardCreate(root_, kListX, kListY, kListW, kListH);

    // Right column, top card: name / waveform / Format-Length-Size.
    info_panel_ = cardCreate(root_, kDetailX, kDetailY, kDetailW, kDetailH);
    lv_obj_set_style_pad_all(info_panel_, 0, LV_PART_MAIN);
    lv_obj_remove_flag(info_panel_, LV_OBJ_FLAG_SCROLLABLE);

    detail_name_ = lv_label_create(info_panel_);
    lv_obj_set_style_text_font(detail_name_, UI_FONT_TITLE, LV_PART_MAIN);
    lv_obj_set_style_text_color(detail_name_, UI_COLOR_FG, LV_PART_MAIN);
    lv_obj_set_pos(detail_name_, 16, 14);
    // Fixed height as well as width: LV_LABEL_LONG_DOT only truncates when
    // the label cannot grow, and with the height left to content a long name
    // wrapped to a second line straight across the waveform panel below.
    lv_obj_set_size(detail_name_, kDetailW - 32, kHeadlineH);
    lv_label_set_long_mode(detail_name_, LV_LABEL_LONG_DOT);
    lv_label_set_text(detail_name_, "Select a file");

    // Waveform preview of the loaded sample. Built unconditionally so the
    // panel's geometry does not shift when one appears; it simply draws its
    // zero line until there is something to show.
    EnsureEnvelopeCacheInitialised();

    lv_obj_t* wave_panel = lv_obj_create(info_panel_);
    lv_obj_remove_style_all(wave_panel);
    lv_obj_set_size(wave_panel, kWaveW, kWaveH);
    lv_obj_set_pos(wave_panel, kWaveX, kWaveY);
    // An inset well: one step darker than the card it sits in.
    lv_obj_set_style_bg_color(wave_panel, UI_COLOR_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(wave_panel, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(wave_panel, UI_BORDER_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_border_color(wave_panel, UI_COLOR_LINE, LV_PART_MAIN);
    lv_obj_remove_flag(wave_panel, LV_OBJ_FLAG_SCROLLABLE);
    waveform_ = std::make_unique<WaveformView>(wave_panel, kWaveInnerW, kWaveInnerH);

    // Says why the panel is empty. Without it an unloaded selection looks
    // identical to a preview that failed, which is the ambiguity the busy
    // overlay was criticised for elsewhere.
    waveform_hint_ = lv_label_create(info_panel_);
    lv_obj_set_style_text_font(waveform_hint_, UI_FONT_SMALL, LV_PART_MAIN);
    lv_obj_set_style_text_color(waveform_hint_, UI_COLOR_DIM, LV_PART_MAIN);
    // On the well's own colour, so the zero line does not run through the
    // words.
    lv_obj_set_style_bg_color(waveform_hint_, UI_COLOR_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(waveform_hint_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(waveform_hint_, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(waveform_hint_, 2, LV_PART_MAIN);
    lv_obj_set_pos(waveform_hint_, kWaveX + 10, kWaveY + (kWaveH / 2) - 12);
    lv_label_set_text(waveform_hint_, "Load to preview");

    // One view, the whole file: this panel does not zoom, so one coarse tier
    // serves it and stays cached cheaply across selections.
    EnvelopePanel::Config wave_cfg;
    wave_cfg.timeout_ms = kWaveTimeoutMs;
    // Fewer retries than the edit page: this is a preview beside the real
    // information, not the thing the user came to look at, and a browser that
    // keeps retrying in the background is traffic nobody asked for.
    wave_cfg.max_retries = kWaveMaxRetries;
    EnvelopeSink* sinks[] = {waveform_.get()};
    envelope_panel_.attach(wave_cfg, EspEnvelopeLink(), &GetEnvelopeCache(), sinks, 1);
    shown_sample_id_ = 0;
    shown_generation_ = 0;

    // Format / Length / Size grid: dim label + mono value per row, wrapped in
    // one container so showing/hiding the grid as a unit (see below) is a
    // single flag flip rather than one per label.
    grid_container_ = lv_obj_create(info_panel_);
    lv_obj_remove_style_all(grid_container_);
    lv_obj_set_pos(grid_container_, 0, kGridY);
    lv_obj_set_size(grid_container_, kDetailW, 3 * kGridRowH);
    lv_obj_remove_flag(grid_container_, LV_OBJ_FLAG_SCROLLABLE);
    auto gridRow = [&](int row, const char* caption, lv_obj_t** value_out) {
        const int y = row * kGridRowH;
        lv_obj_t* label = lv_label_create(grid_container_);
        lv_obj_set_style_text_font(label, UI_FONT_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(label, UI_COLOR_DIM, LV_PART_MAIN);
        lv_obj_set_pos(label, 16, y);
        lv_label_set_text(label, caption);

        lv_obj_t* value = lv_label_create(grid_container_);
        lv_obj_set_style_text_font(value, UI_FONT_MONO_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(value, UI_COLOR_FG, LV_PART_MAIN);
        lv_obj_set_pos(value, 16 + kGridLabelW, y);
        lv_obj_set_width(value, kDetailW - 32 - kGridLabelW);
        lv_label_set_long_mode(value, LV_LABEL_LONG_DOT);
        lv_label_set_text(value, "");
        *value_out = value;
    };
    gridRow(0, "Format", &format_value_);
    gridRow(1, "Length", &length_value_);
    gridRow(2, "Size", &size_value_);

    // Directory info / voice probe text shares the grid's area and
    // replaces it (hidden/shown together) for a selection the grid's three
    // fixed rows don't fit - see updateMetadata()/processDeferredUpdates_().
    metadata_label_ = lv_label_create(info_panel_);
    lv_obj_set_style_text_font(metadata_label_, UI_FONT_SMALL, LV_PART_MAIN);
    lv_obj_set_style_text_color(metadata_label_, UI_COLOR_DIM, LV_PART_MAIN);
    lv_obj_set_pos(metadata_label_, 16, kGridY);
    // Bounded height (not just width): unbounded WRAP let long voice
    // probe text (warnings appended) run past the card's bottom edge, and
    // the card clipped it mid-line rather than at a line boundary.
    // LONG_DOT truncates whole lines instead.
    lv_obj_set_size(metadata_label_, kDetailW - 32, kMetadataH);
    lv_label_set_long_mode(metadata_label_, LV_LABEL_LONG_DOT);
    lv_label_set_text(metadata_label_, "");
    lv_obj_add_flag(metadata_label_, LV_OBJ_FLAG_HIDDEN);

    if (voices_) {
        tag_filter_label_ = lv_label_create(info_panel_);
        ui_theme_apply_label_style(tag_filter_label_, false);
        lv_obj_set_style_text_font(tag_filter_label_, UI_FONT_SMALL, 0);
        lv_obj_set_pos(tag_filter_label_, 16, kFilterY);
        lv_obj_set_width(tag_filter_label_, kDetailW - 32);
        lv_label_set_text_fmt(tag_filter_label_,
                              "Filter: %s / Shift to change",
                              persistent_state_.tag_filter
                                  ? WaveX::VoiceTags::kNames[persistent_state_.tag_filter - 1]
                                  : "All");
    }

    // Hint: one line above the softkeys - the former dedicated status label
    // in the detail card, now where AUDITIONING/Track-prompt/load-status
    // text shows (updateStatus() is unchanged; only the target widget moved).
    hint_ = hintCreate(root_);
    lv_label_set_text(hint_, "Ready");

    if (voices_) {
        // Importing a chosen empty Pool slot has nowhere to pick a Track, so
        // it gets the same static card the plain Sample browser uses below,
        // naming the slot instead of "Sample Pool".
        auto* destination = cardCreate(root_, kDetailX, kLoadY, kDetailW, kLoadH);
        capsLabelCreate(destination, "IMPORT TO", 16, kLoadRowY);
        auto* label = lv_label_create(destination);
        lv_obj_set_style_text_font(label, UI_FONT_BODY, LV_PART_MAIN);
        lv_obj_set_style_text_color(label, UI_COLOR_FG, LV_PART_MAIN);
        lv_obj_set_pos(label, 16, kLoadWarnY);
        lv_obj_set_width(label, kDetailW - 32);
        lv_label_set_text_fmt(label, "Pool slot %u", pool_import_slot_ + 1u);
    } else {
        auto* destination = cardCreate(root_, kDetailX, kLoadY, kDetailW, kLoadH);
        capsLabelCreate(destination, picked_ ? "ASSIGN TO" : "LOAD & PLAY", 16, kLoadRowY);
        play_target_label_ = lv_label_create(destination);
        lv_obj_set_style_text_font(play_target_label_, UI_FONT_BODY, LV_PART_MAIN);
        lv_obj_set_style_text_color(play_target_label_, UI_COLOR_FG, LV_PART_MAIN);
        lv_obj_set_pos(play_target_label_, 16, kLoadRowY + UI_PADDING_LARGE * 2);
        lv_obj_set_width(play_target_label_, kDetailW - 32);
        if (!picked_) {
            // Load & Play claims the current Track, so the card is the touch route to
            // changing it: the Track picker, as the header's Track chip opens it.
            play_target_card_ = destination;
            lv_obj_add_flag(destination, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(
                destination,
                [](lv_event_t*) { lv_async_call(openTrackPickerAsync, nullptr); },
                LV_EVENT_CLICKED,
                nullptr);
        }
        play_target_[0] = '\0';
        onTrackChanged();
    }

    wavex_file_browser_config_t browser_config = {.root_path = persistent_state_.current_directory_path.c_str(), .filter = voices_ ? static_cast<WaveX::Protocol::BrowseFilter>(2 + persistent_state_.tag_filter) : WaveX::Protocol::BrowseFilter::Samples, .max_entries = WaveX::Protocol::BROWSE_DIRECTORY_ENTRY_LIMIT, .show_hidden = false, .comm_interface = comm_interface_};

    ESP_LOGI(TAG, "Creating file browser with root_path: %s", browser_config.root_path);

    file_browser_ = wavex_file_browser_create(browser_container_, &browser_config);
    if (!file_browser_) {
        ESP_LOGE(TAG, "Failed to create file browser");
        return;
    }

    // Refresh display-only allocator diagnostics; the backend owns admission.
    inter_mcu_request_sample_mem_status();

    wavex_file_browser_set_file_selected_callback(file_browser_, file_selected_callback, this);
    wavex_file_browser_set_file_selected_index_callback(
        file_browser_, file_selected_index_callback, this);
    wavex_file_browser_set_directory_changed_callback(
        file_browser_, directory_changed_callback, this);
    if (!voices_) {
        wavex_file_browser_set_marked_callback(file_browser_, fileIsResident, this);
        marked_pool_revision_ = inter_mcu_sample_pool_revision();
    }

    // Selection metadata below needs live widgets and may start an SFZ probe.
    is_initialized_ = true;
    audition_replies_.Expect(1);  // Uncorrelated audition keeps its latest state.
    inter_mcu_set_sample_status_listener(sample_status_callback, this);
    inter_mcu_set_sample_load_listener(sample_load_callback, this);
    inter_mcu_set_voice_status_listener(voice_status_callback, this);
    s_active_instance_ = this;

    is_playing_ = persistent_state_.is_playing;
    selected_file_index_ = persistent_state_.selected_file_index;
    current_directory_ = persistent_state_.current_directory_path;
    memset(selected_file_path_, 0, sizeof(selected_file_path_));

    ESP_LOGI(TAG,
             "=== STATE RESTORED: is_playing=%d, playing_path='%s', selected_index=%d",
             is_playing_ ? 1 : 0,
             persistent_state_.playing_sample_path.c_str(),
             selected_file_index_);

    if (file_browser_ && wavex_file_browser_get_entry_count(file_browser_) > 0) {
        wavex_file_browser_set_selection(file_browser_, persistent_state_.selected_file_index);

        const wavex_file_entry_t* selected_entry = wavex_file_browser_get_selected(file_browser_);
        if (selected_entry) {
            updateMetadata(selected_entry);
            selected_file_index_ = persistent_state_.selected_file_index;
            strncpy(selected_file_path_, selected_entry->path, sizeof(selected_file_path_) - 1);
            selected_file_path_[sizeof(selected_file_path_) - 1] = '\0';
        }
    }

    ESP_LOGI(TAG, "=== SAMPLE BROWSER ON_ENTER: Registering callback and setting active instance");
    is_initialized_ = true;

    ESP_LOGI(TAG,
             "=== SAMPLE BROWSER ON_ENTER: Initialization complete, is_playing=%d",
             is_playing_ ? 1 : 0);
}

void UISampleBrowser::onExit() {
    play_intent_.Reset();
    play_target_label_ = nullptr;
    play_target_card_ = nullptr;
    play_target_[0] = '\0';
    tag_filter_label_ = nullptr;
    // NOTE: onExit is called from UINavigator::push/pop which already holds LVGL lock
    // No need to acquire lock here

    ESP_LOGI(
        TAG, "=== SAMPLE BROWSER ON_EXIT: Starting cleanup, is_playing=%d", is_playing_ ? 1 : 0);

    // Immediately unregister callbacks and clear active instance to prevent any
    // callbacks from firing during cleanup or page transitions
    ESP_LOGI(TAG,
             "=== SAMPLE BROWSER ON_EXIT: Unregistering callback and clearing active instance");
    inter_mcu_set_sample_status_listener(nullptr, nullptr);
    inter_mcu_set_sample_load_listener(nullptr, nullptr);
    inter_mcu_set_voice_status_listener(nullptr, nullptr);
    sample_replies_.Expect(0);
    audition_replies_.Expect(0);
    voice_replies_.Expect(0);
    probe_replies_.Expect(0);
    load_request_id_.store(0);
    probe_request_id_.store(0);
    // Cancel page-local admission before destroying its widgets.
    persistent_state_.cancelLoad();
    // Detach before the widgets go: it drops the chunk listener first, so
    // the RX task cannot write through a freed page, and releases the cache's
    // run in flight, which would otherwise block every later waveform in the
    // process, not just this page's.
    envelope_panel_.detach();
    waveform_.reset();
    waveform_hint_ = nullptr;
    shown_sample_id_ = 0;
    shown_generation_ = 0;
    if (s_active_instance_ == this) {
        s_active_instance_ = nullptr;
    }

    // Mark as not initialized to prevent any stray callbacks
    is_initialized_ = false;

    // Drop anything still queued for the UI task. These flags outlive a single
    // visit - the navigator keeps the page object on its stack and calls
    // onEnter() again on the same instance - so an update left raised here was
    // replayed on re-entry against the previous visit's freed widgets and
    // entry array.
    metadata_update_pending_.store(false, std::memory_order_relaxed);
    pending_metadata_entry_valid_ = false;
    pending_metadata_text_[0] = '\0';
    status_update_pending_.store(false, std::memory_order_relaxed);
    selection_metadata_pending_.store(false, std::memory_order_relaxed);
    play_bar_update_pending_.store(false, std::memory_order_relaxed);
    softkey_refresh_pending_.store(false, std::memory_order_relaxed);

    // NOTE: Do NOT stop playback when navigating away - allow playback to continue
    // This allows users to browse other pages while audio plays in the background

    if (file_browser_) {
        // A requested directory/page is not a confirmed choice. The directory
        // callback publishes the path only after an accepted listing; retain
        // the prior selection if navigation is still pending or has failed.
        if (!wavex_file_browser_loading(file_browser_) && !file_browser_->browse_failed)
            persistent_state_.selected_file_index =
                wavex_file_browser_get_selected_index(file_browser_);
        // Note: We keep the is_playing state as-is since playback continues across page navigation

        wavex_file_browser_destroy(file_browser_);
        file_browser_ = nullptr;
    }

    if (s_active_instance_ == this) {
        s_active_instance_ = nullptr;
    }

    if (root_) {
        lv_obj_del(root_);
        root_ = nullptr;
        browser_container_ = nullptr;
        info_panel_ = nullptr;
        hint_ = nullptr;
        metadata_label_ = nullptr;
        grid_container_ = nullptr;
        format_value_ = nullptr;
        length_value_ = nullptr;
        size_value_ = nullptr;
        play_bar_ = nullptr;
    }

    ESP_LOGI(TAG, "Sample Browser page destroyed");
}

void UISampleBrowser::onInput(const InputEvent& evt) {
    switch (evt.type) {
        case InputType::EncoderLeft:
        case InputType::EncoderRight:
        case InputType::EncoderUp:
        case InputType::EncoderDown: {
            if (!file_browser_)
                break;
            // NAV_A (Left/Right) always walks one entry. NAV_B (Up/Down) walks one entry,
            // except in the Map card picker and the Samples Card view, which have no
            // Previous 20 / Next 20 keys: there NAV_B jumps a listing page.
            const bool nav_b =
                evt.type == InputType::EncoderUp || evt.type == InputType::EncoderDown;
            const int unit = nav_b && (picked_ || !voices_)
                                 ? static_cast<int>(file_browser_->entries_per_page)
                                 : 1;

            ESP_LOGD(TAG,
                     "Received %s event for file browser scrolling (delta=%d)",
                     nav_b ? "NAV_B" : "NAV_A",
                     evt.delta);

            uint32_t current_index = wavex_file_browser_get_selected_index(file_browser_);
            uint32_t entry_count = wavex_file_browser_get_entry_count(file_browser_);

            if (entry_count == 0) {
                ESP_LOGW(TAG, "No entries in file browser");
                break;
            }

            // Apply the whole accumulated movement once. A per-event cap
            // discarded detents when the UI was busy or the encoder turned fast.
            wavex_file_browser_move_selection(file_browser_, evt.steps() * unit);

            uint32_t new_index = wavex_file_browser_get_selected_index(file_browser_);
            ESP_LOGD(TAG,
                     "After nav: new_index=%u, moved=%d steps",
                     new_index,
                     (new_index != current_index) ? 1 : 0);
            break;
        }
        case InputType::ButtonPress:
        case InputType::EncoderClick: {
            if (evt.isPush() && file_browser_) {
                const auto* entry = wavex_file_browser_get_selected(file_browser_);
                if (entry && entry->is_directory)
                    openSelectedFolder();
                else if (picked_)
                    pickSample();
                else if (voices_)
                    loadSelected();
                else
                    loadAndPlay();
            }
            break;
        }
        default:
            break;
    }
}

void UISampleBrowser::changeTagFilter(uint8_t tag) {
    if (!voices_ || !file_browser_ || tag > 8)
        return;
    if (wavex_file_browser_set_filter(file_browser_,
                                      static_cast<WaveX::Protocol::BrowseFilter>(2 + tag))) {
        persistent_state_.tag_filter = tag;
        if (tag_filter_label_)
            lv_label_set_text_fmt(tag_filter_label_,
                                  "Filter: %s / Shift to change",
                                  tag ? WaveX::VoiceTags::kNames[tag - 1] : "All");
        refreshSoftkeys();
    }
}
std::array<Softkey, NUM_SOFTKEYS> UISampleBrowser::getShiftedSoftkeys() {
    // The Map card picker has nothing on Shift: both encoders walk the list (NAV_B by a page)
    // and Cancel / Use sample live on the normal row.
    // The Samples Card view is the same: Cancel / Replace live in the prompt, and NAV_B pages.
    if (picked_ || !voices_)
        return {};
    auto keys = getSoftkeys();
    const bool ready = file_browser_ && !wavex_file_browser_loading(file_browser_);
    const Softkey previous_page = {"Previous 20",
                                   [this] { wavex_file_browser_move_page(file_browser_, -1); },
                                   ready && file_browser_->selected_index > 0,
                                   "First page or reading directory"};
    const Softkey next_page = {
        "Next 20",
        [this] { wavex_file_browser_move_page(file_browser_, 1); },
        ready && file_browser_->selected_index + 1 < file_browser_->entry_count,
        "Last page or reading directory"};
    keys[1] = previous_page;
    keys[2] = next_page;
    keys[3] = {"All tags", [this] { changeTagFilter(0); }, ready, "Reading directory"};
    keys[4] = {"< Tag",
               [this] { changeTagFilter((persistent_state_.tag_filter + 8) % 9); },
               ready,
               "Reading directory"};
    keys[5] = {"Tag >",
               [this] { changeTagFilter((persistent_state_.tag_filter + 1) % 9); },
               ready,
               "Reading directory"};
    return keys;
}
// The selected entry, opened or loaded: ".." and folders navigate; a Voice file imports
// into the chosen Pool slot (the Voices > Import flow only); a sample imports into the
// Pool. The Sample browser never loads a Voice file - it lists only samples.
void UISampleBrowser::openSelectedFolder() {
    if (!file_browser_) {
        ESP_LOGW(TAG, "File browser not available");
        return;
    }
    const wavex_file_entry_t* selected = wavex_file_browser_get_selected(file_browser_);
    if (!selected) {
        ESP_LOGW(TAG, "No entry selected");
        return;
    }
    if (strcmp(selected->name, "..") == 0) {
        ESP_LOGI(TAG, "Navigating up to parent directory");
        wavex_file_browser_navigate_up(file_browser_);
        refreshSoftkeys();
        return;
    }
    if (!selected->is_directory)
        return;
    ESP_LOGI(TAG, "Navigating into directory: %s", selected->name);
    char normalized_path[96];
    const char* path_to_use = selected->path;

    // Remove any double slashes (but preserve root "/")
    if (path_to_use[0] == '/' && path_to_use[1] == '/') {
        normalized_path[0] = '/';
        int i = 2, j = 1;
        while (path_to_use[i] != '\0' && j < (int)sizeof(normalized_path) - 1) {
            if (path_to_use[i] == '/' && normalized_path[j - 1] == '/') {
                i++;
                continue;
            }
            normalized_path[j++] = path_to_use[i++];
        }
        normalized_path[j] = '\0';
        path_to_use = normalized_path;
    }

    ESP_LOGI(TAG, "Normalized path: '%s' -> '%s'", selected->path, path_to_use);
    wavex_file_browser_navigate_to(file_browser_, path_to_use);
    refreshSoftkeys();
}

void UISampleBrowser::loadSelected() {
    if (!file_browser_) {
        ESP_LOGW(TAG, "File browser not available");
        return;
    }
    const wavex_file_entry_t* selected = wavex_file_browser_get_selected(file_browser_);
    if (!selected || selected->is_directory)
        return;
    if (isVoiceFile(selected->name)) {
        // Importing into a chosen Pool slot never touches a Track.
        if (poolImportMode()) {
            ESP_LOGI(TAG, "Pool import requested for: %s", selected->name);
            if (!loadVoice(selected))
                ESP_LOGE(TAG, "Failed to request load");
        }
        return;
    }
    if (play_intent_.Busy())
        return;
    play_intent_.Reset();
    ESP_LOGI(TAG, "Sample import requested for: %s", selected->name);
    beginSampleLoad(selected);
}

void UISampleBrowser::auditionSelected() {
    ESP_LOGI(TAG, "Audition requested");
    if (!file_browser_) {
        ESP_LOGW(TAG, "File browser not available");
        return;
    }
    const wavex_file_entry_t* selected = wavex_file_browser_get_selected(file_browser_);
    if (selected && !selected->is_directory) {
        auditionSampleByIndex(wavex_file_browser_get_selected_index(file_browser_));
    } else {
        ESP_LOGW(TAG, "No valid file selected for audition");
    }
}

std::array<Softkey, NUM_SOFTKEYS> UISampleBrowser::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const wavex_file_entry_t* selected =
        file_browser_ ? wavex_file_browser_get_selected(file_browser_) : nullptr;
    const bool selected_sfz = selected && !selected->is_directory && isVoiceFile(selected->name);
    const bool selected_dir = selected && selected->is_directory;

    if (picked_) {
        keys[0] = {"Cancel",
                   [this] {
                       if (pick_finished_)
                           return;
                       pick_finished_ = true;
                       picked_(0);
                   },
                   !persistent_state_.loading() && !pick_finished_,
                   "Waiting for sample load"};
    }
    if (file_browser_ && file_browser_->browse_failed) {
        keys[1] = {"Retry", [this] {
                       wavex_file_browser_refresh(file_browser_);
                       refreshSoftkeys();
                   }};
        return keys;
    }

    Softkey audition;
    if (is_playing_) {
        audition = {"Stop", [this]() {
                        ESP_LOGI(TAG, "Stop audition requested");
                        stopAudition(); } };
    } else if (selected_sfz) {
        audition = {"Audition", nullptr, false, "Load a Voice to play it"};
    } else {
        audition = {"Audition",
                    [this]() { auditionSelected(); },
                    selected && !selected_dir,
                    "Select a sample"};
    }

    if (picked_) {
        const bool ready = !persistent_state_.loading() && !pick_finished_ && !picked_sample_;
        keys[1] = audition;
        keys[5] = {selected_dir ? "Open folder" : "Use sample",
                   [this, selected_dir] {
                       if (selected_dir)
                           openSelectedFolder();
                       else
                           pickSample();
                   },
                   selected && ready,
                   "Select a sample / wait for load"};
        keys[5].role = SoftkeyRole::Primary;
        return keys;
    }
    if (!voices_) {
        const bool busy = persistent_state_.loading() || play_intent_.Busy();
        const bool confirm = play_intent_.phase == SamplePlayIntent::Phase::Confirm;
        char action[24];
        std::snprintf(action, sizeof(action), "Replace T%u", play_intent_.before.track + 1u);
        keys[1] = {selected_dir ? "Open folder" : "Load & Play",
                   [this, selected_dir]() {
                       if (selected_dir)
                           openSelectedFolder();
                       else
                           loadAndPlay();
                   },
                   selected && !busy,
                   busy ? "Waiting for the sample and Track" : "Select a sample or folder",
                   false,
                   SoftkeyRole::Primary};
        keys[2] = audition;
        keys[3] = {"Load",
                   [this]() { loadSelected(); },
                   selected && !selected_dir && !busy && !confirm,
                   "Imports to memory without changing a Track"};
        // Cancel takes slot 0 while the Replace prompt owns the row (the Samples tab's
        // Memory/Card toggle yields it); see ui-architecture.md "Back and softkeys".
        // Confirm sits in slot 5 and the rest of the row is empty.
        if (confirm) {
            keys = {};
            keys[0] = {"Cancel", [this] { cancelPlay("Track unchanged"); }};
            keys[5] = {action,
                       [this]() { loadAndPlay(); },
                       selected && !busy,
                       "Waiting for the sample and Track",
                       false,
                       SoftkeyRole::Primary};
        }
        // Both encoders walk the list (NAV_B by a listing page); Shift is empty.
        return keys;
    }

    // Voices > Import: one dual-purpose key opens a folder or imports the Voice file
    // into the chosen Pool slot.
    char import_slot_label[24] = "Import";
    if (selected_sfz)
        snprintf(import_slot_label,
                 sizeof(import_slot_label),
                 "Import to slot %u",
                 pool_import_slot_ + 1u);
    keys[2] = {selected_dir ? "Open" : import_slot_label, [this]() {
                   const wavex_file_entry_t* entry =
                       file_browser_ ? wavex_file_browser_get_selected(file_browser_) : nullptr;
                   if (entry && (entry->is_directory || strcmp(entry->name, "..") == 0))
                       openSelectedFolder();
                   else
                       loadSelected();
               }};
    keys[2].role = SoftkeyRole::Primary;
    if (persistent_state_.loading()) {
        keys[2].enabled = false;
        keys[2].why = "Waiting for the Sample import result";
    }
    if (selected_sfz && (!sfz_probe_ready_ || !sfz_probe_loadable_)) {
        keys[2].enabled = false;
        keys[2].why = sfz_probe_ready_ ? "Resolve voice warnings before loading"
                                       : "Inspecting referenced WAV files";
    }
    if (load_request_id_.load(std::memory_order_acquire)) {
        keys[2].enabled = false;
        keys[2].why = "Waiting for the Voice load result";
    }
    keys[1] = {"Saved", [this] {
                   if (file_browser_)
                       wavex_file_browser_navigate_to(file_browser_, "/wavex/voices");
               }};
    keys[5] = {"Root", [this] {
                   if (file_browser_)
                       wavex_file_browser_navigate_to(file_browser_, "/");
               }};
    return keys;
}

void UISampleBrowser::file_selected_callback(const wavex_file_entry_t* entry, void* user_data) {
    UISampleBrowser* browser = static_cast<UISampleBrowser*>(user_data);
    if (!browser || !entry)
        return;

    ESP_LOGI(TAG, "File selected: %s", entry->name);
    if (browser->play_intent_.phase == SamplePlayIntent::Phase::Confirm)
        browser->cancelPlay("Selection changed; choose Load & Play again");
    browser->updateMetadata(entry);
    strncpy(browser->selected_file_path_, entry->path, sizeof(browser->selected_file_path_) - 1);
    browser->selected_file_path_[sizeof(browser->selected_file_path_) - 1] = '\0';
}

void UISampleBrowser::file_selected_index_callback(uint32_t file_index,
                                                   const wavex_file_entry_t* entry,
                                                   void* user_data) {
    UISampleBrowser* browser = static_cast<UISampleBrowser*>(user_data);
    if (!browser || !entry)
        return;

    // The one INFO line the scroll path keeps: where the selection landed.
    ESP_LOGI(TAG, "File selected by index %lu: %s", (unsigned long)file_index, entry->name);
    if (browser->play_intent_.phase == SamplePlayIntent::Phase::Confirm)
        browser->cancelPlay("Selection changed; choose Load & Play again");
    browser->updateMetadata(entry);
    browser->selected_file_index_ = file_index;
    browser->persistent_state_.selectFile(file_index, entry->name);
    // The full path, as the load path and the backend's records have it.
    // This stored the bare NAME, so the preview compared "/dir/file.wav"
    // with "file.wav", never matched, and the detail panel's waveform never
    // appeared for a selection made by scrolling - which is every selection.
    strncpy(browser->selected_file_path_, entry->path, sizeof(browser->selected_file_path_) - 1);
    browser->selected_file_path_[sizeof(browser->selected_file_path_) - 1] = '\0';
}

void UISampleBrowser::directory_changed_callback(const char* path, void* user_data) {
    UISampleBrowser* browser = static_cast<UISampleBrowser*>(user_data);
    if (!browser || !path)
        return;

    ESP_LOGI(
        TAG, "Directory changed to: %s (current: %s)", path, browser->current_directory_.c_str());

    const bool changed = browser->current_directory_ != path;
    browser->current_directory_ = path;
    if (changed) {
        browser->persistent_state_.changeDirectory(path);
        browser->selected_file_index_ = 0;
    } else if (browser->file_browser_->entry_count) {
        // Initial re-entry and tag refreshes should retain their selection.
        // The accepted listing supplies the new bound before metadata loads.
        browser->selected_file_index_ =
            std::min(browser->selected_file_index_, browser->file_browser_->entry_count - 1);
    }
    memset(browser->selected_file_path_, 0, sizeof(browser->selected_file_path_));
    browser->sfz_selected_ = false;
    browser->sfz_probe_ready_ = false;
    browser->sfz_probe_loadable_ = false;
    browser->sfz_sample_count_ = 0;
    browser->sfz_probe_path_[0] = '\0';
    browser->probe_request_id_.store(0, std::memory_order_release);
    browser->probe_replies_.Expect(0);

    strcpy(browser->pending_metadata_text_, "Select a file to view metadata");
    browser->pending_metadata_entry_valid_ = false;
    browser->metadata_update_pending_.store(true, std::memory_order_release);
    wavex_ui_mark_content_changed();

    // Show metadata for the selected file once the listing has landed. This
    // runs while applying a queued directory reply; processDeferredUpdates_()
    // reads the selection and updates the label on the UI task.
    browser->selection_metadata_pending_.store(true, std::memory_order_release);

    char status_text[256];
    if (browser->is_playing_ && !browser->persistent_state_.playing_sample_path.empty()) {
        snprintf(status_text,
                 sizeof(status_text),
                 "Playing: %s",
                 browser->persistent_state_.playing_sample_path.c_str());
        ESP_LOGI(TAG,
                 "Directory changed: Showing playing status for %s",
                 browser->persistent_state_.playing_sample_path.c_str());
    } else {
        snprintf(status_text, sizeof(status_text), "Browsing: %s", path);
        ESP_LOGI(TAG,
                 "Directory changed: Showing browsing status (is_playing=%d, path_empty=%d)",
                 browser->is_playing_ ? 1 : 0,
                 browser->persistent_state_.playing_sample_path.empty() ? 1 : 0);
    }
    browser->updateStatus(status_text);
}

void UISampleBrowser::updateStatus(const char* status) {
    if (!status)
        return;

    if (!is_initialized_ || !hint_ || !root_) {
        ESP_LOGW(TAG, "updateStatus called but UI not ready - status: %s", status);
        return;
    }

    // Store status text for deferred update (may be called from non-LVGL context)
    strncpy(pending_status_text_, status, sizeof(pending_status_text_) - 1);
    pending_status_text_[sizeof(pending_status_text_) - 1] = '\0';
    status_update_pending_.store(true, std::memory_order_release);
    wavex_ui_mark_content_changed();
    ESP_LOGD(TAG, "Status update queued: %s", status);
}

void UISampleBrowser::updateMetadata(const wavex_file_entry_t* entry) {
    if (!entry)
        return;

    if (!is_initialized_ || !metadata_label_ || !root_) {
        ESP_LOGW(TAG, "updateMetadata called but UI not ready - entry: %s", entry->name);
        return;
    }

    const bool selected_sfz = !entry->is_directory && isVoiceFile(entry->name);
    sfz_selected_ = selected_sfz;
    if (selected_sfz) {
        if (strncmp(sfz_probe_path_, entry->path, sizeof(sfz_probe_path_)) != 0) {
            requestVoiceProbe(entry);
        }
    } else {
        sfz_probe_ready_ = false;
        sfz_probe_loadable_ = false;
        sfz_sample_count_ = 0;
        sfz_probe_path_[0] = '\0';
        probe_request_id_.store(0, std::memory_order_release);
        probe_replies_.Expect(0);
    }
    refreshSoftkeys();

    // Copy the entry for the deferred update (may be called from non-LVGL
    // context). A pointer would dangle: the browser's entry array is rewritten
    // per browse page in the UI domain and freed by onExit().
    pending_metadata_entry_ = *entry;
    pending_metadata_entry_valid_ = true;
    metadata_update_pending_.store(true, std::memory_order_release);
    wavex_ui_mark_content_changed();
    ESP_LOGD(TAG, "Metadata update queued for: %s", entry->name);
}

void UISampleBrowser::showDetailGrid(bool show) {
    if (!grid_container_ || !metadata_label_)
        return;
    if (lv_obj_has_flag(grid_container_, LV_OBJ_FLAG_HIDDEN) != show)
        return;  // already in the requested state
    if (show) {
        lv_obj_remove_flag(grid_container_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(metadata_label_, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(grid_container_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(metadata_label_, LV_OBJ_FLAG_HIDDEN);
    }
}

// UI task. Only a resident sample has an envelope to fetch - MSG_ENVELOPE_REQ
// is served from sample RAM - so the question is which resident sample, if
// any, the highlighted file is. Two answers, in order:
//   - the one this browser last loaded, once the backend has confirmed it.
//     Until LOAD_COMPLETE last_load_sample_id is the browser's request tag,
//     which the backend does not know: a request sent against it was dropped
//     unanswered, and the real id then had to wait out the whole timeout
//     before it could be asked for. MSG_SAMPLE_META always precedes
//     LOAD_COMPLETE, so waiting for the record costs nothing;
//   - failing that, whichever record carries this path. That is a sample
//     resident since before this boot, or one loaded by another page, which
//     "Load to preview" used to demand be loaded again to be seen.
// The lookup is cached by what it was made from, and while it has no answer
// it is retried every so often for a record that arrives later.
void UISampleBrowser::serviceSampleSession() {
    const auto session = inter_mcu_sample_session();
    if (persistent_state_.sample_session_epoch != session.epoch) {
        play_intent_.Reset();
        picked_sample_ = 0;
        persistent_state_.sample_session_epoch = session.epoch;
        persistent_state_.last_load_sample_id = 0;
        persistent_state_.last_load_result_request_id = 0;
        persistent_state_.last_load_sample_path.clear();
        const bool loading = persistent_state_.loading();
        persistent_state_.cancelLoad();
        sample_replies_.Expect(0);
        audition_replies_.Expect(1);
        if (loading)
            BusyOverlay::hide();
        persistent_state_.is_playing = false;
        resolved_sample_id_ = resolved_from_load_id_ = shown_sample_id_ = 0;
        resolved_path_[0] = 0;
        envelope_panel_.clearSample();
        GetEnvelopeCache().bindSession(session.boot, session.epoch);
    }
}

uint16_t UISampleBrowser::resolveSelectedSample(WaveX::Protocol::SampleMetadata& meta) {
    serviceSampleSession();
    if (!inter_mcu_sample_session().boot)
        return 0;
    if (!selected_file_path_[0]) {
        return 0;
    }
    const uint16_t load_id = persistent_state_.last_load_sample_id;
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    const bool stale = strcmp(resolved_path_, selected_file_path_) != 0 ||
                       resolved_from_load_id_ != load_id ||
                       (resolved_sample_id_ == 0 && (int32_t)(now - resolve_retry_at_ms_) >= 0);
    if (stale) {
        constexpr uint32_t kResolveRetryMs = 1000;
        strncpy(resolved_path_, selected_file_path_, sizeof(resolved_path_) - 1);
        resolved_path_[sizeof(resolved_path_) - 1] = '\0';
        resolved_from_load_id_ = load_id;
        resolved_sample_id_ = 0;
        resolve_retry_at_ms_ = now + kResolveRetryMs;
        if (load_id != 0 && persistent_state_.last_load_sample_path == selected_file_path_ &&
            inter_mcu_get_sample_meta(load_id, &meta)) {
            resolved_sample_id_ = load_id;
        } else if (inter_mcu_find_sample_meta_by_name(selected_file_path_, &meta)) {
            resolved_sample_id_ = meta.sample_id;
        }
    }
    if (resolved_sample_id_ == 0) {
        return 0;
    }
    // An unload (Manage tab) drops the record; the preview goes with it.
    if (!inter_mcu_get_sample_meta(resolved_sample_id_, &meta) || meta.total_frames == 0) {
        resolved_sample_id_ = 0;
        return 0;
    }
    return resolved_sample_id_;
}

// UI task. Keeps the preview in step with what is resident and selected. The
// panel does the asking and drawing; this decides only WHICH sample, if any,
// and runs the hint label.
void UISampleBrowser::serviceWaveform() {
    if (!waveform_ || !is_initialized_ || !envelope_panel_.attached()) {
        return;
    }

    WaveX::Protocol::SampleMetadata meta;
    const uint16_t sample_id = resolveSelectedSample(meta);
    if (sample_id == 0) {
        if (shown_sample_id_ != 0) {
            envelope_panel_.clearSample();
            shown_sample_id_ = 0;
            shown_generation_ = 0;
        }
        if (waveform_hint_) {
            lv_obj_remove_flag(waveform_hint_, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    if (!envelope_panel_.hasSample() || sample_id != shown_sample_id_ ||
        meta.generation != shown_generation_) {
        shown_sample_id_ = sample_id;
        shown_generation_ = meta.generation;
        waveform_->setMonoLabel(meta.channels == 1 ? 0 : meta.channel_mode);
        envelope_panel_.setWindow(0, 0, meta.total_frames);
        envelope_panel_.setSample(
            sample_id, meta.generation, meta.total_frames, meta.backend_session);
    }

    // Silent on retry and give-up by design. The edit page says so on its
    // status line because the waveform is what that page is for; here it is
    // a preview beside the real information, and a browser narrating its own
    // background traffic is noise. The hint stays up until something draws.
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (envelope_panel_.service(now) == EnvelopePanel::Event::Drawn && waveform_hint_ &&
        envelope_panel_.drawn(0)) {
        lv_obj_add_flag(waveform_hint_, LV_OBJ_FLAG_HIDDEN);
    }
}

void UISampleBrowser::processDeferredUpdates() {
    if (s_active_instance_) {
        ESP_LOGD(TAG, "processDeferredUpdates: calling processDeferredUpdates_()");
        s_active_instance_->processDeferredUpdates_();
    } else {
        ESP_LOGD(TAG, "processDeferredUpdates: no active instance");
    }
}

// A terminal reply the link dropped would leave the page waiting for good: the probe
// holds Import disabled on "Inspecting voice references...". Ask again, bounded.
void UISampleBrowser::serviceRequestRetries() {
    const uint32_t now = lv_tick_get();
    const uint32_t probe_id = probe_request_id_.load(std::memory_order_acquire);
    if (probe_id && !sfz_probe_ready_ && uint32_t(now - probe_asked_at_) >= kRequestRetryMs) {
        if (probe_retries_ < kProbeRetries) {
            ++probe_retries_;
            probe_asked_at_ = now;
            ESP_LOGW(TAG, "Voice probe %lu unanswered, asking again", (unsigned long)probe_id);
            inter_mcu_send_voice_op(
                probe_id, getCurrentTrack(), WaveX::Protocol::VOICE_OP_SFZ_PROBE, sfz_probe_path_);
        } else {
            // Forget the path too: selecting the file again starts a fresh probe.
            ESP_LOGE(TAG, "Voice probe %lu never answered", (unsigned long)probe_id);
            probe_request_id_.store(0, std::memory_order_release);
            probe_replies_.Expect(0);
            sfz_probe_path_[0] = '\0';
            sfz_probe_ready_ = true;
            sfz_probe_loadable_ = false;
            updateStatus("Voice inspection timed out. Select the file again.");
            refreshSoftkeys();
        }
    }
    const uint32_t load_id = load_request_id_.load(std::memory_order_acquire);
    if (load_id && load_retries_ < kLoadRetries && uint32_t(now - load_asked_at_) >= 5000) {
        ++load_retries_;
        load_asked_at_ = now;
        ESP_LOGW(TAG, "Voice load %lu unanswered, asking again", (unsigned long)load_id);
        inter_mcu_send_voice_op(
            load_id, load_slot_, WaveX::Protocol::VOICE_OP_SFZ_LOAD, load_path_, load_flags_);
    }
}

void UISampleBrowser::processDeferredUpdates_() {
    serviceSampleSession();
    // A load, unload or edit changed what is resident: redraw the dots.
    if (file_browser_ && !voices_) {
        const uint32_t pool = inter_mcu_sample_pool_revision();
        if (pool != marked_pool_revision_) {
            marked_pool_revision_ = pool;
            wavex_file_browser_restyle(file_browser_);
        }
    }
    WaveX::Protocol::SampleLoadReply sample;
    if (audition_replies_.Take(sample))
        applySampleStatus(sample, this);
    if (sample_replies_.Take(sample))
        applySampleStatus(sample, this);
    WaveX::Protocol::VoiceStatusMessage voice;
    if (probe_replies_.Take(voice))
        applyVoiceStatus(voice, this);
    if (voice_replies_.Take(voice))
        applyVoiceStatus(voice, this);
    if (picked_ && picked_sample_) {
        const auto sample = picked_sample_;
        picked_sample_ = 0;
        pick_finished_ = true;
        picked_(sample);  // owner consumes the result on its next service pass
        return;
    }
    if (picked_ && persistent_state_.loading() &&
        uint32_t(lv_tick_get() - pick_started_) >= 120000u) {
        persistent_state_.cancelLoad();
        BusyOverlay::failure("Load unconfirmed", "Check Memory before trying again.");
        updateStatus("Load unconfirmed. Cancel or choose a sample again.");
        refreshSoftkeys();
    }
    if (servicePlay())
        return;  // navigation retired this browser
    serviceRequestRetries();
    if (load_request_id_.load(std::memory_order_acquire) &&
        uint32_t(lv_tick_get() - voice_load_started_at_) >= 120000) {
        load_request_id_.store(0, std::memory_order_release);
        voice_replies_.Expect(0);
        BusyOverlay::failure("Voice result unconfirmed",
                             "Check the Voice Pool slot before importing again.");
        updateStatus("Import result unconfirmed; check the Voice Pool slot");
        refreshSoftkeys();
    }

    // This should be called from UI task loop with LVGL lock held

    // The waveform rides the existing UI-task pass rather than adding an
    // lv_timer of its own: this already runs at the cadence a preview needs,
    // and one fewer timer is one fewer thing to tear down on exit.
    serviceWaveform();
    const bool loading = file_browser_ && wavex_file_browser_loading(file_browser_);
    if (loading != tag_loading_) {
        tag_loading_ = loading;
        refreshSoftkeys();
    }

    if (status_update_pending_.load(std::memory_order_acquire) && hint_) {
        labelSet(hint_, pending_status_text_);
        status_update_pending_.store(false, std::memory_order_relaxed);
        ESP_LOGD(TAG, "Status label updated: %s", pending_status_text_);
    }

    // Playback position published by the sample-status callback.
    if (play_bar_update_pending_.load(std::memory_order_acquire)) {
        play_bar_update_pending_.store(false, std::memory_order_relaxed);
        if (play_bar_ && lv_obj_is_valid(play_bar_)) {
            lv_bar_set_value(
                play_bar_, pending_play_bar_pct_.load(std::memory_order_relaxed), LV_ANIM_OFF);
        }
    }

    // Softkey labels track is_playing_, which the status callback flips.
    if (softkey_refresh_pending_.exchange(false, std::memory_order_acquire)) {
        if (is_initialized_ && root_) {
            UINavigator::instance().refreshSoftkeys();
        }
    }

    // A directory listing landed: re-read the selection so metadata shows the
    // entry the cursor is actually on.
    if (selection_metadata_pending_.exchange(false, std::memory_order_acquire)) {
        if (file_browser_ && is_initialized_) {
            const uint32_t entry_count = wavex_file_browser_get_entry_count(file_browser_);
            if (entry_count > 0 && selected_file_index_ < entry_count) {
                wavex_file_browser_set_selection(file_browser_, selected_file_index_);
                const wavex_file_entry_t* selected_entry =
                    wavex_file_browser_get_selected(file_browser_);
                if (selected_entry) {
                    updateMetadata(selected_entry);
                }
            }
        }
    }

    // The breadcrumb's "n / total" counter and mount state now live in
    // file_browser_ itself (fb_update_counter(), called from its own
    // selection/rebuild paths) - nothing left to poll here.
    if (file_browser_) {
        wavex_file_browser_update_loading_row(file_browser_);
    }

    if (metadata_update_pending_.load(std::memory_order_acquire) && metadata_label_) {
        char info_text[512];

        if (pending_metadata_entry_valid_) {
            const wavex_file_entry_t* entry = &pending_metadata_entry_;

            if (entry->is_directory) {
                ESP_LOGD(TAG,
                         "=== METADATA: Directory - name='%s', path='%s'",
                         entry->name,
                         entry->path);
                showDetailGrid(false);
                snprintf(info_text,
                         sizeof(info_text),
                         "Directory Information:\n"
                         "Name: %.47s\n"
                         "Type: Directory\n"
                         "Path: %.95s\n\n"
                         "Use Select to enter directory",
                         entry->name,
                         entry->path);
            } else {
                ESP_LOGD(TAG,
                         "=== METADATA: File - name='%s', size=%lu, path='%s'",
                         entry->name,
                         (unsigned long)entry->size_bytes,
                         entry->path);

                if (isVoiceFile(entry->name)) {
                    showDetailGrid(false);
                    snprintf(info_text,
                             sizeof(info_text),
                             "Voice\nInspecting referenced WAV files...\n\n"
                             "Audition is unavailable for voices.");
                    if (detail_name_ && lv_obj_is_valid(detail_name_)) {
                        lv_label_set_text(detail_name_, entry->name);
                    }
                    lv_label_set_text(metadata_label_, info_text);
                    metadata_update_pending_.store(false, std::memory_order_relaxed);
                    pending_metadata_entry_valid_ = false;
                    return;
                }

                char size_str[32];
                if (entry->size_bytes < 1024) {
                    snprintf(size_str, sizeof(size_str), "%lu B", entry->size_bytes);
                } else if (entry->size_bytes < 1024 * 1024) {
                    snprintf(size_str,
                             sizeof(size_str),
                             "%.1f KB",
                             static_cast<float>(entry->size_bytes) / 1024.0f);
                } else {
                    snprintf(size_str,
                             sizeof(size_str),
                             "%.1f MB",
                             static_cast<float>(entry->size_bytes) / (1024.0f * 1024.0f));
                }

                // Use WAV metadata from the file entry (provided by backend)
                char duration_str[32] = "Unknown";
                char sample_rate_str[32] = "Unknown";
                char channels_str[32] = "Unknown";
                char bit_depth_str[32] = "Unknown";

                if (entry->bits_per_sample > 0) {
                    snprintf(bit_depth_str,
                             sizeof(bit_depth_str),
                             "%u-bit",
                             (unsigned)entry->bits_per_sample);
                }

                if (entry->sample_rate > 0) {
                    uint32_t duration_ms = entry->duration_ms;
                    if (duration_ms >= 60000) {  // >= 1 minute
                        int minutes = duration_ms / 60000;
                        int seconds = (duration_ms % 60000) / 1000;
                        snprintf(duration_str, sizeof(duration_str), "%dm %ds", minutes, seconds);
                    } else if (duration_ms >= 1000) {
                        snprintf(duration_str,
                                 sizeof(duration_str),
                                 "%.1fs",
                                 static_cast<float>(duration_ms) / 1000.0f);
                    } else {
                        snprintf(duration_str, sizeof(duration_str), "%lums", duration_ms);
                    }

                    if (entry->sample_rate >= 1000) {
                        snprintf(sample_rate_str,
                                 sizeof(sample_rate_str),
                                 "%.1f kHz",
                                 static_cast<float>(entry->sample_rate) / 1000.0f);
                    } else {
                        snprintf(sample_rate_str,
                                 sizeof(sample_rate_str),
                                 "%lu Hz",
                                 (unsigned long)entry->sample_rate);
                    }

                    if (entry->channels == 1) {
                        snprintf(channels_str, sizeof(channels_str), "Mono");
                    } else if (entry->channels == 2) {
                        snprintf(channels_str, sizeof(channels_str), "Stereo");
                    } else {
                        snprintf(channels_str, sizeof(channels_str), "%u ch", entry->channels);
                    }

                    ESP_LOGD(TAG,
                             "=== WAV METADATA: duration='%s', rate='%s', channels='%s', bits=%s",
                             duration_str,
                             sample_rate_str,
                             channels_str,
                             bit_depth_str);
                } else {
                    ESP_LOGD(TAG, "No WAV metadata available for: %s", entry->name);
                }

                // Format / Length / Size grid (design 2d). The design's third
                // row - "Data offset 44 (aligned)" - is NOT here: data_start
                // is not carried by FileEntryWire or SampleMetadata, and
                // inventing a number for the one field that correlated with
                // the stutter would be worse than omitting it. Plumbing it is
                // a roadmap item.
                showDetailGrid(true);
                char format_text[64];
                snprintf(format_text,
                         sizeof(format_text),
                         "%s / %s / %s",
                         sample_rate_str,
                         bit_depth_str,
                         channels_str);
                labelSet(format_value_, format_text);
                labelSet(length_value_, duration_str);
                labelSet(size_value_, size_str);
            }

            if (detail_name_ && lv_obj_is_valid(detail_name_)) {
                lv_label_set_text(detail_name_, entry->name);
            }
            if (entry->is_directory) {
                lv_label_set_text(metadata_label_, info_text);
            }

            metadata_update_pending_.store(false, std::memory_order_relaxed);
            pending_metadata_entry_valid_ = false;
            ESP_LOGD(TAG, "Metadata label updated for: %s", entry->name);
        } else if (strlen(pending_metadata_text_) > 0) {
            showDetailGrid(false);
            lv_label_set_text(metadata_label_, pending_metadata_text_);
            metadata_update_pending_.store(false, std::memory_order_relaxed);
            pending_metadata_text_[0] = '\0';
            ESP_LOGD(TAG, "Metadata label updated with pending text");
        }
    }

    if (file_browser_) {
        wavex_file_browser_process_pending_updates(file_browser_);
    }

    if (voice_status_update_pending_.exchange(false, std::memory_order_acquire)) {
        taskENTER_CRITICAL(&voice_status_lock_);
        const WaveX::Protocol::VoiceStatusMessage status = pending_voice_status_;
        taskEXIT_CRITICAL(&voice_status_lock_);
        if (status.op == WaveX::Protocol::VOICE_OP_SFZ_PROBE &&
            status.request_id == probe_request_id_.load(std::memory_order_acquire)) {
            sfz_probe_ready_ = status.state == WaveX::Protocol::VOICE_STATUS_PROBE_COMPLETE ||
                               status.state == WaveX::Protocol::VOICE_STATUS_FAILED;
            sfz_probe_loadable_ =
                status.state == WaveX::Protocol::VOICE_STATUS_PROBE_COMPLETE && status.flags == 0;
            sfz_sample_count_ = status.sample_count;

            char total[32], available[32], text[512];
            formatBytes(status.total_bytes, total, sizeof(total));
            formatBytes(status.available_bytes, available, sizeof(available));
            int used = snprintf(text,
                                sizeof(text),
                                "Voice\nZones     %u\nSamples   %u\n"
                                "Total     %s\nAvailable %s",
                                (unsigned)status.zone_count,
                                (unsigned)status.sample_count,
                                total,
                                available);
            if (status.flags & WaveX::Protocol::VOICE_STATUS_MISSING_FILES) {
                used += snprintf(text + std::min(used, static_cast<int>(sizeof(text) - 1)),
                                 sizeof(text) - std::min(used, static_cast<int>(sizeof(text) - 1)),
                                 "\n\nWARNING: %u referenced WAV%s not found; total is incomplete.",
                                 (unsigned)status.missing_count,
                                 status.missing_count == 1 ? " was" : "s were");
            }
            if (status.flags & WaveX::Protocol::VOICE_STATUS_EXCEEDS_MEMORY) {
                used += snprintf(text + std::min(used, static_cast<int>(sizeof(text) - 1)),
                                 sizeof(text) - std::min(used, static_cast<int>(sizeof(text) - 1)),
                                 "\n\nWARNING: total exceeds available voice memory.");
            }
            if (status.flags & WaveX::Protocol::VOICE_STATUS_INVALID_FILES) {
                snprintf(text + std::min(used, static_cast<int>(sizeof(text) - 1)),
                         sizeof(text) - std::min(used, static_cast<int>(sizeof(text) - 1)),
                         "\n\nWARNING: %u WAV%s unsupported.",
                         (unsigned)status.invalid_count,
                         status.invalid_count == 1 ? " is" : "s are");
            }
            if (status.state == WaveX::Protocol::VOICE_STATUS_FAILED && status.flags == 0) {
                snprintf(text, sizeof(text), "Voice inspection failed (error %u).", status.error);
            }
            showDetailGrid(false);
            if (metadata_label_ && lv_obj_is_valid(metadata_label_)) {
                lv_label_set_text(metadata_label_, text);
            }
            updateStatus(sfz_probe_loadable_ ? "Voice ready to load" : "Voice has load warnings");
            refreshSoftkeys();
        }
    }
}

bool UISampleBrowser::auditionSampleByIndex(uint32_t file_index) {
    ESP_LOGI(TAG,
             "=== SAMPLE PLAY INDEX OPERATION: About to audition sample by index: %lu, current "
             "is_playing=%d ===",
             (unsigned long)file_index,
             is_playing_ ? 1 : 0);

    esp_err_t result =
        comm_interface_ ? comm_interface_->sendSamplePlayRequest(file_index) : ESP_FAIL;
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "Failed to send sample play index request: %d", result);
        return false;
    }

    ESP_LOGI(TAG, "=== SAMPLE PLAY INDEX OPERATION: Request sent successfully ===");
    is_playing_ = true;

    const wavex_file_entry_t* entry = wavex_file_browser_get_entry(file_browser_, file_index);
    std::string filename = entry ? entry->name : "Unknown";

    persistent_state_.startPlayback(file_index, filename);
    // Auditioning does not change which file is selected, and the selection's
    // path is what the waveform panel matches the loaded sample against.
    if (entry) {
        snprintf(selected_file_path_, sizeof(selected_file_path_), "%s", entry->path);
    }

    ESP_LOGI(TAG,
             "=== STARTED PLAYBACK: index=%d, filename='%s', persistent_path='%s'",
             file_index,
             filename.c_str(),
             persistent_state_.playing_sample_path.c_str());

    char status_text[256];
    snprintf(status_text, sizeof(status_text), "Playing: %s", filename.c_str());
    updateStatus(status_text);

    refreshSoftkeys();

    return true;
}

bool UISampleBrowser::stopAudition() {
    ESP_LOGI(TAG,
             "=== SAMPLE STOP OPERATION: Stopping sample, current is_playing=%d ===",
             is_playing_ ? 1 : 0);

    if (!is_playing_)
        return false;

    ESP_LOGI(TAG, "=== SAMPLE STOP OPERATION: Confirmed playing, proceeding with stop ===");

    esp_err_t result = comm_interface_ ? comm_interface_->sendSampleStopRequest() : ESP_FAIL;
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "Failed to send sample stop request: %d", result);
        is_playing_ = false;
        updateStatus("Error: Stop failed");
        return false;
    }

    ESP_LOGI(TAG, "=== SAMPLE STOP OPERATION: Request sent successfully ===");

    // Don't immediately change is_playing - wait for response callback
    updateStatus("Stopping...");

    return true;
}

void UISampleBrowser::refreshSoftkeys() {
    if (!is_initialized_ || !root_) {
        ESP_LOGW(TAG, "refreshSoftkeys called but UI not ready");
        return;
    }

    // Queued rather than applied here: this is reached from the sample-status
    // callback on the UART task as well as from UI-task code, and rebuilding
    // the softkey row touches widgets. processDeferredUpdates_() applies it on
    // the UI task under the LVGL lock.
    //
    // This used to lv_async_call() instead, which is not a way out of the wrong
    // task: lv_async_call itself allocates and links an lv_timer, so calling it
    // off the LVGL context races the timer list it is trying to defer onto.
    softkey_refresh_pending_.store(true, std::memory_order_release);
    wavex_ui_mark_content_changed();
}

void UISampleBrowser::sample_status_callback(
    uint16_t id, uint8_t state, uint32_t rate, uint8_t channels, uint32_t frames, void* user_data) {
    // Legacy status is audition-only here. Uncorrelated load messages must
    // never finish, fail or update progress for a typed frontend request.
    if (WaveX::Protocol::IsSampleLoadState(state))
        return;
    auto* browser = static_cast<UISampleBrowser*>(user_data);
    WaveX::Protocol::SampleLoadReply reply;
    reply.status = {id, state, channels, rate, frames};
    if (browser)
        browser->audition_replies_.Publish(1, reply, false);
    wavex_ui_mark_content_changed();
}

void UISampleBrowser::sample_load_callback(const WaveX::Protocol::SampleLoadReply& reply,
                                           void* user_data) {
    auto* browser = static_cast<UISampleBrowser*>(user_data);
    if (browser && WaveX::Protocol::IsSampleLoadState(reply.status.state)) {
        const bool terminal = reply.status.state != WaveX::Protocol::SAMPLE_STATUS_LOAD_PROGRESS;
        browser->sample_replies_.Publish(reply.request_id, reply, terminal);
    }
    wavex_ui_mark_content_changed();
}

void UISampleBrowser::voice_status_callback(const WaveX::Protocol::VoiceStatusMessage& status,
                                            void* user_data) {
    auto* browser = static_cast<UISampleBrowser*>(user_data);
    if (browser) {
        using namespace WaveX::Protocol;
        if (status.op == VOICE_OP_SFZ_PROBE) {
            if (status.state == VOICE_STATUS_PROBE_COMPLETE || status.state == VOICE_STATUS_FAILED)
                browser->probe_replies_.Publish(status.request_id, status, true);
        } else if (status.op == VOICE_OP_SFZ_LOAD) {
            const bool terminal =
                status.state == VOICE_STATUS_LOAD_COMPLETE || status.state == VOICE_STATUS_FAILED;
            if (terminal || status.state == VOICE_STATUS_LOAD_BEGIN ||
                status.state == VOICE_STATUS_LOAD_PROGRESS)
                browser->voice_replies_.Publish(status.request_id, status, terminal);
        }
    }
    wavex_ui_mark_content_changed();
}

void UISampleBrowser::applySampleStatus(const WaveX::Protocol::SampleLoadReply& reply,
                                        void* user_data) {
    const auto sample_id = reply.status.sample_id;
    const auto state = reply.status.state;
    const auto sample_rate = reply.status.sample_rate;
    const auto channels = reply.status.channels;
    const auto frames_played = reply.status.frames_played;
    // DEBUG, not INFO: LOAD_PROGRESS arrives about a hundred times per load,
    // and two lines each was enough to push everything else out of the log
    // ring before it could be read.
    ESP_LOGD(TAG,
             "=== SAMPLE STATUS CALLBACK: id=%u state=%d, rate=%lu, channels=%u, frames=%lu, "
             "user_data=%p",
             (unsigned)sample_id,
             state,
             (unsigned long)sample_rate,
             channels,
             (unsigned long)frames_played,
             user_data);

    UISampleBrowser* browser = static_cast<UISampleBrowser*>(user_data);
    if (WaveX::Protocol::IsSampleLoadState(state) &&
        (!browser || !browser->persistent_state_.matchesLoad(reply.request_id) ||
         !WaveX::Protocol::SameBackendSession(reply.backend_session,
                                              inter_mcu_sample_session().boot)))
        return;

    if (!browser) {
        ESP_LOGE(TAG, "=== CALLBACK ERROR: browser is NULL!");
        return;
    }

    if (browser != s_active_instance_) {
        ESP_LOGW(TAG,
                 "=== CALLBACK WARNING: browser=%p != active_instance=%p, ignoring",
                 browser,
                 s_active_instance_);
        return;
    }

    if (!browser->is_initialized_) {
        ESP_LOGW(TAG, "=== CALLBACK WARNING: browser not initialized, ignoring");
        return;
    }

    if (!browser->hint_) {
        ESP_LOGE(TAG, "=== CALLBACK ERROR: hint_ is NULL!");
        return;
    }

    if (!browser->root_) {
        ESP_LOGE(TAG, "=== CALLBACK ERROR: root_ is NULL!");
        return;
    }

    ESP_LOGD(TAG, "=== CALLBACK VALIDATION PASSED: Processing state=%d", state);

    // State: SampleStatusState (protocol.h).
    if (state == WaveX::Protocol::SAMPLE_STATUS_STOPPED) {
        ESP_LOGI(TAG, "=== SAMPLE STOP RESPONSE: Processing stop callback ===");
        browser->is_playing_ = false;
        browser->persistent_state_.stopPlayback();

        if (browser->is_initialized_ && browser->hint_ && browser->root_) {
            ESP_LOGD(TAG, "=== SAMPLE STOP RESPONSE: Updating UI ===");
            browser->pending_play_bar_pct_.store(0, std::memory_order_relaxed);
            browser->play_bar_update_pending_.store(true, std::memory_order_release);
            browser->updateStatus("Stopped");
            browser->refreshSoftkeys();
        } else {
            ESP_LOGW(TAG,
                     "=== SAMPLE STOP RESPONSE: Skipping UI update - not fully initialized ===");
        }
    } else if (state == WaveX::Protocol::SAMPLE_STATUS_PLAYING) {
        // Playback position. sample_rate carries the REGION LENGTH in frames
        // here, not a rate - the backend reuses the field so the UI can scale
        // without a second message. frames_played is the read position, which
        // leads the audible one by the ring (~42 ms): fine for a bar.
        if (browser->is_initialized_ && browser->root_) {
            const uint32_t region = sample_rate;
            if (region > 0) {
                const int pct = static_cast<int>(std::min<uint64_t>(
                    100, (static_cast<uint64_t>(frames_played) * 100ull) / region));
                browser->pending_play_bar_pct_.store(pct, std::memory_order_relaxed);
                browser->play_bar_update_pending_.store(true, std::memory_order_release);
            }
            if (browser->hint_) {
                // Elapsed of total, at the sample's own rate where known.
                const uint32_t rate = browser->persistent_state_.last_load_sample_rate
                                          ? browser->persistent_state_.last_load_sample_rate
                                          : 48000u;
                const uint32_t elapsed_s = frames_played / rate;
                const uint32_t total_s = region / rate;
                char status_text[96];
                snprintf(status_text,
                         sizeof(status_text),
                         "AUDITIONING  -  %lu:%02lu / %lu:%02lu",
                         (unsigned long)(elapsed_s / 60),
                         (unsigned long)(elapsed_s % 60),
                         (unsigned long)(total_s / 60),
                         (unsigned long)(total_s % 60));
                browser->updateStatus(status_text);
            }
        }
    } else if (state == WaveX::Protocol::SAMPLE_STATUS_LOAD_PROGRESS) {
        // frames_played carries the percentage, not frames.
        BusyOverlay::requestProgress(static_cast<int>(frames_played));
        wavex_ui_mark_content_changed();
    } else if (state == WaveX::Protocol::SAMPLE_STATUS_LOAD_COMPLETE) {
        ESP_LOGI(TAG, "=== SAMPLE LOAD COMPLETE: id=%u ===", (unsigned)sample_id);
        BusyOverlay::requestHide();
        BusyOverlay::service();
        wavex_ui_mark_content_changed();
        // Refresh display-only allocator diagnostics after a successful load.
        inter_mcu_request_sample_mem_status();
        // The Pool assigns the resident ID (reuse returns its existing ID).
        // Only a matching request can publish that identity. The check above
        // excludes stale completions across navigation, failure and reuse.
        const bool ours = browser->persistent_state_.completeLoad(reply.request_id, sample_id);
        if (ours)
            setCurrentSampleId(sample_id);
        if (ours && browser->picked_)
            browser->picked_sample_ = sample_id;
        if (ours && browser->play_intent_.phase == SamplePlayIntent::Phase::Loading) {
            WaveX::Protocol::TrackBindingMessage binding;
            const auto session = inter_mcu_sample_session();
            if (!inter_mcu_get_track_binding(browser->play_intent_.before.track, &binding, 1500) ||
                !browser->play_intent_.Loaded(
                    sample_id, getCurrentTrack(), session.epoch, binding)) {
                browser->cancelPlay("Sample loaded. Track changed; choose Load & Play again.");
                return;
            }
            // Reusing the same playable sample needs no new Voice/ Preset allocation.
            if (!browser->play_intent_.Ready(binding) &&
                inter_mcu_send_sample_select(sample_id, binding.track) != ESP_OK) {
                browser->cancelPlay("Sample loaded. Track request could not be sent.");
                return;
            }
            browser->play_started_ = browser->play_polled_ = lv_tick_get();
            inter_mcu_request_track_binding(binding.track);
            browser->updateStatus("Preparing keyboard... waiting for Track confirmation");
            browser->refreshSoftkeys();
            return;
        }
        browser->refreshSoftkeys();
        if (browser->is_initialized_ && browser->hint_ && browser->root_) {
            char status_text[256];
            const char* path = browser->persistent_state_.last_load_sample_path.c_str();
            const char* name = path ? strrchr(path, '/') : nullptr;
            name = name ? name + 1 : (path ? path : "");
            snprintf(status_text,
                     sizeof(status_text),
                     "Imported to Sample Pool: %.96s (id=%u)",
                     name,
                     (unsigned)sample_id);
            browser->updateStatus(status_text);
        } else {
            ESP_LOGW(TAG, "=== SAMPLE LOAD COMPLETE: Skipping UI update - not initialized ===");
        }
    } else if (state == WaveX::Protocol::SAMPLE_STATUS_LOAD_FAILED) {
        browser->play_intent_.Reset();
        browser->persistent_state_.failLoad(reply.request_id);
        // frames_played carries a SampleLoadFailReason. Before this state
        // existed a failed load left the spinner to time out; now it says why.
        wavex_ui_mark_content_changed();
        const char* why = sampleLoadFailureText(frames_played);
        BusyOverlay::failure("Sample load failed", why);
        ESP_LOGW(TAG,
                 "=== SAMPLE LOAD FAILED: id=%u reason=%lu ===",
                 (unsigned)sample_id,
                 (unsigned long)frames_played);
        char status_text[160];
        snprintf(status_text, sizeof(status_text), "Load failed: %s", why);
        browser->updateStatus(status_text);
        browser->refreshSoftkeys();
    } else {
        ESP_LOGW(TAG, "=== UNKNOWN SAMPLE STATE: %d ===", state);
    }
}

void UISampleBrowser::applyVoiceStatus(const WaveX::Protocol::VoiceStatusMessage& status,
                                       void* user_data) {
    UISampleBrowser* browser = static_cast<UISampleBrowser*>(user_data);
    if (!browser || browser != s_active_instance_ || !browser->is_initialized_) {
        return;
    }

    if (status.op == WaveX::Protocol::VOICE_OP_SFZ_PROBE) {
        if (status.request_id != browser->probe_request_id_.load(std::memory_order_acquire) ||
            status.state == WaveX::Protocol::VOICE_STATUS_PROBING) {
            return;
        }
        taskENTER_CRITICAL(&browser->voice_status_lock_);
        browser->pending_voice_status_ = status;
        taskEXIT_CRITICAL(&browser->voice_status_lock_);
        browser->voice_status_update_pending_.store(true, std::memory_order_release);
        wavex_ui_mark_content_changed();
        return;
    }

    if (status.op != WaveX::Protocol::VOICE_OP_SFZ_LOAD ||
        status.request_id != browser->load_request_id_.load(std::memory_order_acquire)) {
        return;
    }

    if (status.state == WaveX::Protocol::VOICE_STATUS_LOAD_BEGIN ||
        status.state == WaveX::Protocol::VOICE_STATUS_LOAD_PROGRESS) {
        const int total_pct =
            status.total_bytes == 0
                ? 0
                : static_cast<int>((static_cast<uint64_t>(status.loaded_bytes) * 100ull) /
                                   status.total_bytes);
        const int item_pct =
            status.current_bytes == 0
                ? 0
                : static_cast<int>((static_cast<uint64_t>(status.current_loaded_bytes) * 100ull) /
                                   status.current_bytes);
        char item[96];
        snprintf(item,
                 sizeof(item),
                 "WAV %u of %u  -  %.47s",
                 (unsigned)(status.current_index + 1u),
                 (unsigned)status.sample_count,
                 status.current_name);
        BusyOverlay::requestDualProgress(total_pct, item_pct, item);
        wavex_ui_mark_content_changed();
    } else if (status.state == WaveX::Protocol::VOICE_STATUS_LOAD_COMPLETE) {
        BusyOverlay::requestHide();
        browser->load_request_id_.store(0, std::memory_order_release);
        char text[64];
        snprintf(text, sizeof(text), "Imported into slot %u", status.slot + 1u);
        browser->updateStatus(text);
        browser->refreshSoftkeys();
        wavex_ui_mark_content_changed();
    } else if (status.state == WaveX::Protocol::VOICE_STATUS_FAILED) {
        browser->load_request_id_.store(0, std::memory_order_release);
        char message[96];
        if (browser->poolImportMode() && status.error == WaveX::Protocol::VOICE_ERROR_EXISTS)
            snprintf(message,
                     sizeof(message),
                     "Slot %u is no longer empty. Go back and choose another.",
                     status.slot + 1u);
        else if (browser->poolImportMode() &&
                 status.error == WaveX::Protocol::VOICE_ERROR_NO_MEMORY)
            snprintf(
                message, sizeof(message), "The Pool is full or there is not enough sample memory.");
        else if (status.error == WaveX::Protocol::VOICE_ERROR_BAD_FILE)
            snprintf(message,
                     sizeof(message),
                     "Invalid Voice, or saved by an older WaveX version. Recreate it.");
        else
            snprintf(message, sizeof(message), "Voice load failed (error %u)", status.error);
        BusyOverlay::failure("Voice load failed", message);
        browser->updateStatus(message);
        browser->refreshSoftkeys();
        wavex_ui_mark_content_changed();
    }
}

void UISampleBrowser::requestVoiceProbe(const wavex_file_entry_t* entry) {
    if (!entry || entry->is_directory || !isVoiceFile(entry->name))
        return;
    snprintf(sfz_probe_path_, sizeof(sfz_probe_path_), "%s", entry->path);
    sfz_probe_ready_ = false;
    sfz_probe_loadable_ = false;
    sfz_sample_count_ = 0;
    const uint32_t request_id = SampleBrowserState::allocateLoadRequestId();
    probe_replies_.Expect(request_id);
    probe_request_id_.store(request_id, std::memory_order_release);
    probe_asked_at_ = lv_tick_get();
    probe_retries_ = 0;
    updateStatus("Inspecting voice references...");
    if (inter_mcu_send_voice_op(
            request_id, getCurrentTrack(), WaveX::Protocol::VOICE_OP_SFZ_PROBE, entry->path) !=
        ESP_OK) {
        sfz_probe_ready_ = true;
        sfz_probe_loadable_ = false;
        updateStatus("Voice inspection request failed");
    }
}

void UISampleBrowser::cancelPlay(const char* message) {
    play_intent_.Reset();
    updateStatus(message);
    refreshSoftkeys();
}

void UISampleBrowser::onTrackChanged() {
    if (picked_) {
        if (play_target_label_)
            lv_label_set_text(play_target_label_, pick_destination_.c_str());
        return;
    }
    refreshPlayTarget();
    if (play_intent_.Active())
        cancelPlay("Track changed. A loaded sample stays in memory.");
    inter_mcu_request_track_binding(getCurrentTrack());
}

// Names the Track and what it holds under LOAD & PLAY, so the Replace prompt is never
// a surprise and the occupant is visible before the Track is claimed (§1.3).
void UISampleBrowser::refreshPlayTarget() {
    if (!play_target_label_ || picked_ || voices_)
        return;
    char target[sizeof(play_target_)];
    formatTrackTarget(target, sizeof(target), getCurrentTrack());
    if (!std::strcmp(target, play_target_))
        return;
    std::memcpy(play_target_, target, sizeof(play_target_));
    lv_label_set_text_fmt(play_target_label_,
                          "%s\nTap to choose another Track.\nLoad alone keeps it in memory.",
                          play_target_);
}

void UISampleBrowser::pickSample() {
    if (!picked_ || pick_finished_ || persistent_state_.loading() || picked_sample_ ||
        !file_browser_)
        return;
    const auto* entry = wavex_file_browser_get_selected(file_browser_);
    if (!entry || entry->is_directory || isVoiceFile(entry->name))
        return;
    if (is_playing_)
        stopAudition();
    pick_started_ = lv_tick_get();
    beginSampleLoad(entry);
}

void UISampleBrowser::loadAndPlay() {
    using Phase = SamplePlayIntent::Phase;
    if (voices_ || picked_ || play_intent_.Busy() || persistent_state_.loading() || !file_browser_)
        return;
    const auto* entry = wavex_file_browser_get_selected(file_browser_);
    if (!entry || entry->is_directory || isVoiceFile(entry->name))
        return;
    const auto session = inter_mcu_sample_session();
    WaveX::Protocol::TrackBindingMessage binding;
    if (!session.boot || !inter_mcu_backend_link_alive() ||
        !inter_mcu_get_track_binding(getCurrentTrack(), &binding, 1500) ||
        binding.state == WaveX::Protocol::TRACK_BINDING_LOADING) {
        inter_mcu_request_track_binding(getCurrentTrack());
        updateStatus("Reading Track. Choose Load & Play when ready.");
        return;
    }
    if (play_intent_.phase == Phase::Confirm) {
        if (std::strcmp(entry->path, play_entry_.path) ||
            !play_intent_.Confirm(getCurrentTrack(), session.epoch, binding)) {
            cancelPlay("Track changed; choose Load & Play again.");
            return;
        }
    } else {
        if (!play_intent_.Begin(binding, session.epoch))
            return;
        play_entry_ = *entry;
        if (play_intent_.phase == Phase::Confirm) {
            char prompt[256];
            std::snprintf(
                prompt,
                sizeof(prompt),
                "Play %.64s on Track %u? Replaces %.40s (it stays in the Pool). Tap the Track "
                "card to choose another Track.",
                entry->name,
                binding.track + 1u,
                binding.name[0] ? binding.name : "its sample");
            updateStatus(prompt);
            refreshSoftkeys();
            return;
        }
    }
    if (is_playing_)
        stopAudition();
    play_started_ = play_polled_ = lv_tick_get();
    if (!loadSample(&play_entry_))
        play_intent_.Reset();
    refreshSoftkeys();
}

bool UISampleBrowser::servicePlay() {
    using Phase = SamplePlayIntent::Phase;
    const auto now = lv_tick_get();
    // Keep the selected Track readback current even before the user chooses a file.
    if (!voices_ && !picked_ && uint32_t(now - play_polled_) >= 500) {
        play_polled_ = now;
        inter_mcu_request_track_binding(getCurrentTrack());
    }
    refreshPlayTarget();  // a readback landing changes the card; otherwise a strcmp
    if (!play_intent_.Active())
        return false;
    if (!inter_mcu_backend_link_alive() || inter_mcu_sample_session().epoch != play_intent_.epoch ||
        getCurrentTrack() != play_intent_.before.track) {
        cancelPlay("Connection or Track changed. Check the Track before trying again.");
        return false;
    }
    if (play_intent_.Busy() &&
        uint32_t(now - play_started_) >= (play_intent_.phase == Phase::Loading ? 120000u : 5000u)) {
        cancelPlay("Result unconfirmed. Check the Track before trying again.");
        return false;  // never replay a mutation after a timeout
    }
    WaveX::Protocol::TrackBindingMessage binding;
    if (play_intent_.phase != Phase::Binding ||
        !inter_mcu_get_track_binding(play_intent_.before.track, &binding, 1500) ||
        !play_intent_.Ready(binding))
        return false;
    play_intent_.Reset();
    followCurrentTrack();
    UIPlayPage::setRememberedKeysSurface(true);
    return UINavigator::instance().openModeTab(UiMode::Play, modetab::kPlayPerform);
}

// Importing assets and assigning playable sounds are separate operations.
void UISampleBrowser::beginSampleLoad(const wavex_file_entry_t* entry) {
    if (!loadSample(entry))
        ESP_LOGE(TAG, "Failed to import sample: %s", entry ? entry->name : "");
    refreshSoftkeys();
}

bool UISampleBrowser::loadVoice(const wavex_file_entry_t* entry) {
    if (load_request_id_.load(std::memory_order_acquire))
        return false;
    if (!poolImportMode() || !entry || !isVoiceFile(entry->name) || !sfz_probe_ready_ ||
        !sfz_probe_loadable_) {
        updateStatus("Voice is not ready to load");
        return false;
    }
    const uint32_t request_id = SampleBrowserState::allocateLoadRequestId();
    voice_replies_.Expect(request_id);
    load_request_id_.store(request_id, std::memory_order_release);
    voice_load_started_at_ = load_asked_at_ = lv_tick_get();
    load_retries_ = 0;
    snprintf(load_path_, sizeof(load_path_), "%s", entry->path);
    load_slot_ = pool_import_slot_;
    load_flags_ = WaveX::Protocol::VOICE_OP_FLAG_POOL_SLOT;

    char detail[160];
    snprintf(detail,
             sizeof(detail),
             "%s  -  %u referenced WAVs  -  Pool slot %u",
             entry->name,
             (unsigned)sfz_sample_count_,
             pool_import_slot_ + 1u);
    BusyOverlay::showDual("Loading voice", detail, 120000);
    char loading[96];
    snprintf(
        loading, sizeof(loading), "Loading voice into Pool slot %u...", pool_import_slot_ + 1u);
    updateStatus(loading);
    const esp_err_t result = inter_mcu_send_voice_op(request_id,
                                                     pool_import_slot_,
                                                     WaveX::Protocol::VOICE_OP_SFZ_LOAD,
                                                     entry->path,
                                                     WaveX::Protocol::VOICE_OP_FLAG_POOL_SLOT);
    if (result != ESP_OK) {
        load_request_id_.store(0, std::memory_order_release);
        voice_replies_.Expect(0);
        BusyOverlay::failure("Voice load failed", "Request could not be sent. Try again.");
        updateStatus("Voice load request failed");
        return false;
    }
    return true;
}

bool UISampleBrowser::loadSample(const wavex_file_entry_t* entry) {
    if (!entry || strlen(entry->name) == 0) {
        ESP_LOGE(TAG, "Invalid file entry for sample loading");
        updateStatus("Error: Invalid file entry");
        return false;
    }

    if (persistent_state_.loading()) {
        updateStatus("A sample load is already pending");
        return false;
    }
    if (!inter_mcu_backend_link_alive()) {
        updateStatus("Backend unavailable; cannot import sample");
        return false;
    }
    ESP_LOGI(TAG, "=== SAMPLE LOAD OPERATION: Loading sample: %s ===", entry->name);

    // Gracefully fall back if metadata isn't available from the backend yet.
    // TODO(todo1): revert to strict validation once Daisy browse metadata is populated.
    uint32_t sample_rate = entry->sample_rate ? entry->sample_rate : 44100;
    uint8_t channels = static_cast<uint8_t>(entry->channels ? entry->channels : 2);
    uint8_t bits_per_sample =
        static_cast<uint8_t>(entry->bits_per_sample ? entry->bits_per_sample : 16);

    if (entry->sample_rate == 0 || entry->channels == 0 || entry->bits_per_sample == 0) {
        ESP_LOGW(TAG,
                 "Missing WAV metadata for %s (rate=%lu, ch=%u, bits=%u). "
                 "Using defaults %lu Hz, %u ch, %u-bit.",
                 entry->name,
                 (unsigned long)entry->sample_rate,
                 entry->channels,
                 entry->bits_per_sample,
                 (unsigned long)sample_rate,
                 channels,
                 bits_per_sample);
    }

    if (!WaveX::Wav::IsResidentSampleFormatSupported(bits_per_sample, channels)) {
        ESP_LOGE(TAG,
                 "Unsupported resident sample format: %u-bit, %u channels (requires PCM16 "
                 "mono/stereo)",
                 bits_per_sample,
                 channels);
        updateStatus("Error: Load supports PCM16 mono/stereo; use Audition for PCM24");
        return false;
    }

    // The backend owns admission: resident reuse needs no new PCM allocation,
    // WAV container bytes differ from PCM bytes, and cached free RAM can be stale.
    // A request tag, not the resident id: the Daisy's Sample Pool assigns
    // that and reports it with LOAD_COMPLETE, where the browser adopts it.
    const uint32_t request_id = SampleBrowserState::allocateLoadRequestId();
    auto pending_entry = *entry;
    pending_entry.sample_rate = sample_rate;
    pending_entry.channels = channels;
    pending_entry.bits_per_sample = bits_per_sample;
    persistent_state_.stageLoad(request_id, pending_entry);
    sample_replies_.Expect(request_id);

    {
        // The ESP32 is not blocked here - the Daisy does the SD read and
        // answers over the link - so LVGL keeps redrawing and this spinner
        // genuinely spins. Timeout is generous: a large sample off a slow card
        // legitimately takes seconds.
        char detail[160];
        snprintf(detail,
                 sizeof(detail),
                 "%s  -  %.1f MB",
                 entry->name,
                 static_cast<float>(entry->size_bytes) / (1024.0f * 1024.0f));
        BusyOverlay::show("Importing sample", detail, 20000);
    }
    updateStatus("Importing into Sample Pool...");
    // The wire's sample_rate is a uint16_t hint (Daisy re-reads the real rate
    // from the file); a rate that cannot fit degrades to 0 = unknown rather
    // than wrapping to a wrong-but-plausible value.
    const uint16_t rate_hint = sample_rate <= UINT16_MAX ? static_cast<uint16_t>(sample_rate) : 0;
    WaveX::Protocol::SampleLoadRequest request;
    request.request_id = request_id;
    request.sample = {0, entry->size_bytes, rate_hint, channels, bits_per_sample, entry->path};
    const esp_err_t result = comm_interface_ ? inter_mcu_send_sample_load(request) : ESP_FAIL;
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "Failed to send sample load request: %d", result);
        persistent_state_.cancelLoad();
        sample_replies_.Expect(0);
        BusyOverlay::failure("Sample load failed", "Request could not be sent. Try again.");
        updateStatus("Error: Load request failed");
        return false;
    }

    ESP_LOGI(TAG,
             "=== SAMPLE LOAD REQUEST SENT TO DAISY: request=%lu path=%s ===",
             (unsigned long)request_id,
             entry->path);
    updateStatus("Sample import requested");

    return true;
}

// Debug harness (docs/features/debug-harness-and-hil.md §4): what a test
// needs to assert Pool imports, and the two set-up commands
// that make a test independent of what is on the card and where the
// highlight was left. Neither bypasses the thing under test - Import itself
// still goes through the softkey.
size_t UISampleBrowser::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "tagfilter", persistent_state_.tag_filter);
    len = AppendKvText(out, cap, len, "status", hint_ ? lv_label_get_text(hint_) : "");
    const wavex_file_entry_t* sel =
        file_browser_ ? wavex_file_browser_get_selected(file_browser_) : nullptr;
    len = AppendKvText(out, cap, len, "sel", sel ? sel->name : "-");
    len = AppendKvText(out,
                       cap,
                       len,
                       "dir",
                       file_browser_ ? wavex_file_browser_get_current_path(file_browser_) : "-");
    len = AppendKvInt(
        out,
        cap,
        len,
        "entries",
        file_browser_ ? static_cast<long>(wavex_file_browser_get_entry_count(file_browser_)) : 0);
    len = AppendKvInt(out, cap, len, "playing", is_playing_ ? 1 : 0);
    // The LOAD & PLAY destination: its text, and its centre for a TAP through the touch path.
    len = AppendKvText(out, cap, len, "target", play_target_);
    if (play_target_card_) {
        lv_obj_update_layout(play_target_card_);
        lv_area_t a;
        lv_obj_get_coords(play_target_card_, &a);
        char xy[24];
        std::snprintf(xy, sizeof(xy), "%ld,%ld", long((a.x1 + a.x2) / 2), long((a.y1 + a.y2) / 2));
        len = AppendKv(out, cap, len, "targetxy", xy);
    }
    len = AppendKvInt(out, cap, len, "lastid", persistent_state_.last_load_sample_id);
    len = AppendKvInt(out, cap, len, "importresult", persistent_state_.last_load_result_request_id);
    return len;
}

bool UISampleBrowser::consoleCommand(const char* args, char* reply, size_t cap) {
    unsigned tag;
    char extra;
    if (voices_ && std::sscanf(args, "TAGFILTER %u %c", &tag, &extra) == 1 && tag <= 8 &&
        file_browser_ && !wavex_file_browser_loading(file_browser_)) {
        changeTagFilter(static_cast<uint8_t>(tag));
        std::snprintf(reply, cap, "OK");
        return true;
    }

    using namespace WaveX::Debug;
    char verb[16];
    const char* p = args;
    if (!NextWord(&p, verb, sizeof(verb)) || !file_browser_) {
        snprintf(reply, cap, "nobrowser");
        return false;
    }
    p = detail::SkipSpaces(p);
    if (!strcmp(verb, "DIR")) {
        // DIR <path>: list a directory, as navigating into it would.
        if (!*p || !wavex_file_browser_navigate_to(file_browser_, p)) {
            snprintf(reply, cap, "nodir");
            return false;
        }
        refreshSoftkeys();
        reply[0] = '\0';
        return true;
    }
    if (!strcmp(verb, "SEL")) {
        // SEL <name>: move the highlight to a listed entry by name, firing
        // the same selection callback the encoder does.
        const uint32_t n = wavex_file_browser_get_entry_count(file_browser_);
        for (uint32_t i = 0; i < n; ++i) {
            const wavex_file_entry_t* e = wavex_file_browser_get_entry(file_browser_, i);
            if (e && strcmp(e->name, p) == 0) {
                wavex_file_browser_set_selection(file_browser_, i);
                file_selected_index_callback(i, e, this);
                refreshSoftkeys();
                snprintf(reply, cap, "index=%lu", static_cast<unsigned long>(i));
                return true;
            }
        }
        snprintf(reply, cap, "noentry");
        return false;
    }
    snprintf(reply, cap, "unknown");
    return false;
}

namespace {
SampleBrowserState& persistent_state_singleton() {
    static SampleBrowserState persistent_state;
    return persistent_state;
}
}  // namespace

std::shared_ptr<UIPage> createSampleBrowserPage(WaveX::Comm::ICommInterface& comm_interface) {
    return std::make_shared<UISampleBrowser>(comm_interface, persistent_state_singleton());
}

namespace {
// The Voices > Import browser's directory and selection, restored on re-entry.
SampleBrowserState& voice_state_singleton() {
    static SampleBrowserState state("/wavex/voices");
    return state;
}
}  // namespace

std::shared_ptr<UIPage> createVoiceImportPage(uint8_t pool_slot) {
    auto comm = uiContext().comm;
    return comm ? std::make_shared<UISampleBrowser>(*comm, voice_state_singleton(), true, pool_slot)
                : nullptr;
}

std::shared_ptr<UIPage> createSampleBrowserPicker(const char* destination,
                                                  std::function<void(uint16_t)> picked) {
    static SampleBrowserState state("/wavex/samples");
    auto* comm = uiContext().comm;
    return comm ? std::make_shared<UISampleBrowser>(*comm,
                                                    state,
                                                    false,
                                                    UISampleBrowser::kNoPoolSlot,
                                                    std::move(picked),
                                                    destination)
                : nullptr;
}

SampleBrowserState* getSampleBrowserState() {
    return &persistent_state_singleton();
}

}  // namespace wavex_ui
