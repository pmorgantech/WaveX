// WaveX Sample Manager: what is resident in sample RAM, and what to do with it
#pragma once

#include "input_event.h"
#include "sample_play_intent.h"
#include "spi_protocol/protocol.h"
#include "ui_page.h"

#include <array>
#include <cstdint>
#include <memory>

namespace wavex_ui {

/**
 * @brief The Memory view of Sample -> Samples: what is resident in sample RAM.
 *
 * The Card view answers "what is on the card"; this answers "what is in RAM" and what
 * to do with it: Play on keys (a full-keyboard Voice/Preset on the current Track),
 * To Voice (assign to a map), Edit, Audition and shifted Unload. A sample with no file on the card
 * - a recorded take or a rendered edit
 * - is marked "unsaved".
 *
 * Rows come from the frontend's SampleMetadata cache, which the backend pushes
 * on every load, edit and unload - the frontend never derives them. A sample is
 * flagged unplayable here rather than silently failing at note-on: the voice
 * path takes 16-bit mono/stereo only, while the browser will happily load 8 and
 * 24-bit files.
 *
 * Tracks no longer bind a bare sample (a Track binds a Preset, decision 12), so the
 * Track strip and Assign this page once had are gone; Play on keys still claims the
 * current Track, so a destination card names it and opens the Track picker.
 * `select_only` is the picker the Sample editor's Select opens.
 */
class UISampleManagerPage : public UIPage {
   public:
    explicit UISampleManagerPage(bool select_only = false) : select_only_(select_only) {}
    const char* name() const override { return select_only_ ? "Select sample" : "Sample Manager"; }

    void onEnter(lv_obj_t* parent) override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    void onExit() override;
    void onInput(const InputEvent& evt) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    bool canLeave() override { return !play_intent_.Busy(); }
    bool canEdit() const override;
    bool onEdit() override;

   private:
    const bool select_only_;
    void selectFocused();
    // One page of the Sample Pool: the window this page asks the Daisy for
    // (MSG_SAMPLE_META_PAGE_REQ) and shows. The Pool holds up to 1024; the
    // list pages through it rather than mirroring it.
    static constexpr int kMaxRows = 8;

    /// One sample card (design turn 3a). The widgets are kept because a
    /// focus or binding change is then a style write on two cards rather than
    /// a rebuild of the grid - the same reason the root menu keeps its rows.
    struct Row {
        lv_obj_t* btn = nullptr;
        lv_obj_t* label = nullptr;  ///< sample name
        lv_obj_t* badge = nullptr;  ///< "T3" when bound, "loaded" when pinned
        lv_obj_t* dur = nullptr;
        uint16_t sample_id = 0;
        uint16_t used_by = 0;
        bool playable = false;
        bool pinned = false;
        bool unsaved = false;  ///< no file on the card
    };

    lv_obj_t* root_ = nullptr;
    lv_obj_t* list_ = nullptr;
    lv_obj_t* status_label_ = nullptr;
    lv_obj_t* detail_label_ = nullptr;
    /// The picker's prompt (select_only), else the PLAY ON KEYS destination: the current
    /// Track and what it holds (formatTrackTarget) on a card whose tap opens the Track
    /// picker, like the Card view's LOAD & PLAY card. Rewritten only when the readback changes.
    lv_obj_t* track_label_ = nullptr;
    lv_obj_t* target_card_ = nullptr;
    char target_text_[48] = {};
    /// The tick only asks and only redraws when these have moved: a Pool
    /// change re-requests the window, an arrival rebuilds from the caches.
    uint32_t pool_revision_seen_ = 0;
    uint32_t cache_revision_seen_ = 0;
    /// The last page request did not get onto the link; the tick retries it.
    bool page_request_pending_ = false;
    bool auditioning_ = false;
    static constexpr uint32_t kRefreshMs = 250;
    lv_timer_t* refresh_timer_ = nullptr;

    Row rows_[kMaxRows] = {};
    int row_count_ = 0;
    int focus_ = 0;
    /// Index (among resident records) of the first row shown; moving the
    /// focus past either end turns the page.
    uint16_t page_first_ = 0;
    uint16_t pool_total_ = 0;
    void requestPage();

    static void refreshTimerCb(lv_timer_t* timer);
    void rebuildList();                 ///< UI task / LVGL context only.
    void styleRows(uint16_t bound_id);  ///< focus ring and bound fill on every card
    void refreshDetail();               ///< UI task / LVGL context only.
    void refreshTrackLabel();
    void unloadFocused();
    bool editFocused();
    void assignToVoice();
    void playOnKeys();
    bool servicePlay();
    void cancelPlay(const char* message);
    SamplePlayIntent play_intent_;
    uint16_t play_sample_ = 0;
    uint32_t play_started_ = 0, play_polled_ = 0;
    void auditionFocused();
    void moveFocus(int delta);
    void onTrackChanged() override;
    const Row* focusedRow() const;
};

std::shared_ptr<UIPage> createSampleManagerPage();
std::shared_ptr<UIPage> createSamplePickerPage();

}  // namespace wavex_ui
