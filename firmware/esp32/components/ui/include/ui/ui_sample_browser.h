// WaveX UI Sample Browser Page
#pragma once

#include <lvgl.h>

#include "../components/envelope_panel.h"
#include "../components/file_browser.h"
#include "../components/ui_controls.h"
#include "browser_reply_mailbox.h"
#include "comm/i_comm_interface.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "input_event.h"
#include "inter_mcu.h"
#include "sample_play_intent.h"
#include "ui_navigator.h"
#include "ui_page.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>

namespace wavex_ui {

/// Browser state kept alive across page navigation (see createSampleBrowserPage),
/// so leaving and returning to the browser restores the same directory/selection.
struct SampleBrowserState {
    std::string current_directory_path = "/";
    uint32_t selected_file_index = 0;
    uint8_t tag_filter = 0;  // 0 All, 1..8 fixed Voice categories
    bool is_playing = false;
    std::string playing_sample_path = "";
    uint32_t playing_sample_index = 0;
    uint16_t last_load_sample_id = 0;
    uint32_t last_load_result_request_id = 0;
    uint32_t sample_session_epoch = 0;
    std::string last_load_sample_path = "";

    // Geometry of the loaded sample, captured from the browse listing. The
    // edit page previously assumed a fixed 48000 frames, which is exactly one
    // second at 48 kHz - hence markers that could not move past 1 s and a zoom
    // that would not open out. Nothing else tells the frontend how long a
    // sample is: MSG_SAMPLE_STATUS reports frames *played*, not total.
    uint32_t last_load_sample_rate = 0;  // Hz, 0 if unknown
    uint32_t last_load_duration_ms = 0;  // 0 if unknown
    uint16_t last_load_channels = 0;
    uint16_t last_load_bits = 0;
    uint32_t last_load_size_bytes = 0;

    // A request tag is never a resident identity. Only completeLoad publishes
    // editor geometry/path; failed sends, load failure and exit discard pending.
    void stageLoad(uint32_t tag, const wavex_file_entry_t& entry) {
        pending_tag_ = tag;
        pending_entry_ = entry;
    }
    bool completeLoad(uint32_t request_id, uint16_t resident_id) {
        if (!matchesLoad(request_id) || !resident_id)
            return false;
        last_load_sample_id = resident_id;
        last_load_sample_path = pending_entry_.path;
        last_load_sample_rate = pending_entry_.sample_rate;
        last_load_duration_ms = pending_entry_.duration_ms;
        last_load_channels = pending_entry_.channels;
        last_load_bits = pending_entry_.bits_per_sample;
        last_load_size_bytes = pending_entry_.size_bytes;
        last_load_result_request_id = request_id;
        cancelLoad();
        return true;
    }
    bool failLoad(uint32_t request_id) {
        if (!matchesLoad(request_id))
            return false;
        last_load_result_request_id = request_id;
        cancelLoad();
        return true;
    }
    void cancelLoad() { pending_tag_ = 0; }
    bool matchesLoad(uint32_t request_id) const { return request_id && request_id == pending_tag_; }
    bool loading() const { return pending_tag_ != 0; }

   private:
    uint32_t pending_tag_ = 0;
    wavex_file_entry_t pending_entry_{};

   public:
    explicit SampleBrowserState(const char* initial_directory = "/")
        : current_directory_path(initial_directory) {}
    SampleBrowserState(const SampleBrowserState&) = default;
    SampleBrowserState& operator=(const SampleBrowserState&) = default;

    void reset() {
        cancelLoad();
        current_directory_path = "/";
        selected_file_index = 0;
        is_playing = false;
        playing_sample_path.clear();
        playing_sample_index = 0;
        last_load_sample_id = 0;
        last_load_result_request_id = 0;
        last_load_sample_path.clear();
        last_load_sample_rate = 0;
        last_load_duration_ms = 0;
        last_load_channels = 0;
        last_load_bits = 0;
        last_load_size_bytes = 0;
    }

    // No index check: selected_file_index is unsigned and 0 (the first entry)
    // is a valid selection, so a directory is all it takes.
    bool isValid() const { return !current_directory_path.empty(); }

    void changeDirectory(const std::string& new_path) {
        current_directory_path = new_path;
        selected_file_index = 0;
        // is_playing is deliberately kept across a directory change.
    }

    void selectFile(uint32_t index, const std::string& path = "") {
        selected_file_index = index;
        if (!path.empty()) {
            playing_sample_path = path;
            playing_sample_index = index;
        }
    }

    void startPlayback(uint32_t index, const std::string& path = "") {
        is_playing = true;
        playing_sample_index = index;
        if (!path.empty()) {
            playing_sample_path = path;
        }
    }

    void stopPlayback() {
        is_playing = false;
        playing_sample_path.clear();
        playing_sample_index = 0;
    }

    // UI-domain sequence survives page/state destruction and reset. A newly
    // constructed browser must not reuse a request still in flight on the wire.
    static uint32_t allocateLoadRequestId() {
        static uint32_t next = 0;
        if (++next == 0)
            ++next;
        return next;
    }
};

/// Browses and auditions SD-card samples: directory/file listing, metadata
/// display, play/stop audition, and encoder/button navigation.
class UISampleBrowser : public UIPage {
   public:
    // pool_slot (Voices only): the Voice Pool slot the Import action loads
    // the Voice file into (VOICE_OP_FLAG_POOL_SLOT). A Voice browser always
    // has one; Voice files never load onto a Track from the panel.
    static constexpr uint8_t kNoPoolSlot = 0xFF;
    explicit UISampleBrowser(WaveX::Comm::ICommInterface& comm_interface,
                             SampleBrowserState& persistent_state,
                             bool voices = false,
                             uint8_t pool_slot = kNoPoolSlot,
                             std::function<void(uint16_t)> picked = {},
                             const char* destination = nullptr);
    ~UISampleBrowser() override;

    const char* name() const override { return voices_ ? "Voice Browser" : "Sample Browser"; }

    void onEnter(lv_obj_t* parent) override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;
    void onExit() override;
    void onInput(const InputEvent& evt) override;
    void onTrackChanged() override;
    bool canLeave() override {
        return !play_intent_.Busy() && !(picked_ && persistent_state_.loading());
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;

    // UI task calls this to drain the deferred updates queued by the RX task.
    static void processDeferredUpdates();

   private:
    void changeTagFilter(uint8_t tag);
    bool tag_loading_ = false;
    lv_obj_t* tag_filter_label_ = nullptr;
    lv_obj_t* browser_container_ =
        nullptr;  // left card (radius UI_RADIUS_PANEL): file_browser_'s breadcrumb + list
    lv_obj_t* info_panel_ = nullptr;  // right column, top card: name/waveform/Format-Length-Size
    lv_obj_t* hint_ =
        nullptr;  // one hint line above the softkeys (ui_controls.h); the former status_label_
    lv_obj_t* metadata_label_ =
        nullptr;  // directory info / voice probe text (grid hidden while shown)

    // File browser component (C-style, but we wrap it)
    wavex_file_browser_t* file_browser_ = nullptr;

    WaveX::Comm::ICommInterface* comm_interface_ = nullptr;

    // Persistent state (owned by caller, injected via constructor)
    SampleBrowserState& persistent_state_;
    const bool voices_;
    // See kNoPoolSlot.
    const uint8_t pool_import_slot_;
    bool poolImportMode() const { return voices_ && pool_import_slot_ != kNoPoolSlot; }

    // Detail panel (design 2d).
    lv_obj_t* detail_name_ = nullptr;
    // Format/Length/Size grid (UI_FONT_SMALL labels dim, mono values) - shown
    // for a plain file; hidden as one unit (in favour of metadata_label_) for
    // a directory or a voice, whose fields don't fit three fixed rows.
    lv_obj_t* grid_container_ = nullptr;
    lv_obj_t* format_value_ = nullptr;
    lv_obj_t* length_value_ = nullptr;
    lv_obj_t* size_value_ = nullptr;
    /// Shows the grid and hides metadata_label_, or the reverse. Compares
    /// against the current LV_OBJ_FLAG_HIDDEN state first, so a selection
    /// that stays in the same mode (file -> file, directory -> directory)
    /// touches neither widget.
    void showDetailGrid(bool show);
    // Retired in v2: the mock's right column has no progress bar, and the
    // hint line already shows elapsed/total while auditioning. Left
    // declared-but-never-created (nullptr) rather than deleted outright, so
    // the existing null-guarded consumer in applySampleStatus() needs no
    // change; the position/percentage tracking behind it is unaffected.
    lv_obj_t* play_bar_ = nullptr;

    // Waveform preview of the LOADED sample (roadmap 1.5.3).
    //
    // Only the loaded sample can be shown: MSG_ENVELOPE_REQ is served from
    // sample RAM on the Daisy, so there is nothing to draw for a file that has
    // only been selected. That constraint is also what makes this affordable -
    // the roadmap's worry was that a per-selection round trip would make
    // scrolling unusable, and this asks for nothing while the cursor moves.
    std::unique_ptr<class WaveformView> waveform_;
    lv_obj_t* waveform_hint_ = nullptr;
    // The whole request/receive/render cycle, shared with the edit and
    // record pages (envelope_panel.h). This page only names the sample.
    EnvelopePanel envelope_panel_;

    /// What the panel was last told to show, so serviceWaveform() - which
    /// runs on every deferred-update pass, ~30 Hz - hands it a sample once
    /// rather than once per pass.
    uint16_t shown_sample_id_ = 0;
    uint16_t shown_generation_ = 0;

    void serviceWaveform();
    /// The resident sample behind the highlighted row, with its record, or 0.
    uint16_t resolveSelectedSample(WaveX::Protocol::SampleMetadata& meta);
    /// resolveSelectedSample() is asked ~30 Hz; the answer only changes with
    /// the selection, a load, or a record arriving, so it is kept by what it
    /// was resolved from and re-derived when that moves.
    char resolved_path_[96] = {0};
    uint16_t resolved_from_load_id_ = 0;
    uint16_t resolved_sample_id_ = 0;
    uint32_t resolve_retry_at_ms_ = 0;

    // v2: the breadcrumb's "n / total" / "No SD card" counter (file_browser.h)
    // now owns what refreshStatusStrip() used to draw as a separate strip
    // above the list; there is nothing left for this page to poll here.

    uint32_t marked_pool_revision_ = 0;  // the Pool revision the resident dots were drawn for
    bool is_playing_ = false;
    bool is_initialized_ = false;    // true once the file browser is fully set up
    std::string current_directory_;  // used to detect actual directory changes
    uint32_t selected_file_index_ = 0;
    char selected_file_path_[96] = {0};

    // RX publishes only these snapshots. Listener deregistration precedes reset and
    // page destruction; all state below is applied in the UI/LVGL domain.
    BrowserReplyMailbox<WaveX::Protocol::SampleLoadReply> sample_replies_, audition_replies_;
    BrowserReplyMailbox<WaveX::Protocol::VoiceStatusMessage> voice_replies_, probe_replies_;
    static void applySampleStatus(const WaveX::Protocol::SampleLoadReply&, void*);
    static void sample_load_callback(const WaveX::Protocol::SampleLoadReply&, void*);
    static void applyVoiceStatus(const WaveX::Protocol::VoiceStatusMessage&, void*);

    // Deferred widget presentation, now written and consumed only under LVGL.
    std::atomic<bool> status_update_pending_{false};
    std::atomic<bool> metadata_update_pending_{false};
    char pending_status_text_[256] = {0};
    char pending_metadata_text_[512] = {0};
    // Copy by value so later pagination/exit cannot invalidate a queued detail.
    wavex_file_entry_t pending_metadata_entry_ = {};
    bool pending_metadata_entry_valid_ = false;

    // Playback bar position, published as a percentage by the status callback.
    std::atomic<bool> play_bar_update_pending_{false};
    std::atomic<int> pending_play_bar_pct_{0};

    // Softkey row needs rebuilding (play/stop labels follow is_playing_).
    std::atomic<bool> softkey_refresh_pending_{false};

    // Selection metadata should be re-read from the file browser once a
    // directory listing has landed.
    std::atomic<bool> selection_metadata_pending_{false};

    // SFZ inspection/load replies arrive on the UART task and are consumed by
    // the UI task. Separate request ids keep selection probes and a live load
    // from invalidating one another.
    std::atomic<uint32_t> probe_request_id_{0};
    std::atomic<uint32_t> load_request_id_{0};
    uint32_t voice_load_started_at_ = 0;  // UI-owned, same deadline as BusyOverlay
    // The link has no delivery acknowledgement, so a terminal reply can be lost
    // (the RX FIFO overflowed). A probe or load still waiting is asked again under
    // the same request id until a bounded number of tries has passed; the Daisy
    // answers from its retained result, or ignores the ask while it still works.
    static constexpr uint32_t kRequestRetryMs = 2500;
    static constexpr uint8_t kProbeRetries = 4, kLoadRetries = 40;
    uint32_t probe_asked_at_ = 0, load_asked_at_ = 0;  // lv_tick_get(), UI-owned
    uint8_t probe_retries_ = 0, load_retries_ = 0;
    char load_path_[96] = {};
    uint8_t load_slot_ = 0, load_flags_ = 0;
    void serviceRequestRetries();
    bool sfz_selected_ = false;
    bool sfz_probe_ready_ = false;
    bool sfz_probe_loadable_ = false;
    uint8_t sfz_sample_count_ = 0;
    char sfz_probe_path_[96] = {};
    WaveX::Protocol::VoiceStatusMessage pending_voice_status_{};
    portMUX_TYPE voice_status_lock_ = portMUX_INITIALIZER_UNLOCKED;
    std::atomic<bool> voice_status_update_pending_{false};

    static void file_selected_callback(const wavex_file_entry_t* entry, void* user_data);
    static void file_selected_index_callback(uint32_t file_index,
                                             const wavex_file_entry_t* entry,
                                             void* user_data);
    static void directory_changed_callback(const char* path, void* user_data);

    // Called from the inter-MCU RX path.
    static void sample_status_callback(uint16_t sample_id,
                                       uint8_t state,
                                       uint32_t sample_rate,
                                       uint8_t channels,
                                       uint32_t frames_played,
                                       void* user_data);
    static void voice_status_callback(const WaveX::Protocol::VoiceStatusMessage& status,
                                      void* user_data);

   private:
    void updateStatus(const char* status);
    void updateMetadata(const wavex_file_entry_t* entry);
    void processDeferredUpdates_();
    void serviceSampleSession();
    bool auditionSampleByIndex(uint32_t file_index);
    bool stopAudition();
    void refreshSoftkeys();
    Softkey listKey(int direction);
    void openSelectedFolder();
    void loadSelected();
    void auditionSelected();
    /// LOAD & PLAY destination card: the current Track and what it holds (formatTrackTarget);
    /// a tap opens the Track picker. The text is rewritten only when the readback changes.
    lv_obj_t* play_target_card_ = nullptr;
    lv_obj_t* play_target_label_ = nullptr;
    char play_target_[48] = {};
    void refreshPlayTarget();
    SamplePlayIntent play_intent_;
    wavex_file_entry_t play_entry_{};
    uint32_t play_started_ = 0, play_polled_ = 0;
    std::function<void(uint16_t)> picked_;
    std::string pick_destination_;
    uint16_t picked_sample_ = 0;
    bool pick_finished_ = false;
    uint32_t pick_started_ = 0;
    void pickSample();
    void loadAndPlay();
    void cancelPlay(const char* message);
    bool servicePlay();
    /// Imports a sample into the Pool without touching any Track.
    void beginSampleLoad(const wavex_file_entry_t* entry);
    bool loadSample(const wavex_file_entry_t* entry);
    bool loadVoice(const wavex_file_entry_t* entry);
    void requestVoiceProbe(const wavex_file_entry_t* entry);

    // Global instance for callbacks (temporary, until we have better callback architecture)
    static UISampleBrowser* s_active_instance_;
};

// Persistent state across page instances is injected rather than kept in
// static variables - see SampleBrowserState.
std::shared_ptr<UIPage> createSampleBrowserPage(WaveX::Comm::ICommInterface& comm_interface);

/// Returns nullptr if the browser has not been created yet.
SampleBrowserState* getSampleBrowserState();
/// Voices > Import: a Voice browser targeting one empty Voice Pool slot. Import sends
/// the SFZ/WXV straight to that slot. The Sample browser (Sample > Samples, Card view)
/// does not import Voice files; this is their only route.
std::shared_ptr<UIPage> createVoiceImportPage(uint8_t pool_slot);

}  // namespace wavex_ui
