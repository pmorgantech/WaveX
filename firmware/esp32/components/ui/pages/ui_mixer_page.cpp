#include "ui/ui_mixer_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/mixer_solo.h"
#include "ui/scene_snapshots.h"
#include "ui/ui_navigator.h"
#include "ui_controls.h"

#include "audio/track_mix.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {
uint32_t nextId() {
    static uint32_t id = esp_random();
    if (!++id)
        ++id;
    return id;
}
void text(lv_obj_t* obj, const char* value) {
    if (std::strcmp(lv_label_get_text(obj), value))
        lv_label_set_text(obj, value);
}
void state(lv_obj_t* obj, lv_state_t flag, bool on) {
    if (lv_obj_has_state(obj, flag) == on)
        return;
    if (on)
        lv_obj_add_state(obj, flag);
    else
        lv_obj_remove_state(obj, flag);
}
void color(lv_obj_t* obj, lv_color_t value) {
    if (!lv_color_eq(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), value))
        lv_obj_set_style_bg_color(obj, value, LV_PART_MAIN);
}
void posX(lv_obj_t* obj, int32_t x) {
    if (lv_obj_get_x(obj) != x)
        lv_obj_set_x(obj, x);
}

// ---------------------------------------------------------------------------
// Layout: eight Track strips plus a narrower Master strip across the full
// content width, UI_PAGE_PAD insets and UI_GUTTER gaps between cards. Every
// strip shares one vertical rhythm (rail, name, [Voice], [pan], fader +
// meter, level, [Mute/Solo]) so the level readout and the row's bottom edge
// line up across the whole strip whether or not a card uses every row.
// ---------------------------------------------------------------------------
constexpr int kInset = 6;        // card interior padding, all sides
constexpr int kRailH = 6;        // colour rail height
constexpr int kNameGap = 6;      // rail -> name
constexpr int kVoiceGap = 20;    // name -> Voice line / fader (Master)
constexpr int kPanGap = 18;      // Voice -> pan row
constexpr int kPanH = 32;        // pan row (tap target) height
constexpr int kPanTrackY = 18;   // pan track's y within the pan row
constexpr int kPanTrackH = 6;    // pan track thickness
constexpr int kPanMarkerW = 4;   // pan marker width; also its side margin
constexpr int kPanMarkerH = 12;  // pan marker height
constexpr int kPanMarkerY = kPanTrackY - (kPanMarkerH - kPanTrackH) / 2;
constexpr int kRowGap = 6;         // generic row gap
constexpr int kFaderGap = 8;       // fader -> meter
constexpr int kFaderW = 48;        // Track fader width; >= the 44 px touch minimum
constexpr int kMasterFaderW = 72;  // Master's wider fader
constexpr int kLevelH = 26;        // level readout row
constexpr int kMsH = 52;           // Mute/Solo button height
constexpr int kMsGap = 6;          // gap between Mute and Solo, and above them
constexpr int kMasterW = 180;      // Master strip width

constexpr int kYName = kInset + kRailH + kNameGap;  // 18
constexpr int kYVoice = kYName + kVoiceGap;         // 38
constexpr int kYPan = kYVoice + kPanGap;            // 56
constexpr int kYFader = kYPan + kPanH + kRowGap;    // 94
constexpr int kYFaderMaster = kYName + kVoiceGap;   // 38: Master skips Voice/pan

constexpr int kCardH = UI_CONTENT_HEIGHT - UI_PAGE_PAD - UI_HINT_HEIGHT - UI_PADDING_MEDIUM;
constexpr int kYMs = kCardH - kInset - kMsH;                 // 529
constexpr int kYLevel = kYMs - kMsGap - kLevelH;             // 497
constexpr int kFaderBottom = kYLevel - kRowGap;              // 491
constexpr int kHFader = kFaderBottom - kYFader;              // 397
constexpr int kHFaderMaster = kFaderBottom - kYFaderMaster;  // 453

void styleFader(lv_obj_t* slider) {
    lv_obj_set_style_bg_color(slider, UI_COLOR_CARD_ALT, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, UI_COLOR_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, UI_COLOR_FG, LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 0, LV_PART_KNOB);
}
}  // namespace
uint8_t UIMixerPage::track(uint8_t index) const {
    return index == 8 ? MIX_MASTER_TRACK : static_cast<uint8_t>(first_ + index);
}
void UIMixerPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    hint_ = hintCreate(root_);

    const int total_w = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD;
    const int gaps = UI_GUTTER * (static_cast<int>(strips_.size()) - 1);
    track_w_ = static_cast<uint16_t>((total_w - gaps - kMasterW) / 8);
    constexpr int card_y = UI_PAGE_PAD;

    for (uint8_t i = 0; i < strips_.size(); ++i) {
        auto& strip = strips_[i];
        strip.owner = this;
        strip.index = i;
        const bool master = (i == 8);
        const int card_w = master ? kMasterW : track_w_;
        const int card_x = UI_PAGE_PAD + i * (track_w_ + UI_GUTTER);
        const int inner_w = card_w - 2 * kInset;

        strip.card = cardCreate(root_, card_x, card_y, card_w, kCardH);
        lv_obj_add_flag(strip.card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(strip.card, event, LV_EVENT_CLICKED, &strip);

        // The colour rail: accent on the selected strip, dimmer otherwise -
        // Master's is fixed to UI_COLOR_FG and never changes in render().
        strip.rail = lv_obj_create(strip.card);
        lv_obj_remove_style_all(strip.rail);
        lv_obj_set_pos(strip.rail, kInset, kInset);
        lv_obj_set_size(strip.rail, inner_w, kRailH);
        lv_obj_set_style_bg_opa(strip.rail, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(strip.rail, kRailH / 2, 0);
        lv_obj_set_style_bg_color(strip.rail, master ? UI_COLOR_FG : UI_COLOR_DIMMER, 0);

        strip.title = lv_label_create(strip.card);
        lv_obj_set_style_text_font(strip.title, UI_FONT_SMALL, 0);
        lv_obj_set_style_text_color(strip.title, UI_COLOR_FG, 0);
        lv_obj_set_pos(strip.title, kInset, kYName);
        lv_obj_set_width(strip.title, inner_w);
        lv_label_set_long_mode(strip.title, LV_LABEL_LONG_DOT);

        int fader_x, fader_y, fader_w, fader_h;
        if (master) {
            fader_w = kMasterFaderW;
            fader_x = kInset + (inner_w - fader_w) / 2;
            fader_y = kYFaderMaster;
            fader_h = kHFaderMaster;
        } else {
            strip.inst = lv_label_create(strip.card);
            lv_obj_set_style_text_font(strip.inst, UI_FONT_MICRO, 0);
            lv_obj_set_style_text_color(strip.inst, UI_COLOR_DIM, 0);
            lv_obj_set_pos(strip.inst, kInset, kYVoice);
            lv_obj_set_width(strip.inst, inner_w);
            lv_label_set_long_mode(strip.inst, LV_LABEL_LONG_DOT);

            // Pan row: L / value / R over a thin track with a marker that
            // follows the value. The row itself stays the tap target for
            // pan focus, exactly as the old pan button was.
            strip.pan = lv_button_create(strip.card);
            lv_obj_remove_style_all(strip.pan);
            lv_obj_set_pos(strip.pan, kInset, kYPan);
            lv_obj_set_size(strip.pan, inner_w, kPanH);
            lv_obj_remove_flag(strip.pan, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_bg_opa(strip.pan, LV_OPA_TRANSP, 0);
            lv_obj_set_style_bg_opa(strip.pan, LV_OPA_COVER, LV_STATE_CHECKED);
            lv_obj_set_style_bg_color(strip.pan, UI_COLOR_CARD_ALT, LV_STATE_CHECKED);
            lv_obj_set_style_radius(strip.pan, UI_RADIUS_CARD, 0);

            auto* pan_l = lv_label_create(strip.pan);
            lv_obj_set_style_text_font(pan_l, UI_FONT_MONO_MICRO, 0);
            lv_obj_set_style_text_color(pan_l, UI_COLOR_DIM, 0);
            lv_label_set_text(pan_l, "L");
            lv_obj_align(pan_l, LV_ALIGN_TOP_LEFT, 0, 0);

            auto* pan_r = lv_label_create(strip.pan);
            lv_obj_set_style_text_font(pan_r, UI_FONT_MONO_MICRO, 0);
            lv_obj_set_style_text_color(pan_r, UI_COLOR_DIM, 0);
            lv_label_set_text(pan_r, "R");
            lv_obj_align(pan_r, LV_ALIGN_TOP_RIGHT, 0, 0);

            strip.pan_label = lv_label_create(strip.pan);
            lv_obj_set_style_text_font(strip.pan_label, UI_FONT_MONO_MICRO, 0);
            lv_obj_set_style_text_color(strip.pan_label, UI_COLOR_FG, 0);
            lv_label_set_text(strip.pan_label, "Center");
            lv_obj_align(strip.pan_label, LV_ALIGN_TOP_MID, 0, 0);

            strip.pan_track = lv_obj_create(strip.pan);
            lv_obj_remove_style_all(strip.pan_track);
            lv_obj_set_pos(strip.pan_track, kPanMarkerW, kPanTrackY);
            lv_obj_set_size(strip.pan_track, inner_w - 2 * kPanMarkerW, kPanTrackH);
            lv_obj_set_style_bg_opa(strip.pan_track, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(strip.pan_track, UI_COLOR_LINE, 0);
            lv_obj_set_style_radius(strip.pan_track, kPanTrackH / 2, 0);

            strip.pan_marker = lv_obj_create(strip.pan);
            lv_obj_remove_style_all(strip.pan_marker);
            lv_obj_set_pos(strip.pan_marker, kPanMarkerW, kPanMarkerY);
            lv_obj_set_size(strip.pan_marker, kPanMarkerW, kPanMarkerH);
            lv_obj_set_style_bg_opa(strip.pan_marker, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(strip.pan_marker, UI_COLOR_DIMMER, 0);
            lv_obj_set_style_radius(strip.pan_marker, 1, 0);

            lv_obj_add_event_cb(strip.pan, event, LV_EVENT_CLICKED, &strip);

            const int pair_w = kFaderW + kFaderGap + UI_GUTTER;
            fader_w = kFaderW;
            fader_x = kInset + (inner_w - pair_w) / 2;
            fader_y = kYFader;
            fader_h = kHFader;
        }

        strip.slider = lv_slider_create(strip.card);
        lv_slider_set_range(strip.slider, 0, 6600);
        lv_obj_set_pos(strip.slider, fader_x, fader_y);
        lv_obj_set_size(strip.slider, fader_w, fader_h);
        styleFader(strip.slider);
        lv_obj_add_event_cb(strip.slider, event, LV_EVENT_PRESSED, &strip);
        lv_obj_add_event_cb(strip.slider, event, LV_EVENT_RELEASED, &strip);

        if (!master) {
            // Master has no per-strip meter: MixMetersMessage carries peaks
            // for the sixteen Tracks only (WAVEX_MIX_TRACKS), nothing for
            // MIX_MASTER_TRACK, and the header's output meters read a
            // separate wavex_meter_data_t this page does not subscribe to.
            strip.meter = lv_bar_create(strip.card);
            lv_obj_set_pos(strip.meter, fader_x + fader_w + kFaderGap, fader_y);
            lv_obj_set_size(strip.meter, UI_GUTTER, fader_h);
            lv_bar_set_range(strip.meter, 0, 255);
            lv_obj_set_style_bg_color(strip.meter, UI_COLOR_CARD_ALT, LV_PART_MAIN);
            lv_obj_set_style_bg_color(strip.meter, UI_COLOR_OK, LV_PART_INDICATOR);
        }

        strip.level = lv_label_create(strip.card);
        lv_obj_set_style_text_font(strip.level, UI_FONT_MONO_VALUE, 0);
        lv_obj_set_style_text_color(strip.level, UI_COLOR_FG, 0);
        lv_obj_set_size(strip.level, card_w, LV_SIZE_CONTENT);
        lv_obj_set_style_text_align(strip.level, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(strip.level, 0, kYLevel);

        if (!master) {
            const int col_w = (inner_w - kMsGap) / 2;
            auto makeMs = [&](int col_x, lv_color_t lit_bg) {
                auto* btn = lv_button_create(strip.card);
                lv_obj_remove_style_all(btn);
                lv_obj_set_pos(btn, col_x, kYMs);
                lv_obj_set_size(btn, col_w, kMsH);
                lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(btn, UI_COLOR_CARD_ALT, LV_PART_MAIN);
                lv_obj_set_style_bg_color(btn, lit_bg, LV_STATE_CHECKED);
                lv_obj_set_style_radius(btn, UI_RADIUS_CARD, 0);
                // Text colour lives on the button so its label inherits it -
                // the same pattern uiStyles() uses for softkey cards.
                lv_obj_set_style_text_color(btn, UI_COLOR_FG, LV_PART_MAIN);
                lv_obj_set_style_text_color(btn, UI_COLOR_ACCENT_FG, LV_STATE_CHECKED);
                lv_obj_set_style_text_font(btn, UI_FONT_TITLE, 0);
                return btn;
            };
            strip.mute = makeMs(kInset, UI_COLOR_ERR);
            auto* mute_label = lv_label_create(strip.mute);
            lv_label_set_text(mute_label, "M");
            lv_obj_center(mute_label);
            lv_obj_add_event_cb(strip.mute, event, LV_EVENT_CLICKED, &strip);

            strip.solo = makeMs(kInset + col_w + kMsGap, UI_COLOR_WARN);
            auto* solo_label = lv_label_create(strip.solo);
            lv_label_set_text(solo_label, "S");
            lv_obj_center(solo_label);
            lv_obj_add_event_cb(strip.solo, event, LV_EVENT_CLICKED, &strip);
        }
    }
    first_ = getCurrentTrack() < 8 ? 0 : 8;
    selected_ = getCurrentTrack() - first_;
    pan_focus_ = false;
    scenes_view_ = false;
    buildScenesPanel();
    alive_ = inter_mcu_backend_link_alive();
    solo_sync_ = true;
    meter_sub_at_ = lv_tick_get() - 1000;
    reset();
    // One 0xFF request covers all sixteen Tracks; the backend pushes every
    // binding change from then on (docs/features noted in inter_mcu.h), so a
    // single call here is enough to keep the cheap local reads in render()
    // current - no per-tick binding traffic.
    inter_mcu_request_track_binding(0xFF);
    scenes_.reset(alive_, lv_tick_get());
    timer_ = lv_timer_create(tick, 50, this);
    service();
}
void UIMixerPage::onExit() {
    inter_mcu_send_mix_op(MIX_OP_UNSUB_METERS, 0, 0);
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    if (root_)
        lv_obj_delete(root_);
    root_ = hint_ = scenes_panel_ = nullptr;
    scene_buttons_ = {};
    strips_ = {};
    pending_ = false;
}
void UIMixerPage::buildScenesPanel() {
    constexpr int kCols = 4, kBtnW = 232, kBtnH = 110, kGap = 12, kPad = 20, kTitleH = 40;
    constexpr int w = kCols * kBtnW + (kCols - 1) * kGap + 2 * kPad;
    constexpr int h = kTitleH + 2 * kBtnH + kGap + 2 * kPad;
    scenes_panel_ = cardCreate(root_, (UI_CONTENT_WIDTH - w) / 2, (kCardH - h) / 2, w, h);
    lv_obj_add_flag(scenes_panel_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t* title = lv_label_create(scenes_panel_);
    lv_obj_set_style_text_font(title, UI_FONT_TITLE, 0);
    lv_obj_set_style_text_color(title, UI_COLOR_FG, 0);
    lv_label_set_text(title, "SCENES");
    lv_obj_set_pos(title, kPad, kPad - 4);
    for (uint8_t i = 0; i < scene_buttons_.size(); ++i) {
        auto& scene = scene_buttons_[i];
        scene.owner = this;
        scene.slot = i;
        scene.button = lv_button_create(scenes_panel_);
        lv_obj_remove_style_all(scene.button);
        lv_obj_set_pos(scene.button,
                       kPad + (i % kCols) * (kBtnW + kGap),
                       kPad + kTitleH + (i / kCols) * (kBtnH + kGap));
        lv_obj_set_size(scene.button, kBtnW, kBtnH);
        lv_obj_set_style_bg_opa(scene.button, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(scene.button, UI_COLOR_CARD_ALT, LV_PART_MAIN);
        lv_obj_set_style_bg_color(scene.button, UI_COLOR_ACCENT, LV_STATE_CHECKED);
        lv_obj_set_style_radius(scene.button, 8, 0);
        scene.label = lv_label_create(scene.button);
        lv_obj_set_style_text_font(scene.label, UI_FONT_BODY, 0);
        lv_obj_set_style_text_color(scene.label, UI_COLOR_FG, 0);
        lv_obj_set_style_text_color(scene.label, UI_COLOR_ACCENT_FG, LV_STATE_CHECKED);
        lv_label_set_text(scene.label, "");
        lv_obj_center(scene.label);
        lv_obj_add_event_cb(
            scene.button,
            [](lv_event_t* e) {
                auto& slot = *static_cast<SceneButton*>(lv_event_get_user_data(e));
                slot.owner->scenes_.select(slot.slot);
                slot.owner->render();
                UINavigator::instance().refreshSoftkeys();
            },
            LV_EVENT_CLICKED,
            &scene);
    }
}
void UIMixerPage::showScenes(bool on) {
    scenes_view_ = on;
    scenes_.select(scenes_.slot());  // leaving or entering disarms a pending replace / clear
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIMixerPage::walk(int delta) {
    const int count = static_cast<int>(strips_.size());
    select(static_cast<uint8_t>((selected_ + delta + count) % count));
}
void UIMixerPage::reset() {
    for (uint8_t i = 0; i < strips_.size(); ++i)
        strips_[i].model.Reset(track(i));
    pending_ = false;
    poll_ = 0;
    sent_at_ = lv_tick_get() - 100;
    soft_state_ = UINT32_MAX;
}
void UIMixerPage::read() {
    if (!alive_)
        return;
    MixStateRequest request{nextId(), track(poll_)};
    sent_at_ = lv_tick_get();
    if (inter_mcu_request_mix_state(request) == ESP_OK) {
        strips_[poll_].model.Expect(request.request_id);
        pending_ = true;
    }
}
void UIMixerPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    if (alive_ != alive) {
        alive_ = alive;
        solo_sync_ = true;
        meter_sub_at_ = lv_tick_get() - 1000;
        reset();
    }
    if (alive_ && solo_sync_) {
        ProjectOpMessage request;
        request.request_id = nextId();
        // Read retained Project completion before reusing UI Solo selection.
        // Page entry never replays a stale mask over a just-restored Project.
        if (inter_mcu_send_project_op(request) == ESP_OK)
            solo_sync_ = false;
    }
    scenes_.service(alive_, lv_tick_get());
    if (alive_ && lv_tick_elaps(meter_sub_at_) >= 1000 &&
        inter_mcu_send_mix_op(MIX_OP_SUB_METERS, 0, 0) == ESP_OK)
        meter_sub_at_ = lv_tick_get();
    MixStateMessage reply;
    if (pending_ && inter_mcu_get_mix_state(&reply) && strips_[poll_].model.Accept(reply)) {
        strips_[poll_].accepted_at = lv_tick_get();
        pending_ = false;
        poll_ = static_cast<uint8_t>((poll_ + 1) % strips_.size());
    }
    for (uint8_t i = 0; i < strips_.size(); ++i) {
        auto& strip = strips_[i];
        if (strip.model.Valid() && lv_tick_elaps(strip.accepted_at) > 2000) {
            strip.model.Reset(track(i));
            if (pending_ && poll_ == i)
                pending_ = false;
        }
    }
    if (pending_ && lv_tick_elaps(sent_at_) > 500) {
        strips_[poll_].model.Block();
        pending_ = false;
        poll_ = static_cast<uint8_t>((poll_ + 1) % strips_.size());
    }
    if (!pending_ && lv_tick_elaps(sent_at_) >= 50)
        read();
    render();
}
void UIMixerPage::select(uint8_t index) {
    if (index >= strips_.size())
        return;
    selected_ = index;
    if (index != 8)
        setCurrentTrack(track(index));
    else
        pan_focus_ = false;
    render();
}
void UIMixerPage::onTrackChanged() {
    if (!root_)
        return;
    const uint8_t first = getCurrentTrack() < 8 ? 0 : 8;
    if (first != first_) {
        first_ = first;
        reset();
        UINavigator::instance().refreshSoftkeys();
    }
    select(getCurrentTrack() - first_);
}
bool UIMixerPage::set(uint8_t index, uint8_t op, uint16_t value) {
    if (!alive_ || index >= strips_.size() || !strips_[index].model.Ready())
        return false;
    if (inter_mcu_send_mix_op(op, track(index), value) != ESP_OK)
        return false;
    strips_[index].model.Block();
    // Prioritize readback of this edit; old replies cannot unlock its controls.
    pending_ = false;
    poll_ = index;
    read();
    render();
    return true;
}
bool UIMixerPage::solo(uint8_t index) {
    if (!alive_ || index >= 8)
        return false;
    const auto next = mixerSolo.Contains(track(index)) ? uint8_t{0xff} : track(index);
    if (inter_mcu_send_mix_op(MIX_OP_SET_SOLO_MASK, 0, MixerSolo::Mask(next)) != ESP_OK)
        return false;
    mixerSolo.Select(next);
    render();
    return true;
}
void UIMixerPage::clearSolos() {
    if (!alive_ || !mixerSolo.Active())
        return;
    if (inter_mcu_send_mix_op(MIX_OP_SET_SOLO_MASK, 0, MixerSolo::Mask(0xff)) != ESP_OK)
        return;
    mixerSolo.Select(0xff);
    render();
}
void UIMixerPage::adjust(int delta) {
    const auto& model = strips_[selected_].model;
    if (!model.Ready())
        return;
    const auto& value = model.State();
    if (pan_focus_ && selected_ != 8) {
        const int pan = static_cast<int>(std::lround(WaveX::Mix::WireToPan(value.pan) * 100));
        const int next = std::clamp(pan + delta, -100, 100);
        set(selected_,
            MIX_OP_SET_PAN,
            next == 0 ? 32768 : WaveX::Mix::PanToWire(static_cast<float>(next) / 100));
    } else {
        set(selected_,
            selected_ == 8 ? MIX_OP_SET_MASTER : MIX_OP_SET_GAIN,
            static_cast<uint16_t>(std::clamp(static_cast<int>(value.gain) + delta * 50, 0, 6600)));
    }
}
void UIMixerPage::page() {
    first_ = first_ ? 0 : 8;
    reset();
    select(selected_);
    service();
}
void UIMixerPage::event(lv_event_t* e) {
    auto& strip = *static_cast<Strip*>(lv_event_get_user_data(e));
    auto& page = *strip.owner;
    auto* obj = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    auto code = lv_event_get_code(e);
    // Do not redraw the slider before reading the user's release value.
    if (obj == strip.slider && code == LV_EVENT_RELEASED) {
        page.set(strip.index,
                 strip.index == 8 ? MIX_OP_SET_MASTER : MIX_OP_SET_GAIN,
                 static_cast<uint16_t>(lv_slider_get_value(obj)));
        page.render();
        return;
    }
    if (obj == strip.pan)
        page.pan_focus_ = true;
    else if (obj == strip.slider)
        page.pan_focus_ = false;
    page.select(strip.index);
    if (obj == strip.pan && strip.index != 8) {
        // Touch reaches pan where the encoder does: a tap on the bar sets the pan under the
        // finger, to 5 % and snapping to centre.
        if (auto* indev = lv_indev_active()) {
            lv_point_t point;
            lv_indev_get_point(indev, &point);
            lv_area_t box;
            lv_obj_get_coords(obj, &box);
            if (const int width = lv_area_get_width(&box); width > 0) {
                const int raw = (point.x - box.x1) * 200 / width - 100;
                const int pan = std::clamp((raw + (raw < 0 ? -2 : 2)) / 5 * 5, -100, 100);
                page.set(strip.index,
                         MIX_OP_SET_PAN,
                         pan == 0 ? 32768 : WaveX::Mix::PanToWire(static_cast<float>(pan) / 100));
            }
        }
    }
    if (obj == strip.mute && strip.model.Ready())
        page.set(strip.index, MIX_OP_SET_MUTE, !strip.model.State().mute);
    else if (obj == strip.solo)
        page.solo(strip.index);
}
void UIMixerPage::render() {
    if (!root_)
        return;
    char value[48];
    MixMetersMessage meters;
    const bool have_meters = alive_ && inter_mcu_get_mix_meters(&meters);
    for (uint8_t i = 0; i < strips_.size(); ++i) {
        auto& strip = strips_[i];
        const auto& model = strip.model;
        const auto& mix = model.State();
        const bool master = (i == 8);
        const bool selected = (i == selected_);

        if (master)
            std::snprintf(value, sizeof(value), "Master");
        else
            std::snprintf(value, sizeof(value), "Track %u", track(i) + 1);
        text(strip.title, value);

        if (!master) {
            TrackBindingMessage binding;
            const bool known = inter_mcu_get_track_binding(track(i), &binding);
            text(strip.inst, (known && binding.name[0]) ? binding.name : "Empty");
            color(strip.rail, selected ? UI_COLOR_ACCENT : UI_COLOR_DIMMER);
        }
        cardSetFocus(strip.card, selected);

        const bool valid = alive_ && model.Valid(), ready = alive_ && model.Ready();
        if (!valid)
            std::snprintf(value, sizeof(value), "--");
        else if (!mix.gain)
            std::snprintf(value, sizeof(value), "-inf dB");
        else
            std::snprintf(value,
                          sizeof(value),
                          "%.1f dB",
                          static_cast<double>(WaveX::Mix::WireToGainDb(mix.gain)));
        text(strip.level, value);
        if (!lv_slider_is_dragged(strip.slider) && lv_slider_get_value(strip.slider) != mix.gain)
            lv_slider_set_value(strip.slider, mix.gain, LV_ANIM_OFF);
        state(strip.slider, LV_STATE_DISABLED, !ready);

        if (master)
            continue;

        const int peak = have_meters ? meters.peak[track(i)] : 0;
        if (lv_bar_get_value(strip.meter) != peak)
            lv_bar_set_value(strip.meter, peak, LV_ANIM_OFF);

        int pan = 0;
        if (!valid)
            std::snprintf(value, sizeof(value), "--");
        else {
            pan = std::clamp(
                static_cast<int>(std::lround(WaveX::Mix::WireToPan(mix.pan) * 100)), -100, 100);
            if (!pan)
                std::snprintf(value, sizeof(value), "Center");
            else
                std::snprintf(value, sizeof(value), "%s %d", pan < 0 ? "L" : "R", std::abs(pan));
        }
        text(strip.pan_label, value);
        const int inner_w = track_w_ - 2 * kInset;
        const int span = inner_w - 3 * kPanMarkerW;
        const float frac = static_cast<float>(pan + 100) / 200.0f;
        posX(strip.pan_marker,
             kPanMarkerW + static_cast<int32_t>(std::lround(frac * static_cast<float>(span))));
        color(strip.pan_marker, selected ? UI_COLOR_ACCENT : UI_COLOR_DIMMER);
        state(strip.pan, LV_STATE_CHECKED, selected && pan_focus_);
        state(strip.pan, LV_STATE_DISABLED, !ready);
        state(strip.mute, LV_STATE_CHECKED, valid && mix.mute);
        state(strip.mute, LV_STATE_DISABLED, !ready);
        state(strip.solo, LV_STATE_CHECKED, mixerSolo.Contains(track(i)));
        state(strip.solo, LV_STATE_DISABLED, !alive_);
    }
    // The hint line carries the Scene chooser: the slot showing and what the last Scene
    // operation said (Store / Recall / Clear are on the Shift row).
    const uint32_t now = lv_tick_get();
    char scene[40], line[200];
    scenes_.describe(scene, sizeof(scene), now);
    const char* base = scenes_view_ ? "Turn an encoder or tap to choose a Scene; push recalls it"
                       : pan_focus_
                           ? "Pan: turn the right encoder, tap the bar; push returns to level"
                           : "Left encoder chooses the strip, right sets level (push: pan), or "
                             "drag the fader";
    if (scenes_.message()[0])
        std::snprintf(line, sizeof(line), "%s   |   %s", scene, scenes_.message());
    else if (scenes_.confirmed(now) && scenes_.status().busy)
        std::snprintf(line,
                      sizeof(line),
                      "%s   |   Scene %u queued: waiting for the next bar; Stop cancels.",
                      scene,
                      scenes_.status().queued_scene + 1u);
    else
        std::snprintf(line, sizeof(line), "%s   |   %s", scene, base);
    text(hint_, !alive_ ? "Audio engine disconnected" : line);
    if (scenes_panel_) {
        if (lv_obj_has_flag(scenes_panel_, LV_OBJ_FLAG_HIDDEN) == scenes_view_) {
            if (scenes_view_)
                lv_obj_remove_flag(scenes_panel_, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(scenes_panel_, LV_OBJ_FLAG_HIDDEN);
        }
        const auto& status = scenes_.status();
        for (const auto& scene: scene_buttons_) {
            char name[48];
            if (!scenes_.confirmed(now))
                std::snprintf(name, sizeof(name), "%u", scene.slot + 1u);
            else if (status.used_mask & (1u << scene.slot))
                std::snprintf(
                    name, sizeof(name), "%u  %.23s", scene.slot + 1u, status.names[scene.slot]);
            else
                std::snprintf(name, sizeof(name), "%u  (empty)", scene.slot + 1u);
            text(scene.label, name);
            state(scene.button, LV_STATE_CHECKED, scene.slot == scenes_.slot());
        }
    }
    uint32_t soft = selected_ | (static_cast<uint32_t>(first_) << 4) | (pan_focus_ ? 256u : 0u) |
                    (alive_ ? 512u : 0u) | (strips_[selected_].model.Ready() ? 1024u : 0u) |
                    (mixerSolo.Active() ? 2048u : 0u) | (scenes_.ready(now) ? 4096u : 0u) |
                    (scenes_.used() ? 8192u : 0u) | (scenes_.pending() ? 16384u : 0u) |
                    (static_cast<uint32_t>(scenes_.slot()) << 16) | (scenes_view_ ? 1u << 20 : 0u) |
                    (static_cast<uint32_t>(scenes_.armed()) << 21);
    if (soft_state_ != soft) {
        soft_state_ = soft;
        UINavigator::instance().refreshSoftkeys();
    }
}
// Mixer: view (0) Tracks 1-8/9-16, Tracks (1), Clear solos (2), Scenes (3), Master (5). The
// left encoder chooses the strip (Tracks, then Master), the right one changes the focused level
// or pan, and a push flips between them, so there are no Level/Pan -/+ keys. Scenes is a view:
// Mixer (0) returns, Recall (1), Store (5); Clear... is rare and sits on its Shift row. A
// replace or clear asks for a second press as a prompt: Cancel (0), Confirm (5).
std::array<Softkey, NUM_SOFTKEYS> UIMixerPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    if (scenes_view_) {
        const uint32_t now = lv_tick_get();
        const bool ready = scenes_.ready(now);
        const uint8_t armed = scenes_.armed();
        if (armed == WaveX::Protocol::SCENE_STORE || armed == WaveX::Protocol::SCENE_CLEAR) {
            keys[0] = {"Cancel", [this] { showScenes(true); }};
            const bool clear = armed == WaveX::Protocol::SCENE_CLEAR;
            keys[5] = {clear ? "Confirm clear" : "Confirm store",
                       [this, clear] { sceneOp(clear ? 2 : 0); },
                       ready,
                       "Waiting for Scene status",
                       false,
                       clear ? SoftkeyRole::Destructive : SoftkeyRole::Primary};
            return keys;
        }
        keys[0] = {"Mixer", [this] { showScenes(false); }};
        keys[1] = {"Recall",
                   [this] { sceneOp(1); },
                   ready && scenes_.used(),
                   "Select an occupied Scene; wait for any queued recall"};
        keys[5] = {"Store",
                   [this] { sceneOp(0); },
                   ready,
                   "Waiting for Scene status",
                   false,
                   SoftkeyRole::Primary};
        return keys;
    }
    // Slot 0 names the half of the Tracks a press will show.
    keys[0] = {first_ ? "Tracks 1-8" : "Tracks 9-16", [this] { page(); }};
    keys[1] = {"Tracks", [] {
                   UINavigator::instance().openModeTab(UiMode::Sequence, modetab::kSequenceTracks);
               }};
    keys[2] = {
        "Clear solos", [this] { clearSolos(); }, alive_ && mixerSolo.Active(), "No solo active"};
    keys[3] = {"Scenes", [this] { showScenes(true); }};
    keys[5] = {"Master", [this] { select(8); }, true, "", false, SoftkeyRole::Primary};
    return keys;
}
// Scenes are Mixer snapshots (decision 20). Clear is destructive, so it is the one Shift key,
// and only in the Scenes view; it arms a prompt on the normal row.
std::array<Softkey, NUM_SOFTKEYS> UIMixerPage::getShiftedSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    if (!scenes_view_ || scenes_.armed() != WaveX::Protocol::SCENE_GET)
        return keys;
    keys[4] = {"Clear...",
               [this] { sceneOp(2); },
               scenes_.ready(lv_tick_get()) && scenes_.used(),
               "Select an occupied Scene"};
    keys[4].role = SoftkeyRole::Destructive;
    return keys;
}
void UIMixerPage::sceneOp(int which) {
    const uint32_t now = lv_tick_get();
    if (which == 0)
        scenes_.store(now);
    else if (which == 1)
        scenes_.recall(now);
    else
        scenes_.clear(now);
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIMixerPage::stepScene(int delta) {
    scenes_.step(delta);
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIMixerPage::onInput(const InputEvent& event) {
    // Strips view: NAV_A chooses the strip, NAV_B changes its level (or pan after a push),
    // a push flips level and pan. Scenes view: either encoder chooses the slot, a push recalls.
    const bool left_right =
        event.type == InputType::EncoderRight || event.type == InputType::EncoderLeft;
    if (scenes_view_) {
        if (left_right || event.isNavBTurn())
            stepScene(event.steps() > 0 ? 1 : -1);
        else if (event.isPush() && scenes_.ready(lv_tick_get()) && scenes_.used())
            sceneOp(1);
    } else if (left_right) {
        walk(event.steps() > 0 ? 1 : -1);
    } else if (event.isNavBTurn()) {
        adjust(event.steps());
    } else if (event.isPush()) {
        pan_focus_ = selected_ != 8 && !pan_focus_;
        render();
    }
}
size_t UIMixerPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    const auto& model = strips_[selected_].model;
    len = AppendKvInt(out, cap, len, "mixtrack", selected_ == 8 ? 0 : track(selected_) + 1);
    len = AppendKvInt(out, cap, len, "mixready", alive_ && model.Ready());
    len = AppendKvInt(out, cap, len, "mixgain", model.State().gain);
    len = AppendKvInt(out, cap, len, "mixpan", model.State().pan);
    len = AppendKvInt(out, cap, len, "mixmute", model.State().mute);
    const uint32_t now = lv_tick_get();
    const auto& scene = scenes_.status();
    len = AppendKvInt(out, cap, len, "mixscenes", scenes_view_);
    len = AppendKvInt(out, cap, len, "scene", scenes_.slot() + 1);
    len = AppendKvInt(out, cap, len, "sceneready", scenes_.ready(now));
    len = AppendKvInt(out, cap, len, "scenevalid", scenes_.confirmed(now));
    len = AppendKvInt(out, cap, len, "scenebusy", scene.busy);
    len = AppendKvInt(out, cap, len, "sceneused", scene.used_mask);
    len = AppendKvInt(out, cap, len, "sceneactive", scene.active_scene);
    len = AppendKvInt(out, cap, len, "scenequeued", scene.queued_scene);
    len = AppendKvInt(out, cap, len, "scenecompleted", scene.completed_request_id);
    len = AppendKvInt(out, cap, len, "sceneerror", scene.error);
    return AppendKvInt(out, cap, len, "mixsolo", mixerSolo.Active() ? mixerSolo.Track() + 1 : 0);
}
bool UIMixerPage::consoleCommand(const char* args, char* reply, size_t cap) {
    char field[12], extra;
    int value;
    // SCENES / MIXER switch the view; SCENE <1-8> chooses the slot; SCENESTORE / SCENERECALL /
    // SCENECLEAR act on it (a replace or clear is two presses, as on the panel).
    if (args && (!std::strcmp(args, "SCENES") || !std::strcmp(args, "MIXER"))) {
        showScenes(!std::strcmp(args, "SCENES"));
        std::snprintf(reply, cap, "ok");
        return true;
    }
    if (args && std::sscanf(args, "SCENE %d %c", &value, &extra) == 1 && value >= 1 &&
        value <= SceneSnapshots::kSlots) {
        scenes_.select(value - 1);
        render();
        std::snprintf(reply, cap, "ok");
        return true;
    }
    if (args && (!std::strcmp(args, "SCENESTORE") || !std::strcmp(args, "SCENERECALL") ||
                 !std::strcmp(args, "SCENECLEAR"))) {
        sceneOp(!std::strcmp(args, "SCENESTORE") ? 0 : !std::strcmp(args, "SCENERECALL") ? 1 : 2);
        std::snprintf(reply, cap, "ok");
        return true;
    }
    if (!args || std::sscanf(args, "%11s %d %c", field, &value, &extra) != 2)
        return false;
    bool ok = false;
    if (!std::strcmp(field, "SELECT") && value >= 0 && value <= 16) {
        if (value == 0)
            select(8);
        else {
            setCurrentTrack(static_cast<uint8_t>(value - 1));
            onTrackChanged();
        }
        ok = true;
    } else if (!std::strcmp(field, "LEVEL") && value >= 0 && value <= 6600)
        ok = set(selected_,
                 selected_ == 8 ? MIX_OP_SET_MASTER : MIX_OP_SET_GAIN,
                 static_cast<uint16_t>(value));
    else if (!std::strcmp(field, "PAN") && selected_ != 8 && value >= 0 && value <= 65535)
        ok = set(selected_, MIX_OP_SET_PAN, static_cast<uint16_t>(value));
    else if (!std::strcmp(field, "MUTE") && selected_ != 8 && value >= 0 && value <= 1)
        ok = set(selected_, MIX_OP_SET_MUTE, static_cast<uint16_t>(value));
    else if (!std::strcmp(field, "SOLO") && selected_ != 8 && value == 1)
        ok = solo(selected_);
    if (ok)
        std::snprintf(reply, cap, "ok");
    return ok;
}
void UIMixerPage::tick(lv_timer_t* timer) {
    static_cast<UIMixerPage*>(lv_timer_get_user_data(timer))->service();
}
std::shared_ptr<UIPage> createMixerPage() {
    return std::make_shared<UIMixerPage>();
}
}  // namespace wavex_ui
