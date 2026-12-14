#include "ui/ui_sample_edit_page.h"

#include <esp_log.h>
#include <esp_timer.h>

#include "components/envelope_cache.h"
#include "components/envelope_panel.h"
#include "components/waveform_view.h"
#include "inter_mcu.h"
#include "ui/current_sample.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_file_page.h"
#include "ui/ui_sample_manager_page.h"
#include "ui_theme.h"

#include "audio/rom_waveforms.hpp"
#include "audio/sample_loop.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace wavex_ui {

namespace {

// Fallback only, used when the cached SampleMetadata carried no usable
// duration. This used to be the assumed sample length, which is exactly one
// second at 48 kHz - the reason markers would not move past 1 s and zoom
// would not open out.
constexpr uint32_t kFallbackFrames = 48000;

constexpr uint32_t kMinWindow = 256;

// Shortest loop the backend will keep enabled (audio_engine.cpp
// kMinLoopFrames). Note what it does with a shorter one: it does NOT reject
// the edit, it silently clears loop_enabled - so without this the user drags a
// tight loop, sees LOOP ON, and watches it turn itself off a round trip later.
// Dragging makes that easy to hit in a way the encoder never did.
constexpr uint32_t kMinLoopFrames = 256;

// Coalescing window for drag-driven edits, ~12 sends/second while a handle is
// moving. Fast enough that an audition follows the handle, slow enough that a
// drag is not a burst on the link.
constexpr uint32_t kEditSettleMs = 80;

// Longest region fade the page offers. Past a second this stops being a fade
// on a sample and becomes an envelope, which is the voice's job.
constexpr uint16_t kMaxFadeMs = 1000;

// Coalescing window for encoder-driven envelope requests. Long enough that a
// continuous turn produces one request rather than one per detent, short
// enough that the waveform still feels like it is tracking the knob.
constexpr uint32_t kRequestSettleMs = 150;

// A run that never completes must not wedge the page: the backend drops a
// scan when the sample it was measuring is reloaded, and says nothing.
constexpr uint32_t kRequestTimeoutMs = 3000;

// Consecutive timeouts before the page stops asking. A dropped scan is usually
// transient (the sample was being reloaded underneath it), so retrying is worth
// it; a sample the backend does not have would otherwise poll forever, and a
// status line that says so is more use than silent traffic.
constexpr uint8_t kMaxRequestRetries = 3;

// Layout, page-relative. This page is a tab hosted by UITabHostPage (Sample mode's Edit
// tab, ui_modes.cpp), so unlike the pre-v2 layout it gets the FULL content area - no
// in-content tab bar to deduct.
//
// Design turn 2e: a taller waveform across the top, four parameter cards on a
// fixed pitch under it, a bottom row of LOOP / CHANNEL / info, then the
// hint line (hintCreate) above the softkeys.
constexpr int kMargin = UI_PAGE_PAD;
constexpr int kGutter = UI_GUTTER_WIDE;
constexpr int kGridGap = 10;                            // inside the card grids, per the mock
constexpr int kWaveW = UI_CONTENT_WIDTH - 2 * kMargin;  // 1256
constexpr int kWaveY = kMargin;
constexpr int kWaveH = 290;
constexpr int kStripY = kWaveY + kWaveH + kGutter;  // 314
constexpr int kCardH = 150;
constexpr int kCardGap = kGridGap;
constexpr int kCardW = (kWaveW - 3 * kCardGap) / 4;  // 306
constexpr int kCardPitch = kCardW + kCardGap;
// The waveform panel's content area: inside its 1 px border and 4 px
// padding, which LVGL takes off both sides. The views are built at exactly
// this size, in pixels, because a WaveformView draws one envelope column per
// pixel of its width and a percentage width could not tell it how many.
constexpr int kWavePad = 4;
constexpr int kWaveBorder = 1;
constexpr int kWaveInnerW = kWaveW - 2 * (kWavePad + kWaveBorder);  // 1246
constexpr int kWaveInnerH = kWaveH - 2 * (kWavePad + kWaveBorder);  // 280
constexpr int kSeamW = 2;
constexpr int kSpliceHalfW = (kWaveInnerW - kSeamW) / 2;  // 622

// The panel's views, in the order the sinks are attached.
constexpr uint8_t kViewContinuous = 0;
constexpr uint8_t kViewSpliceLeft = 1;
constexpr uint8_t kViewSpliceRight = 2;

// Region/loop marker tags: a small filled chip carrying the S/E/LS/LE label,
// riding a 2px line the width of the panel. UI_BADGE_HEIGHT is the design's
// existing "small mono chip" height (E1-E4 badges), reused here rather than
// inventing a second small-chip size.
constexpr int kMarkerLineW = 2;
constexpr int kTagH = UI_BADGE_HEIGHT;
constexpr int kTagWSingle = 22;  // S / E
constexpr int kTagWDouble = 32;  // LS / LE
constexpr int kMarkerExtClick = 18;

// Bottom row: LOOP toggle, CHANNEL segmented, and the info card, matching the
// mock's 260 / 420 / remainder split. Sized to leave room above the hint line
// (UI_HINT_HEIGHT) hintCreate() reserves at the very bottom of root_.
constexpr int kBottomY = kStripY + kCardH + kGutter;                               // 476
constexpr int kBottomH = UI_CONTENT_HEIGHT - kBottomY - kGutter - UI_HINT_HEIGHT;  // 121
constexpr int kLoopW = 260;
constexpr int kChannelW = 420;
constexpr int kChannelX = kMargin + kLoopW + kGridGap;
constexpr int kInfoX = kChannelX + kChannelW + kGridGap;
constexpr int kInfoW = kMargin + kWaveW - kInfoX;  // 556

const char* TAG = "UI_SAMPLE_EDIT";

lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t colour) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_bg_color(o, colour, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

lv_obj_t* label(
    lv_obj_t* parent, int x, int y, const char* text, const lv_font_t* font, lv_color_t colour) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, colour, 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

// mm:ss.mmm from a frame count at the sample's own rate.
void formatFrames(char* out, size_t n, uint32_t frames, uint32_t rate) {
    if (rate == 0) {
        rate = 48000;
    }
    const uint32_t ms = static_cast<uint32_t>((frames * 1000ULL) / rate);
    snprintf(out,
             n,
             "%lu:%02lu.%03lu",
             static_cast<unsigned long>(ms / 60000),
             static_cast<unsigned long>((ms / 1000) % 60),
             static_cast<unsigned long>(ms % 1000));
}

}  // namespace

void UISampleEditPage::onEnter(lv_obj_t* parent) {
    edit_due_ms_ = 0;
    edit_send_rejected_ = false;
    marker_drag_mask_ = 0;
    params_dirty_ = false;
    wave_status_shown_ = false;
    seam_result_ = {};
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(root_, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    EnsureEnvelopeCacheInitialised();

    buildWaveformPanel(root_);
    buildParamStrip(root_);
    buildBottomRow(root_);
    status_label_ = hintCreate(root_);

    ui_timer_ = lv_timer_create(&UISampleEditPage::uiTimerCb, 50, this);

    // The panel owns the whole waveform cycle from here: it takes the chunk
    // listener, asks the cache for what each view is missing, and re-renders
    // the views as runs land. serviceUi() drives it and reads back events.
    EnvelopePanel::Config panel_cfg;
    panel_cfg.timeout_ms = kRequestTimeoutMs;
    panel_cfg.max_retries = kMaxRequestRetries;
    panel_cfg.settle_ms = kRequestSettleMs;
    EnvelopeSink* sinks[] = {waveform_.get(), splice_left_.get(), splice_right_.get()};
    panel_.attach(panel_cfg, EspEnvelopeLink(), &GetEnvelopeCache(), sinks, 3);
    panel_sample_id_ = 0;

    // The current sample: the Browser's Load, or the Sample Manager's Edit
    // softkey (track-and-patch-model.md §6 stage 0), whichever set it last.
    // Geometry comes from the backend's own cached SampleMetadata rather than
    // the Browser's listing, so any resident sample is editable regardless of
    // how it arrived.
    WaveX::Protocol::SampleMetadata m;
    has_sample_ = currentSampleId() != 0 && inter_mcu_get_sample_meta(currentSampleId(), &m);
    if (!has_sample_) {
        refreshStatus("No sample selected. Select... chooses a loaded sample.");
        refreshParams();
        return;
    }

    // Opens fully zoomed out with the region spanning the whole clip, which is
    // the only starting point from which every marker is reachable.
    applyMeta(m);
    if (total_frames_ == 0) {
        total_frames_ = kFallbackFrames;
        ESP_LOGW(TAG,
                 "No duration in sample metadata; falling back to %lu frames",
                 (unsigned long)total_frames_);
    }
    zoomToFit();

    refreshStatus(m.name);
    refreshParams();
    syncWindows();
}

void UISampleEditPage::buildWaveformPanel(lv_obj_t* parent) {
    lv_obj_t* panel = box(parent, kMargin, kWaveY, kWaveW, kWaveH, UI_COLOR_CARD);
    lv_obj_set_style_border_width(panel, kWaveBorder, 0);
    lv_obj_set_style_border_color(panel, UI_COLOR_LINE, 0);
    lv_obj_set_style_radius(panel, UI_RADIUS_PANEL, 0);
    lv_obj_set_style_pad_all(panel, kWavePad, 0);

    wave_panel_ = panel;
    waveform_ = std::make_unique<WaveformView>(panel, kWaveInnerW, kWaveInnerH);

    // Splice pair, built alongside the continuous view and hidden until a loop
    // marker is focused. Building both up front keeps the swap to a visibility
    // change: creating widgets on a mode switch would put an allocation and a
    // layout pass in the middle of an encoder turn.
    splice_left_ = std::make_unique<WaveformView>(panel, kSpliceHalfW, kWaveInnerH);
    lv_obj_set_pos(splice_left_->root(), 0, 0);
    splice_right_ = std::make_unique<WaveformView>(panel, kSpliceHalfW, kWaveInnerH);
    lv_obj_set_pos(splice_right_->root(), kSpliceHalfW + kSeamW, 0);

    // The seam itself, in the loop colour: what is to its left is the audio
    // that plays last before the loop wraps.
    splice_seam_ = box(panel, kSpliceHalfW, 0, kSeamW, kWaveInnerH, UI_COLOR_ACCENT);

    // Name the view. A splice looks like an ordinary waveform with an
    // unexplained line down it unless it says otherwise, and the whole point
    // of this page's channel labelling was not to leave that ambiguous.
    splice_label_ = label(panel, 8, 4, "RAW LOOP SEAM   end | start", UI_FONT_MICRO, UI_COLOR_DIM);

    for (lv_obj_t* o: {splice_left_->root(), splice_right_->root(), splice_seam_, splice_label_}) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }

    // Loop region tint: accent fill at low opa between LS and LE, shown only
    // while the loop is on (refreshParams()). Sized/positioned every refresh;
    // 1px placeholder width here, never drawn before the first layout.
    loop_tint_ = box(parent, kMargin, kWaveY, 1, kWaveH, UI_COLOR_ACCENT);
    lv_obj_set_style_bg_opa(loop_tint_, LV_OPA_10, 0);
    lv_obj_add_flag(loop_tint_, LV_OBJ_FLAG_HIDDEN);

    // Region markers (design turn 2e): a 2px FG line the height of the panel,
    // with a small FG-filled mono-micro tag at the TOP edge - S left-aligned
    // to its line, E right-aligned to its line.
    marker_s_line_ = box(parent, kMargin, kWaveY, kMarkerLineW, kWaveH, UI_COLOR_FG);
    marker_e_line_ =
        box(parent, kMargin + kWaveW - kMarkerLineW, kWaveY, kMarkerLineW, kWaveH, UI_COLOR_FG);
    marker_s_ = box(parent, kMargin, kWaveY, kTagWSingle, kTagH, UI_COLOR_FG);
    lv_obj_t* ls = label(marker_s_, 0, 0, "S", UI_FONT_MONO_MICRO, UI_COLOR_BG);
    lv_obj_center(ls);
    marker_e_ =
        box(parent, kMargin + kWaveW - kTagWSingle, kWaveY, kTagWSingle, kTagH, UI_COLOR_FG);
    lv_obj_t* le = label(marker_e_, 0, 0, "E", UI_FONT_MONO_MICRO, UI_COLOR_BG);
    lv_obj_center(le);

    // Loop markers: an accent line at the BOTTOM edge, so they never overlap
    // S/E even when a loop sits exactly on the region bounds - which is the
    // default - with an accent-filled tag matching S/E's alignment scheme.
    marker_ls_line_ = box(parent, kMargin, kWaveY, kMarkerLineW, kWaveH, UI_COLOR_ACCENT);
    marker_le_line_ =
        box(parent, kMargin + kWaveW - kMarkerLineW, kWaveY, kMarkerLineW, kWaveH, UI_COLOR_ACCENT);
    marker_ls_ = box(parent, kMargin, kWaveY + kWaveH - kTagH, kTagWDouble, kTagH, UI_COLOR_ACCENT);
    lv_obj_t* lls = label(marker_ls_, 0, 0, "LS", UI_FONT_MONO_MICRO, UI_COLOR_ACCENT_FG);
    lv_obj_center(lls);
    marker_le_ = box(parent,
                     kMargin + kWaveW - kTagWDouble,
                     kWaveY + kWaveH - kTagH,
                     kTagWDouble,
                     kTagH,
                     UI_COLOR_ACCENT);
    lv_obj_t* lle = label(marker_le_, 0, 0, "LE", UI_FONT_MONO_MICRO, UI_COLOR_ACCENT_FG);
    lv_obj_center(lle);

    // Touch-draggable (roadmap 1.5.2 item 2). The tags are smaller than a
    // comfortable touch target, so the hit area is extended rather than the
    // drawn tag made bigger - the design's geometry stays put and the thing
    // you can hit is larger than the thing you can see. The tag itself (not
    // the decorative line) stays the event target, unchanged from before.
    for (lv_obj_t* handle: {marker_s_, marker_e_, marker_ls_, marker_le_}) {
        lv_obj_add_flag(handle, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(handle, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(handle, LV_OBJ_FLAG_SCROLL_CHAIN);
        lv_obj_set_ext_click_area(handle, kMarkerExtClick);
        lv_obj_add_event_cb(handle, &UISampleEditPage::handleEventCb, LV_EVENT_PRESSED, this);
        lv_obj_add_event_cb(handle, &UISampleEditPage::handleEventCb, LV_EVENT_PRESSING, this);
        lv_obj_add_event_cb(handle, &UISampleEditPage::handleEventCb, LV_EVENT_RELEASED, this);
        lv_obj_add_event_cb(handle, &UISampleEditPage::handleEventCb, LV_EVENT_PRESS_LOST, this);
    }
    // Decoration, not separate controls (matches ValueTile's bar/knob): must
    // not steal a touch meant for the tag it rides under.
    for (lv_obj_t* deco:
         {marker_s_line_, marker_e_line_, marker_ls_line_, marker_le_line_, loop_tint_}) {
        lv_obj_remove_flag(deco, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(deco, LV_OBJ_FLAG_SCROLLABLE);
    }
}

void UISampleEditPage::buildParamStrip(lv_obj_t*) {
    first_card_ = std::clamp<int>(focus_ - (kVisibleCards - 1), 0, PARAM_COUNT - kVisibleCards);
    layoutParamStrip();
    refreshFocusRing();
}

void UISampleEditPage::buildParamCard(uint8_t i) {
    static const char* titles[PARAM_COUNT] = {"START",
                                              "END",
                                              "LOOP START",
                                              "LOOP END",
                                              "GAIN",
                                              "FADE IN",
                                              "FADE OUT",
                                              "CROSSFADE",
                                              "CHANNEL",
                                              "ZOOM"};
    cards_[i] = valueTileCreate(root_, kMargin, kStripY, kCardW, kCardH, titles[i], nullptr);
    lv_obj_add_event_cb(
        cards_[i].card,
        [](lv_event_t* event) {
            auto* self = static_cast<UISampleEditPage*>(lv_event_get_user_data(event));
            if (self->seam_pending_)
                return;
            for (uint8_t p = 0; p < PARAM_COUNT; ++p) {
                if (self->cards_[p].card == lv_event_get_current_target(event)) {
                    self->focus_ = p;
                    self->refreshFocusRing();
                    break;
                }
            }
        },
        LV_EVENT_PRESSED,
        this);
    valueTileSetOnAdjust(cards_[i], [this, i](int steps) {
        focus_ = i;
        refreshFocusRing();
        adjustFocused(steps);
    });
}

// Only the four visible cards are needed on entry. A later page of controls
// initializes from the same parameter state, then keeps its widgets until exit.
bool UISampleEditPage::layoutParamStrip() {
    if (focus_ < first_card_)
        first_card_ = focus_;
    else if (focus_ >= first_card_ + kVisibleCards)
        first_card_ = focus_ - (kVisibleCards - 1);
    bool created = false;
    static const char* const kBadges[kVisibleCards] = {"E1", "E2", "E3", "E4"};
    for (uint8_t i = 0; i < PARAM_COUNT; ++i) {
        const int slot = i - first_card_;
        if (slot < 0 || slot >= kVisibleCards) {
            if (cards_[i].card)
                lv_obj_add_flag(cards_[i].card, LV_OBJ_FLAG_HIDDEN);
        } else {
            if (!cards_[i].card) {
                buildParamCard(i);
                created = true;
            }
            lv_obj_remove_flag(cards_[i].card, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_x(cards_[i].card, kMargin + slot * kCardPitch);
            // The badge names the encoder SLOT, not the parameter - it has to
            // follow paging so E1-E4 always match the four cards on screen.
            valueTileSetBadge(cards_[i], kBadges[slot]);
        }
    }
    return created;
}

// LOOP and CHANNEL: a second, touch-first way to reach loop_enabled_ and
// channel_mode_ through the same sendEdit() path the paged CHANNEL card, the
// encoder and the Shift > Loop On/Off softkey already use. CHANNEL stays in
// the paged PARAM strip too (PARAM_CHANNEL, PARAM_COUNT unchanged) - dropping
// it there would renumber every FOCUS index the HIL suite and the widget
// tests already rely on, which the relayout does not need to risk. LOOP was
// never a paged parameter (Shift-only before this), so its toggle here adds
// a path rather than duplicating one.
void UISampleEditPage::buildBottomRow(lv_obj_t* parent) {
    lv_obj_t* loop_card = cardCreate(parent, kMargin, kBottomY, kLoopW, kBottomH);
    capsLabelCreate(loop_card, "LOOP", 16, 16);
    static const char* const views[] = {"Regular", "Seam"};
    loop_view_ = segmentedCreate(loop_card, 16, 48, kLoopW - 32, UI_CONTROL_HEIGHT, views, 2);
    segmentedSetOnSelect(loop_view_, [this](int index) {
        seam_view_ = index == 1;
        params_dirty_ = true;
    });
    loop_toggle_ = toggleCreate(loop_card, kLoopW - UI_PAGE_PAD - UI_TOGGLE_WIDTH, UI_PAGE_PAD);
    toggleSetOnChange(loop_toggle_, [this](bool on) {
        if (!has_sample_ || seam_pending_)
            return;
        loop_enabled_ = on;
        params_dirty_ = true;
        sendEdit();
        UINavigator::instance().refreshSoftkeys();
    });

    lv_obj_t* channel_card = cardCreate(parent, kChannelX, kBottomY, kChannelW, kBottomH);
    capsLabelCreate(channel_card, "CHANNEL", 16, 16);
    static const char* const kChannelLabels[4] = {"Stereo", "L", "R", "Sum"};
    channel_seg_ = segmentedCreate(channel_card,
                                   16,
                                   kBottomH - UI_PAGE_PAD - UI_CONTROL_HEIGHT,
                                   kChannelW - 32,
                                   UI_CONTROL_HEIGHT,
                                   kChannelLabels,
                                   4);
    segmentedSetOnSelect(channel_seg_, [this](int index) {
        if (!has_sample_ || seam_pending_ || index < 0)
            return;
        channel_mode_ = static_cast<uint8_t>(std::clamp(index, 0, 3));
        // Picking a channel is also a statement about which parameter is
        // being worked on, same as dragging a waveform handle - see
        // onHandleDrag()'s comment on the same point.
        focus_ = PARAM_CHANNEL;
        params_dirty_ = true;
        sendEdit();
        refreshFocusRing();
    });

    lv_obj_t* info = cardCreate(parent, kInfoX, kBottomY, kInfoW, kBottomH);
    info_label_ = label(info, 16, 38, "", UI_FONT_MONO_SMALL, UI_COLOR_FG);
    path_label_ = label(info, 16, 65, "", UI_FONT_MONO_MICRO, UI_COLOR_DIM);
    lv_obj_set_width(path_label_, kInfoW - 32);
    lv_label_set_long_mode(path_label_, LV_LABEL_LONG_DOT);
}

bool UISampleEditPage::canLeave() {
    if (edit_due_ms_)
        sendEdit();
    return !edit_send_rejected_;
}

void UISampleEditPage::onExit() {
    seam_pending_ = 0;
    marker_drag_mask_ = 0;
    edit_wait_until_ = 0;
    seam_text_[0] = 0;
    // Publish the final coalesced drag for the old sample before a picker can
    // change the shared selection. Never carry it into the next page entry.
    if (edit_due_ms_) {
        edit_due_ms_ = 0;
        sendEdit();
    }
    // Detach first. It releases the chunk listener before anything else, so
    // deleting the timer and the views below cannot race a chunk arriving on
    // the RX task, and it releases the cache's run in flight, which would
    // otherwise wedge the shared cache for whatever draws a waveform next.
    panel_.detach();
    if (auditioning_) {
        inter_mcu_send_sample_stop_req();
        auditioning_ = false;
    }
    if (ui_timer_) {
        lv_timer_delete(ui_timer_);
        ui_timer_ = nullptr;
    }
    waveform_.reset();
    splice_left_.reset();
    splice_right_.reset();
    if (root_) {
        lv_obj_del(root_);
        root_ = nullptr;
    }
    status_label_ = nullptr;
    info_label_ = nullptr;
    path_label_ = nullptr;
    marker_s_ = nullptr;
    marker_e_ = nullptr;
    marker_s_line_ = nullptr;
    marker_e_line_ = nullptr;
    marker_ls_ = nullptr;
    marker_le_ = nullptr;
    marker_ls_line_ = nullptr;
    marker_le_line_ = nullptr;
    loop_tint_ = nullptr;
    loop_toggle_ = Toggle{};
    loop_view_ = Segmented{};
    channel_seg_ = Segmented{};
    channel_seg_mono_ = false;
    for (auto& c: cards_) {
        c = ValueTile{};
    }
}

void UISampleEditPage::onInput(const InputEvent& evt) {
    // NAV_A chooses the parameter, NAV_B changes it, and a push of either encoder runs
    // Audition / Stop. steps() is the shared encoder contract - magnitude from delta,
    // direction from the event type (roadmap 1.5.2 item 5).
    if (evt.type == InputType::EncoderRight || evt.type == InputType::EncoderLeft) {
        if (seam_pending_)
            return;
        const int next = std::clamp(int(focus_) + (evt.steps() > 0 ? 1 : -1), 0, PARAM_COUNT - 1);
        if (next != focus_) {
            focus_ = static_cast<uint8_t>(next);
            refreshFocusRing();
        }
    } else if (evt.isNavBTurn()) {
        adjustFocused(evt.steps());
    } else if (evt.isPush()) {
        if (has_sample_ && (auditioning_ || !seam_pending_))
            toggleAudition();
    }
}

std::array<Softkey, NUM_SOFTKEYS> UISampleEditPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    keys[0] = {"Select...", []() { UINavigator::instance().push(createSamplePickerPage()); }};
    // Toggles to Stop while playing, matching the sample browser. Two keys for
    // one mutually-exclusive action would waste a slot on a row that is
    // already short.
    keys[1] = {auditioning_ ? "Stop" : "Audition",
               [this]() { toggleAudition(); },
               has_sample_ && (auditioning_ || !seam_pending_),
               "Waiting for sample seam"};
    keys[2] = {loop_enabled_ ? "Loop Off" : "Loop On", [this]() {
                   if (!has_sample_ || seam_pending_)
                       return;
                   loop_enabled_ = !loop_enabled_;
                   params_dirty_ = true;
                   sendEdit();
                   UINavigator::instance().refreshSoftkeys();
               }};
    keys[3] = {
        focus_ <= PARAM_LOOP_END ? "Snap" : (focus_ == PARAM_GAIN ? "Gain 0dB" : "Check Seam"),
        [this]() {
            if (!has_sample_ || seam_pending_)
                return;
            if (focus_ != PARAM_GAIN) {
                requestSeam(focus_ <= PARAM_LOOP_END);
                return;
            }
            gain_db_x10_ = 0;
            params_dirty_ = true;
            sendEdit();
        }};
    // A ROM waveform (Stage 8b) has no card file to overwrite: Save is refused
    // for it, Save As (a copy on the card) stays available.
    const bool rom_sample = WaveX::Audio::RomWaveforms::IsRomPath(sample_name_);
    keys[4] = {"Save as...",
               [this] {
                   if (sampleAvailable())
                       UINavigator::instance().push(createSampleFilePage(currentSampleId(), true));
               },
               has_sample_,
               "Select a sample"};
    keys[5] = {"Save",
               [this] {
                   if (sampleAvailable())
                       UINavigator::instance().push(createSampleFilePage(currentSampleId(), false));
               },
               has_sample_ && !rom_sample,
               rom_sample ? "ROM waveform is read-only. Use Save As." : "Select a sample",
               false,
               SoftkeyRole::Primary};
    for (size_t i = 3; i < keys.size(); ++i) {
        if (!has_sample_ || seam_pending_) {
            keys[i].enabled = false;
            keys[i].why = "Waiting for sample";
        }
    }
    keys[2].enabled = keys[3].enabled = has_sample_ && !seam_pending_;
    return keys;
}

// Shifted row: the one destructive action.
std::array<Softkey, NUM_SOFTKEYS> UISampleEditPage::getShiftedSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    keys[5] = {"Reset",
               [this]() {
                   if (!has_sample_ || seam_pending_)
                       return;
                   start_frame_ = 0;
                   end_frame_ = total_frames_;
                   loop_start_ = 0;
                   loop_end_ = total_frames_;
                   gain_db_x10_ = 0;
                   crossfade_ms_ = 0;
                   zoomToFit();
                   params_dirty_ = true;
                   sendEdit();
               },
               has_sample_ && !seam_pending_,
               "Waiting for sample",
               false,
               SoftkeyRole::Destructive};
    return keys;
}

// The Pool id resolves to a card path on the backend. This shares Browse's
// singleton stream, with the selected sample's metadata and no Track binding.
void UISampleEditPage::toggleAudition() {
    if (!sampleAvailable()) {
        retireSample();
        return;
    }
    if (!has_sample_) {
        refreshStatus("No sample loaded. Load via Sample Browser first.");
        return;
    }

    if (auditioning_) {
        if (inter_mcu_send_sample_stop_req() == ESP_OK) {
            auditioning_ = false;
            refreshStatus("Stopped");
        } else {
            refreshStatus("Stop request failed");
        }
    } else {
        if (seam_pending_)
            return;
        // The Pool owns the sample and its edits. Audition streams its card
        // file (a `rom:` sample, its resident table) through the dedicated
        // preview path; it never claims a Track.
        sendEdit();
        if (edit_send_rejected_)
            return;
        if (inter_mcu_send_sample_audition(currentSampleId()) == ESP_OK) {
            auditioning_ = true;
            refreshStatus("Audition requested");
        } else {
            refreshStatus("Audition request failed");
        }
    }
    UINavigator::instance().refreshSoftkeys();
}

void UISampleEditPage::clampMarkers() {
    // Same ordering the backend enforces, applied here too so the display
    // never shows a region the engine would silently reject. The backend
    // stays the authority; this only keeps the UI honest about it.
    if (total_frames_ == 0) {
        return;
    }
    if (end_frame_ > total_frames_) {
        end_frame_ = total_frames_;
    }
    if (start_frame_ >= end_frame_) {
        start_frame_ = end_frame_ > 0 ? end_frame_ - 1 : 0;
    }
    if (loop_end_ <= start_frame_ || loop_end_ > end_frame_) {
        loop_end_ = end_frame_;
    }
    if (loop_start_ < start_frame_) {
        loop_start_ = start_frame_;
    }
    if (loop_start_ >= loop_end_) {
        loop_start_ = loop_end_ > start_frame_ ? loop_end_ - 1 : start_frame_;
    }
    if (loop_enabled_ && end_frame_ - start_frame_ >= kMinLoopFrames &&
        loop_end_ - loop_start_ < kMinLoopFrames) {
        if (focus_ == PARAM_LOOP_END) {
            loop_start_ = std::min(loop_start_, end_frame_ - kMinLoopFrames);
            loop_end_ = std::clamp(loop_end_, loop_start_ + kMinLoopFrames, end_frame_);
        } else {
            loop_end_ = std::max(loop_end_, start_frame_ + kMinLoopFrames);
            loop_start_ = std::clamp(loop_start_, start_frame_, loop_end_ - kMinLoopFrames);
        }
    }
}

void UISampleEditPage::adjustFocused(int steps) {
    if (!has_sample_ || total_frames_ == 0 || seam_pending_)
        return;
    if (focus_ == PARAM_ZOOM) {
        // Clockwise zooms in, one halving per detent.
        for (int i = 0; i < (steps < 0 ? -steps : steps); ++i)
            setZoom(steps > 0 ? 1 : -1);
        return;
    }
    if (focus_ == PARAM_CHANNEL) {
        channel_mode_ = static_cast<uint8_t>(std::clamp(int(channel_mode_) + steps, 0, 3));
        params_dirty_ = true;
        sendEdit();
        return;
    }
    if (focus_ == PARAM_CROSSFADE) {
        crossfade_ms_ = static_cast<uint8_t>(
            std::clamp(int(crossfade_ms_) + steps, 0, int(WaveX::Protocol::kMaxLoopCrossfadeMs)));
        params_dirty_ = true;
        sendEdit();
        return;
    }
    if (focus_ == PARAM_FADE_IN || focus_ == PARAM_FADE_OUT) {
        // 1 ms a detent up to 20 ms, then 5 ms - a de-click lives in the first
        // few milliseconds, and a fade you can hear as a fade lives above 50,
        // so a single linear step would make one of the two useless.
        uint16_t& target = (focus_ == PARAM_FADE_IN) ? fade_in_ms_ : fade_out_ms_;
        int32_t v = target;
        for (int i = 0; i < (steps < 0 ? -steps : steps); ++i) {
            const int32_t step = (v >= 20) ? 5 : 1;
            v += (steps < 0) ? -step : step;
            if (v < 0) {
                v = 0;
            }
        }
        if (v > kMaxFadeMs) {
            v = kMaxFadeMs;
        }
        target = static_cast<uint16_t>(v);
        params_dirty_ = true;
        sendEdit();
        return;
    }
    if (focus_ == PARAM_GAIN) {
        // 0.5 dB a detent over -24..+12 dB.
        int32_t g = gain_db_x10_ + steps * 5;
        if (g < -240) {
            g = -240;
        }
        if (g > 120) {
            g = 120;
        }
        gain_db_x10_ = static_cast<int16_t>(g);
        params_dirty_ = true;
        sendEdit();
        return;
    }

    // One detent moves 1/200th of the VISIBLE span, so the same gesture is
    // coarse when zoomed out and fine when zoomed in. Scaling by the whole
    // sample instead would make a three-minute file unadjustable.
    const uint32_t span = view_frames_ ? view_frames_ : total_frames_;
    const int32_t step = static_cast<int32_t>(span / 200) + 1;
    const int64_t delta = static_cast<int64_t>(steps) * step;

    uint32_t* target = nullptr;
    switch (focus_) {
        case PARAM_START:
            target = &start_frame_;
            break;
        case PARAM_END:
            target = &end_frame_;
            break;
        case PARAM_LOOP_START:
            target = &loop_start_;
            break;
        case PARAM_LOOP_END:
            target = &loop_end_;
            break;
        default:
            return;
    }
    int64_t v = static_cast<int64_t>(*target) + delta;
    if (v < 0) {
        v = 0;
    }
    if (v > static_cast<int64_t>(total_frames_)) {
        v = total_frames_;
    }
    const uint32_t gap =
        loop_enabled_ && end_frame_ - start_frame_ >= kMinLoopFrames ? kMinLoopFrames : 1;
    if (focus_ == PARAM_LOOP_START)
        v = std::clamp<int64_t>(
            v,
            start_frame_,
            std::max(start_frame_, loop_end_ >= gap ? loop_end_ - gap : start_frame_));
    else if (focus_ == PARAM_LOOP_END)
        v = std::clamp<int64_t>(v, std::min(loop_start_ + gap, end_frame_), end_frame_);
    *target = static_cast<uint32_t>(v);
    clampMarkers();

    // Follow the marker if it leaves the visible span, otherwise adjusting a
    // marker while zoomed in silently pushes it off-screen.
    if (*target < view_start_ || *target > view_start_ + view_frames_) {
        const uint32_t half = view_frames_ / 2;
        view_start_ = (*target > half) ? (*target - half) : 0;
        if (view_start_ + view_frames_ > total_frames_) {
            view_start_ = (total_frames_ > view_frames_) ? total_frames_ - view_frames_ : 0;
        }
    }

    params_dirty_ = true;
    sendEdit();
}

void UISampleEditPage::zoomToFit() {
    view_start_ = 0;
    view_frames_ = total_frames_;
}

void UISampleEditPage::setZoom(int direction) {
    if (!has_sample_ || total_frames_ == 0) {
        return;
    }
    // Anchor on the focused marker, not on the view centre: zooming in is
    // nearly always "show me more detail around the thing I am moving".
    uint32_t anchor = view_start_ + view_frames_ / 2;
    switch (focus_ == PARAM_ZOOM ? anchor_ : focus_) {
        case PARAM_START:
            anchor = start_frame_;
            break;
        case PARAM_END:
            anchor = end_frame_;
            break;
        case PARAM_LOOP_START:
            anchor = loop_start_;
            break;
        case PARAM_LOOP_END:
            anchor = loop_end_;
            break;
        default:
            break;
    }

    if (direction > 0) {
        view_frames_ = std::max(kMinWindow, view_frames_ / 2);
    } else {
        // Out is capped at the whole sample - it used to be capped at a fixed
        // 48000 frames, which is why it appeared not to zoom out at all on
        // anything longer than a second.
        view_frames_ = std::min(total_frames_, view_frames_ * 2);
    }

    const uint32_t half = view_frames_ / 2;
    view_start_ = (anchor > half) ? (anchor - half) : 0;
    if (view_start_ + view_frames_ > total_frames_) {
        view_start_ = (total_frames_ > view_frames_) ? total_frames_ - view_frames_ : 0;
    }

    params_dirty_ = true;
}

// Adopts the backend's view. Called on entry and whenever a fresh record
// arrives, so the display always shows what the engine actually applied -
// which matters because the backend clamps and can refuse a short loop.
void UISampleEditPage::applyMeta(const WaveX::Protocol::SampleMetadata& m) {
    backend_session_ = m.backend_session;
    editing_sample_id_ = m.sample_id;
    sample_rate_ = m.sample_rate ? m.sample_rate : 48000;
    total_frames_ = m.total_frames;
    generation_ = m.generation;
    start_frame_ = m.start_frame;
    end_frame_ = m.end_frame;
    loop_start_ = m.loop_start;
    loop_end_ = m.loop_end;
    loop_enabled_ = (m.loop_enabled != 0);
    gain_db_x10_ = m.gain_db_x10;
    fade_in_ms_ = m.fade_in_ms;
    fade_out_ms_ = m.fade_out_ms;
    crossfade_ms_ = m.loop_crossfade_ms;
    channel_mode_ = m.channel_mode;
    source_channels_ = m.channels;
    // The card path for the info card's dim path line - m.name carries the
    // whole path, not a basename (see ui_sample_manager_page.cpp).
    std::strncpy(sample_name_, m.name, sizeof(sample_name_) - 1);
    sample_name_[sizeof(sample_name_) - 1] = 0;
    const uint8_t label_mode = source_channels_ == 1 ? 0 : channel_mode_;
    waveform_->setMonoLabel(label_mode);
    splice_left_->setMonoLabel(label_mode);
    splice_right_->setMonoLabel(label_mode);
    if (view_frames_ == 0 || view_frames_ > total_frames_) {
        zoomToFit();
    }
    params_dirty_ = true;
}

void UISampleEditPage::sendEdit() {
    if (!sampleAvailable()) {
        retireSample();
        return;
    }
    clampMarkers();
    // end_frame/loop_end are sent verbatim rather than as the 0 sentinel: we
    // know the real length here, so let the backend clamp against the file
    // rather than guessing what "to the end" meant.
    seam_text_[0] = 0;
    auto edit = WaveX::Protocol::SampleEditMessage(currentSampleId(),
                                                   loop_enabled_,
                                                   gain_db_x10_,
                                                   start_frame_,
                                                   end_frame_,
                                                   loop_start_,
                                                   loop_end_,
                                                   fade_in_ms_,
                                                   fade_out_ms_);
    edit.loop_crossfade_ms = crossfade_ms_;
    edit.channel_mode = channel_mode_;
    edit.backend_session = backend_session_;
    const auto result = inter_mcu_send_sample_edit(currentSampleId(),
                                                   loop_enabled_,
                                                   gain_db_x10_,
                                                   start_frame_,
                                                   end_frame_,
                                                   loop_start_,
                                                   loop_end_,
                                                   fade_in_ms_,
                                                   fade_out_ms_,
                                                   crossfade_ms_,
                                                   channel_mode_,
                                                   backend_session_);
    const auto now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    if (result != ESP_OK) {
        // The queue never admitted this edit. Keep the latest local values
        // through stale readback and retry their enqueue from the UI timer.
        edit_send_rejected_ = true;
        edit_due_ms_ = now + kEditSettleMs;
        refreshStatus("Audio link busy; edit pending");
        return;
    }
    if (edit_send_rejected_)
        refreshStatus("Edit sent");
    edit_send_rejected_ = false;
    edit_due_ms_ = 0;
    sent_edit_ = edit;
    edit_wait_until_ = now + 500;
}

void UISampleEditPage::refreshParams() {
    char buf[40];
    const uint32_t span = view_frames_ ? view_frames_ : 1;

    struct Mark {
        uint8_t p;
        uint32_t v;
    };
    const Mark marks[4] = {{PARAM_START, start_frame_},
                           {PARAM_END, end_frame_},
                           {PARAM_LOOP_START, loop_start_},
                           {PARAM_LOOP_END, loop_end_}};
    for (const auto& m: marks) {
        if (!cards_[m.p].value) {
            continue;
        }
        formatFrames(buf, sizeof(buf), m.v, sample_rate_);
        valueTileSetValue(cards_[m.p], buf);
        // Position within the WHOLE sample, not the zoom window: zooming
        // should not make a marker's bar appear to jump.
        const int pct = total_frames_
                            ? static_cast<int>(std::min<uint64_t>(
                                  100, (static_cast<uint64_t>(m.v) * 100ull) / total_frames_))
                            : 0;
        valueTileSetFill(cards_[m.p], static_cast<float>(pct) / 100.0f);
    }

    if (cards_[PARAM_GAIN].value) {
        snprintf(buf,
                 sizeof(buf),
                 "%s%d.%d dB",
                 gain_db_x10_ > 0 ? "+" : "",
                 gain_db_x10_ / 10,
                 (gain_db_x10_ < 0 ? -gain_db_x10_ : gain_db_x10_) % 10);
        valueTileSetValue(cards_[PARAM_GAIN], buf);
        const int pct = ((gain_db_x10_ + 240) * 100) / 360;  // -24..+12 dB
        valueTileSetFill(cards_[PARAM_GAIN], static_cast<float>(pct) / 100.0f);
        // Boost and cut are opposite sides of unity gain and only one of them
        // can clip. As a tone this survives focus changes; as a raw fill colour
        // it was overwritten the next time the selection moved.
        valueTileSetTone(cards_[PARAM_GAIN],
                         gain_db_x10_ > 0   ? TileTone::Positive
                         : gain_db_x10_ < 0 ? TileTone::Negative
                                            : TileTone::Neutral);
    }

    for (uint8_t p: {static_cast<uint8_t>(PARAM_FADE_IN), static_cast<uint8_t>(PARAM_FADE_OUT)}) {
        if (!cards_[p].value) {
            continue;
        }
        const uint16_t ms = (p == PARAM_FADE_IN) ? fade_in_ms_ : fade_out_ms_;
        if (ms == 0) {
            snprintf(buf, sizeof(buf), "off");
        } else {
            snprintf(buf, sizeof(buf), "%u ms", (unsigned)ms);
        }
        valueTileSetValue(cards_[p], buf);
        const int pct = (ms * 100) / kMaxFadeMs;
        valueTileSetFill(cards_[p], static_cast<float>(pct) / 100.0f);
        // Doing the de-click job, or long enough to be heard as a fade - two
        // different intentions, and the number alone does not say which.
        valueTileSetTone(cards_[p], ms <= 5 ? TileTone::Positive : TileTone::Neutral);
    }

    if (cards_[PARAM_ZOOM].card) {
        const uint32_t ratio = view_frames_ ? total_frames_ / view_frames_ : 1;
        snprintf(buf, sizeof(buf), "1:%lu", (unsigned long)(ratio ? ratio : 1));
        valueTileSetValue(cards_[PARAM_ZOOM], buf);
        valueTileSetFill(cards_[PARAM_ZOOM],
                         total_frames_ ? 1.f - static_cast<float>(view_frames_) /
                                                   static_cast<float>(total_frames_)
                                       : 0.f);
    }
    snprintf(buf, sizeof(buf), "%u ms", unsigned(crossfade_ms_));
    valueTileSetValue(cards_[PARAM_CROSSFADE], crossfade_ms_ ? buf : "off");
    if (cards_[PARAM_CROSSFADE].card)
        valueTileSetFill(cards_[PARAM_CROSSFADE], crossfade_ms_ / 20.f);
    static const char* const modes[] = {"Recorded", "Left", "Right", "Mono Sum"};
    valueTileSetValue(cards_[PARAM_CHANNEL], modes[channel_mode_ <= 3 ? channel_mode_ : 0]);
    if (cards_[PARAM_CHANNEL].card)
        valueTileSetFill(cards_[PARAM_CHANNEL], channel_mode_ / 3.f);
    layoutParamStrip();

    // The bottom-row CHANNEL segmented control mirrors the same channel_mode_
    // the paged card above shows - two ways to reach one value, per design
    // turn 2e. L/R (indices 1, 2) are disabled for a mono source: there is no
    // second channel for them to mean anything about.
    if (channel_seg_.matrix) {
        segmentedSetChecked(channel_seg_, channel_mode_ <= 3 ? channel_mode_ : 0);
        segmentedSetEnabled(channel_seg_, has_sample_ && !seam_pending_);
        const bool mono = source_channels_ == 1;
        if (mono != channel_seg_mono_) {
            channel_seg_mono_ = mono;
            for (uint32_t idx: {1u, 2u}) {
                if (mono)
                    lv_buttonmatrix_set_button_ctrl(
                        channel_seg_.matrix, idx, LV_BUTTONMATRIX_CTRL_DISABLED);
                else
                    lv_buttonmatrix_clear_button_ctrl(
                        channel_seg_.matrix, idx, LV_BUTTONMATRIX_CTRL_DISABLED);
            }
        }
    }
    // LOOP toggle: same optimistic-then-reconciled loop_enabled_ every other
    // control on this page already reads.
    segmentedSetChecked(loop_view_, seam_view_ ? 1 : 0);
    segmentedSetEnabled(loop_view_, has_sample_ && loop_enabled_ && !seam_pending_);
    if (loop_toggle_.sw) {
        toggleSet(loop_toggle_, loop_enabled_);
        toggleSetEnabled(loop_toggle_, has_sample_ && !seam_pending_);
    }

    // Turning Loop off while a loop marker is focused has to drop the seam
    // view, and that path sets params_dirty_ rather than touching focus - so
    // the mode is re-evaluated here as well as on focus changes.
    updateWaveformMode();

    // Handles are placed against the ZOOM window, which is what the waveform
    // beneath them shows. A marker outside the window parks at the edge rather
    // than disappearing, so it stays reachable. Each marker is a small
    // draggable tag riding a full-height 2px line; the tag stays the event
    // target (unchanged touch/drag behaviour), the line is decoration.
    auto frameX = [&](uint32_t frame) -> int {
        int64_t rel = static_cast<int64_t>(frame) - static_cast<int64_t>(view_start_);
        int64_t x = (rel * kWaveW) / static_cast<int64_t>(span);
        if (x < 0) {
            x = 0;
        }
        if (x > kWaveW) {
            x = kWaveW;
        }
        return static_cast<int>(x);
    };
    auto placeMarker = [&](lv_obj_t* tag, lv_obj_t* line, int x, int tag_w, bool right_aligned) {
        if (!tag || !line) {
            return;
        }
        int line_x = x;
        if (line_x > kWaveW - kMarkerLineW) {
            line_x = kWaveW - kMarkerLineW;
        }
        lv_obj_set_x(line, kMargin + line_x);
        int tag_x = right_aligned ? line_x - tag_w : line_x;
        if (tag_x < 0) {
            tag_x = 0;
        }
        if (tag_x > kWaveW - tag_w) {
            tag_x = kWaveW - tag_w;
        }
        lv_obj_set_x(tag, kMargin + tag_x);
    };
    const int start_x = frameX(start_frame_);
    const int end_x = frameX(end_frame_);
    const int ls_x = frameX(loop_start_);
    const int le_x = frameX(loop_end_);
    placeMarker(marker_s_, marker_s_line_, start_x, kTagWSingle, false);
    placeMarker(marker_e_, marker_e_line_, end_x, kTagWSingle, true);
    placeMarker(marker_ls_, marker_ls_line_, ls_x, kTagWDouble, false);
    placeMarker(marker_le_, marker_le_line_, le_x, kTagWDouble, true);

    if (loop_tint_) {
        const int lo = std::min(ls_x, le_x);
        const int hi = std::max(ls_x, le_x);
        lv_obj_set_x(loop_tint_, kMargin + lo);
        lv_obj_set_width(loop_tint_, std::max(0, hi - lo));
        // splice_shown_ (just settled by updateWaveformMode() above) also
        // hides the tint - it describes a position in the continuous view,
        // same as the line/tag markers it sits between.
        if (loop_enabled_ && !splice_shown_)
            lv_obj_remove_flag(loop_tint_, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(loop_tint_, LV_OBJ_FLAG_HIDDEN);
    }

    // Loop handles dim when looping is off: they still show where the loop
    // would be, without implying it is running.
    if (marker_ls_ && marker_le_) {
        const lv_opa_t opa = loop_enabled_ ? LV_OPA_COVER : LV_OPA_40;
        lv_obj_set_style_bg_opa(marker_ls_, opa, 0);
        lv_obj_set_style_bg_opa(marker_le_, opa, 0);
        lv_obj_set_style_bg_opa(marker_ls_line_, opa, 0);
        lv_obj_set_style_bg_opa(marker_le_line_, opa, 0);
    }

    // Info card: "sel <duration> / <rate>k / zoom 1:<ratio>" in mono small,
    // and the sample's card path in mono micro dim underneath - the same
    // selection/rate/zoom facts the info strip always showed, compacted per
    // design turn 2e. Loop state and crossfade overlap are visible elsewhere
    // now (the LOOP card, the tint, the CROSSFADE param card), so they are
    // not repeated here.
    if (info_label_) {
        char sel[32];
        formatFrames(sel, sizeof(sel), end_frame_ - start_frame_, sample_rate_);
        char line[96];
        snprintf(line,
                 sizeof(line),
                 "sel %s / %lu.%luk / zoom 1:%lu",
                 sel,
                 (unsigned long)(sample_rate_ / 1000),
                 (unsigned long)((sample_rate_ % 1000) / 100),
                 (unsigned long)(view_frames_ ? total_frames_ / view_frames_ : 1));
        labelSet(info_label_, line);
    }
    if (path_label_) {
        labelSet(path_label_, sample_name_[0] ? sample_name_ : "No sample");
    }
}

// Touch events for the four handles. UI task, like every LVGL callback here.
void UISampleEditPage::handleEventCb(lv_event_t* e) {
    auto* self = static_cast<UISampleEditPage*>(lv_event_get_user_data(e));
    if (!self || self->seam_pending_) {
        return;
    }
    // current_target, not target: the handles carry a label child, and an
    // event bubbling up from it would otherwise match none of the four.
    auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    const uint8_t bit = target == self->marker_s_    ? 1
                        : target == self->marker_e_  ? 2
                        : target == self->marker_ls_ ? 4
                                                     : 8;
    const auto code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        self->marker_drag_mask_ |= bit;
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        self->marker_drag_mask_ &= ~bit;
        // Commit the final position immediately rather than waiting out the
        // coalescing window: letting go is an explicit "this is where I want
        // it", and an edit that lands 80 ms later feels like a bug.
        //
        // Only when one is actually owed. A non-zero deadline means the marker
        // has moved since the last send; zero means the coalescing timer
        // already flushed it, and re-sending would put a duplicate on the link
        // for every tap that did not move anything.
        if (self->edit_due_ms_ != 0) {
            self->edit_due_ms_ = 0;
            self->sendEdit();
        }
        self->refreshFocusRing();
        return;
    }
    self->onHandleDrag(e, target);
}

bool UISampleEditPage::pointerFrame(lv_event_t* e, uint32_t& out_frame) const {
    if (!root_ || total_frames_ == 0) {
        return false;
    }
    lv_indev_t* indev = lv_event_get_indev(e);
    if (!indev) {
        return false;
    }
    lv_point_t point;
    lv_indev_get_point(indev, &point);

    // The pointer is in screen coordinates; the waveform starts kMargin into
    // the page root. Taking the root's real coordinates rather than assuming
    // the content area's origin keeps this correct if the chrome ever moves.
    lv_area_t root_area;
    lv_obj_get_coords(root_, &root_area);
    int32_t x = point.x - (root_area.x1 + kMargin);
    if (x < 0) {
        x = 0;
    }
    if (x > kWaveW - 1) {
        x = kWaveW - 1;
    }

    // Inverse of the mapping place() draws with, so a handle lands under the
    // finger rather than near it.
    const uint32_t span = view_frames_ ? view_frames_ : total_frames_;
    const uint64_t frame =
        static_cast<uint64_t>(view_start_) + (static_cast<uint64_t>(x) * span) / kWaveW;
    out_frame = (frame > total_frames_) ? total_frames_ : static_cast<uint32_t>(frame);
    return true;
}

void UISampleEditPage::onHandleDrag(lv_event_t* e, lv_obj_t* target) {
    if (!has_sample_ || total_frames_ == 0) {
        return;
    }
    uint32_t frame = 0;
    if (!pointerFrame(e, frame)) {
        return;
    }

    // Which handle, and the range it may occupy. Ordering is enforced here
    // rather than left to clampMarkers() afterwards, because a clamp applied
    // after the fact would drag the OTHER marker along: pushing E past S makes
    // clampMarkers() move S, so the handle you are not touching walks across
    // the screen. Bounding the dragged one instead makes it stop dead against
    // its neighbour, which is what a handle should do.
    uint32_t lower = 0;
    uint32_t upper = total_frames_;
    uint32_t* value = nullptr;
    uint8_t param = focus_;

    // A loop needs to stay long enough that the backend keeps it enabled, but
    // only when the region can actually hold one - a region shorter than the
    // minimum must not become undraggable.
    const bool enforce_loop_min =
        (end_frame_ > start_frame_) && (end_frame_ - start_frame_) >= kMinLoopFrames;
    const uint32_t loop_min = enforce_loop_min ? kMinLoopFrames : 1;

    if (target == marker_s_) {
        value = &start_frame_;
        param = PARAM_START;
        upper = end_frame_ > 0 ? end_frame_ - 1 : 0;
    } else if (target == marker_e_) {
        value = &end_frame_;
        param = PARAM_END;
        lower = start_frame_ + 1;
    } else if (target == marker_ls_) {
        value = &loop_start_;
        param = PARAM_LOOP_START;
        lower = start_frame_;
        upper = (loop_end_ > loop_min) ? loop_end_ - loop_min : start_frame_;
    } else if (target == marker_le_) {
        value = &loop_end_;
        param = PARAM_LOOP_END;
        lower = loop_start_ + loop_min;
        upper = end_frame_;
    } else {
        return;
    }

    if (upper < lower) {
        upper = lower;  // a region too small to hold the separation asked for
    }
    if (frame < lower) {
        frame = lower;
    }
    if (frame > upper) {
        frame = upper;
    }
    if (*value == frame) {
        return;  // the finger moved, the marker did not: nothing to send
    }
    *value = frame;

    // Dragging a handle is also a statement about which parameter you are
    // working on, so the encoder and the zoom anchor follow it. Without this,
    // Zoom + after a drag would jump to whatever was last focused.
    if (focus_ != param) {
        focus_ = param;
        refreshFocusRing();
    }

    clampMarkers();
    params_dirty_ = true;

    // Coalesced rather than sent per event; see kEditSettleMs. Only armed when
    // idle, so a continuous drag sends on a fixed cadence instead of pushing
    // the deadline ahead of itself and going silent until release.
    if (edit_due_ms_ == 0) {
        edit_due_ms_ = (uint32_t)(esp_timer_get_time() / 1000) + kEditSettleMs;
    }
}

void UISampleEditPage::refreshFocusRing() {
    UINavigator::instance().refreshSoftkeys();
    // Focus decides whether the seam is on screen, and every focus change
    // comes through here - the encoder and a
    // handle drag all call it.
    updateWaveformMode();
    if (focus_ <= PARAM_LOOP_END)
        anchor_ = focus_;
    // The strip has to follow too. It was laid out only with the values, so
    // Param > onto a card past the visible four put the ring on a hidden
    // card and left the strip where it was until some value changed.
    if (layoutParamStrip())
        refreshParams();
    for (uint8_t i = 0; i < PARAM_COUNT; i++) {
        if (!cards_[i].card) {
            continue;
        }
        valueTileSetFocus(cards_[i], i == focus_);
    }
}

uint16_t UISampleEditPage::currentSampleId() const {
    return getCurrentSampleId();
}

bool UISampleEditPage::sampleAvailable() const {
    WaveX::Protocol::SampleMetadata m;
    return has_sample_ && currentSampleId() == editing_sample_id_ && editing_sample_id_ &&
           inter_mcu_get_sample_meta(editing_sample_id_, &m) &&
           WaveX::Protocol::SameBackendSession(backend_session_, m.backend_session) &&
           WaveX::Protocol::SameBackendSession(backend_session_, inter_mcu_sample_session().boot);
}

void UISampleEditPage::retireSample() {
    if (!has_sample_)
        return;
    has_sample_ = false;
    auditioning_ = false;
    edit_due_ms_ = edit_wait_until_ = seam_pending_ = 0;
    edit_send_rejected_ = false;
    marker_drag_mask_ = 0;
    seam_text_[0] = sample_name_[0] = 0;
    total_frames_ = view_frames_ = view_start_ = 0;
    start_frame_ = end_frame_ = loop_start_ = loop_end_ = 0;
    loop_enabled_ = false;
    panel_.clearSample();
    params_dirty_ = true;
    refreshStatus("Sample unavailable. Select a loaded sample again.");
    UINavigator::instance().refreshSoftkeys();
}

void UISampleEditPage::uiTimerCb(lv_timer_t* t) {
    auto* self = static_cast<UISampleEditPage*>(lv_timer_get_user_data(t));
    if (self) {
        self->serviceUi();
    }
}

// UI task. The only place this page touches LVGL after onEnter.
void UISampleEditPage::serviceUi() {
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (has_sample_ && !sampleAvailable())
        retireSample();

    if (seam_pending_) {
        WaveX::Protocol::SampleSeamStatus reply;
        if (inter_mcu_get_sample_seam_status(&reply) && reply.request_id == seam_pending_ &&
            reply.sample_id == currentSampleId()) {
            seam_pending_ = 0;
            seam_result_ = reply;
            inter_mcu_request_sample_meta(currentSampleId());
            const char* result =
                reply.error == WaveX::Protocol::SAMPLE_SEAM_NO_CROSSING ? "No shared zero crossing"
                : reply.error == WaveX::Protocol::SAMPLE_SEAM_STALE ? "Markers changed; try again"
                : reply.error                                       ? "Seam request unavailable"
                : reply.moved                                       ? "Snapped"
                                                                    : "Seam checked";
            const auto pct = [](int32_t value) {
                return WaveX::SampleLoop::Abs(value) * 1000 / 32768;
            };
            const int l = pct(reply.left), r = pct(reply.right);
            snprintf(seam_text_,
                     sizeof(seam_text_),
                     "%s | source seam jump L %d.%d%%  R %d.%d%%",
                     result,
                     l / 10,
                     l % 10,
                     r / 10,
                     r % 10);
            refreshStatus(seam_text_);
            UINavigator::instance().refreshSoftkeys();
        } else if (static_cast<int32_t>(now - seam_deadline_) >= 0) {
            seam_pending_ = 0;
            refreshStatus("Seam reply timed out; inspect markers before trying again");
            UINavigator::instance().refreshSoftkeys();
        }
    }
    if (has_sample_ && !edit_due_ms_ && marker_drag_mask_ == 0) {
        WaveX::Protocol::SampleMetadata m;
        if (inter_mcu_get_sample_meta(currentSampleId(), &m) && m.total_frames > 0) {
            const auto edit = WaveX::SampleLoop::Edit(m);
            const bool confirmed = std::memcmp(&edit, &sent_edit_, sizeof(edit)) == 0;
            if (!edit_wait_until_ || confirmed ||
                static_cast<int32_t>(now - edit_wait_until_) >= 0) {
                edit_wait_until_ = 0;
                if (m.start_frame != start_frame_ || m.end_frame != end_frame_ ||
                    m.loop_start != loop_start_ || m.loop_end != loop_end_ ||
                    (m.loop_enabled != 0) != loop_enabled_ || m.gain_db_x10 != gain_db_x10_ ||
                    m.fade_in_ms != fade_in_ms_ || m.fade_out_ms != fade_out_ms_ ||
                    m.loop_crossfade_ms != crossfade_ms_ || m.channel_mode != channel_mode_ ||
                    m.generation != generation_)
                    applyMeta(m);
            }
        }
    }
    if (params_dirty_) {
        params_dirty_ = false;
        refreshParams();
    }
    // A drag in progress owes the backend an edit.
    if (edit_due_ms_ != 0 && (int32_t)(now - edit_due_ms_) >= 0) {
        edit_due_ms_ = 0;
        sendEdit();
    }
    // Tell the panel where every view now is - a no-op when nothing moved -
    // then let it file, ask and draw. It coalesces a moving window itself;
    // this page only words the outcomes.
    syncWindows();
    switch (panel_.service(now)) {
        case EnvelopePanel::Event::Drawn:
            if (wave_status_shown_) {
                // The trace is back; the line about it not being is not.
                wave_status_shown_ = false;
                WaveX::Protocol::SampleMetadata m;
                if (inter_mcu_get_sample_meta(currentSampleId(), &m)) {
                    refreshStatus(seam_text_[0] ? seam_text_ : m.name);
                }
            }
            break;
        case EnvelopePanel::Event::Retrying:
            wave_status_shown_ = true;
            refreshStatus("Waveform request timed out - retrying");
            break;
        case EnvelopePanel::Event::SendFailed:
            wave_status_shown_ = true;
            refreshStatus("Waveform request refused by the link - retrying");
            break;
        case EnvelopePanel::Event::GaveUp:
            wave_status_shown_ = true;
            refreshStatus("Waveform unavailable - reopen the page to retry");
            break;
        case EnvelopePanel::Event::None:
            break;
    }
}

// UI task only. Hands the panel the current sample and the frames each view
// shows. Called every tick and from onEnter: every input is cheap on the
// panel's side (an unchanged window costs a compare), so this does not need
// to know which of zoom, marker, focus or loop state moved - which is exactly
// the bookkeeping the previous request_due_ms_ scattered across five methods.
void UISampleEditPage::syncWindows() {
    if (!panel_.attached()) {
        return;
    }
    const uint16_t sample_id = currentSampleId();
    if (!has_sample_ || sample_id == 0 || total_frames_ == 0) {
        if (panel_.hasSample()) {
            panel_.clearSample();
        }
        panel_sample_id_ = 0;
        return;
    }
    if (sample_id != panel_sample_id_ || generation_ != panel_generation_ ||
        total_frames_ != panel_total_frames_) {
        panel_sample_id_ = sample_id;
        panel_generation_ = generation_;
        panel_total_frames_ = total_frames_;
        panel_.setSample(sample_id, generation_, total_frames_, backend_session_);
    }

    const uint32_t span = view_frames_ ? view_frames_ : total_frames_;
    panel_.setWindow(kViewContinuous, view_start_, view_start_ + span);

    // Left: the audio that plays last before the wrap. Right: what it wraps
    // to. Each half is its own view at its own width, so each gets the cache
    // tier its 614 px deserve rather than a slice of the continuous view's.
    const bool splice = spliceActive();
    const uint32_t half = splice ? spliceHalfSpan() : 0;
    if (half) {
        panel_.setWindow(kViewSpliceLeft, loop_end_ - half, loop_end_);
        panel_.setWindow(kViewSpliceRight, loop_start_, loop_start_ + half);
    }
    panel_.enableView(kViewContinuous, !splice);
    panel_.enableView(kViewSpliceLeft, half != 0);
    panel_.enableView(kViewSpliceRight, half != 0);
}

bool UISampleEditPage::spliceActive() const {
    return has_sample_ && loop_enabled_ && seam_view_ && marker_drag_mask_ == 0;
}

uint32_t UISampleEditPage::spliceHalfSpan() const {
    if (total_frames_ == 0 || loop_end_ <= loop_start_) {
        return 0;
    }
    const uint32_t span = view_frames_ ? view_frames_ : total_frames_;
    uint32_t half = span / 2;

    // Both halves must cover the SAME number of frames, or the two waveforms
    // are at different scales and cannot be aligned by eye - which is the only
    // thing this view is for. So the span shrinks to whatever both sides can
    // supply rather than each side showing as much as it happens to have.
    half = std::min(half, loop_end_);
    half = std::min(half, total_frames_ - loop_start_);
    return half ? half : 1;
}

void UISampleEditPage::updateWaveformMode() {
    if (!waveform_ || !splice_left_ || !splice_right_) {
        return;
    }
    const bool splice = spliceActive();
    if (splice == splice_shown_) {
        return;  // called on every focus change; only act on a real switch
    }
    splice_shown_ = splice;

    const auto set_hidden = [](lv_obj_t* o, bool hidden) {
        if (!o) {
            return;
        }
        if (hidden) {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    };

    set_hidden(waveform_->root(), splice);
    set_hidden(splice_left_->root(), !splice);
    set_hidden(splice_right_->root(), !splice);
    set_hidden(splice_seam_, !splice);
    set_hidden(splice_label_, !splice);

    // The region handles (and their decorative lines, and the loop tint)
    // describe positions in the continuous view and mean nothing against a
    // seam, so they go with it rather than sitting over a view whose x axis
    // they do not share.
    for (lv_obj_t* handle: {marker_s_,
                            marker_e_,
                            marker_ls_,
                            marker_le_,
                            marker_s_line_,
                            marker_e_line_,
                            marker_ls_line_,
                            marker_le_line_,
                            loop_tint_}) {
        set_hidden(handle, splice);
    }
    // What the views show follows on the next tick: syncWindows() enables
    // the pair that just appeared, which the panel redraws from the cache at
    // once and requests through its settle - so flicking across the loop
    // params does not queue a request per step.
}

void UISampleEditPage::requestSeam(bool snap) {
    using namespace WaveX::Protocol;
    if (!sampleAvailable() || seam_pending_)
        return;
    if (edit_due_ms_) {
        edit_due_ms_ = 0;
        sendEdit();
    }
    if (edit_send_rejected_)
        return;
    SampleSeamRequest request;
    static uint32_t next = 0;
    if (!++next)
        ++next;
    request.request_id = next;
    request.generation = generation_;
    request.action = snap ? SAMPLE_SEAM_SNAP : SAMPLE_SEAM_CHECK;
    request.marker = focus_ <= PARAM_LOOP_END ? focus_ : SAMPLE_MARK_LOOP_END;
    request.expected = SampleEditMessage(currentSampleId(),
                                         loop_enabled_,
                                         gain_db_x10_,
                                         start_frame_,
                                         end_frame_,
                                         loop_start_,
                                         loop_end_,
                                         fade_in_ms_,
                                         fade_out_ms_);
    request.expected.loop_crossfade_ms = crossfade_ms_;
    request.expected.channel_mode = channel_mode_;
    request.expected.backend_session = backend_session_;
    if (inter_mcu_send_sample_seam_request(request) != ESP_OK) {
        refreshStatus("Seam request failed");
        return;
    }
    seam_pending_ = request.request_id;
    seam_deadline_ = static_cast<uint32_t>(esp_timer_get_time() / 1000) + 2000;
    refreshStatus("Checking native L/R seam...");
    UINavigator::instance().refreshSoftkeys();
}
size_t UISampleEditPage::consoleState(char* out, size_t size, size_t len) {
    if (len >= size)
        return len;
    const int n = snprintf(out + len,
                           size > len ? size - len : 0,
                           " editid=%u focus=%u xf=%u channelmode=%u wavegen=%u seampending=%lu "
                           "start=%lu end=%lu ls=%lu "
                           "le=%lu seamresult=%lu seamerror=%u seammoved=%u",
                           currentSampleId(),
                           focus_,
                           crossfade_ms_,
                           channel_mode_,
                           generation_,
                           (unsigned long)seam_pending_,
                           (unsigned long)start_frame_,
                           (unsigned long)end_frame_,
                           (unsigned long)loop_start_,
                           (unsigned long)loop_end_,
                           (unsigned long)seam_result_.request_id,
                           seam_result_.error,
                           seam_result_.moved);
    return n > 0 ? std::min(size - 1, len + static_cast<size_t>(n)) : len;
}
bool UISampleEditPage::consoleCommand(const char* args, char*, size_t) {
    if (std::strncmp(args, "FOCUS ", 6) != 0)
        return false;
    args += 6;
    unsigned value = 0;
    char tail;
    if (std::sscanf(args, "%u %c", &value, &tail) != 1 || value >= PARAM_COUNT)
        return false;
    focus_ = static_cast<uint8_t>(value);
    refreshFocusRing();
    return true;
}

void UISampleEditPage::refreshStatus(const char* text) {
    labelSet(status_label_, text);
}

std::shared_ptr<UIPage> createSampleEditPage() {
    return std::make_shared<UISampleEditPage>();
}

}  // namespace wavex_ui
