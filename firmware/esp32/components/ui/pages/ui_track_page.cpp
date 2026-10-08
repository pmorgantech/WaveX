#include "ui/ui_track_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/ui_allocation_page.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_project_files_page.h"

#include "audio/track_mix.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace wavex_ui {
// Only the browser's factory is used here; its full page header
// (ui/ui_sample_browser.h) pulls in FreeRTOS types that are not buildable on
// the widget-test host (see tests/widget/track_page_test.cpp), and nothing
// else from it is needed.
std::shared_ptr<UIPage> createInstrumentBrowserPage();
using namespace WaveX::Protocol;
namespace {
// WaveX UI v2 project.html mock: a fixed 200px detail row below the 4x4
// track grid; the grid gets whatever is left of the 637px content area
// after the page pad, the wide gutter and the one hint line.
constexpr int kDetailRowHeight = 200;
constexpr int kCellNumberW = 40;
constexpr int kCellChipW = 30;
constexpr int kCellChipH = 24;
constexpr int kCellMeterW = 6;
// Detail row column widths follow the mock's 1.1fr/1fr/1fr/0.8fr ratio
// (tenths: 11/10/10/8); the remainder is absorbed by the MUTE column.
constexpr int kRowRatioMidi = 11;
constexpr int kRowRatioLevel = 10;
constexpr int kRowRatioPan = 10;
constexpr int kRowRatioSum = 39;
uint32_t nextId() {
    static uint32_t id = esp_random();
    if (++id == 0)
        ++id;
    return id;
}
}  // namespace
void UITrackPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    const int grid_x = UI_PAGE_PAD;
    const int grid_y = UI_PAGE_PAD;
    const int grid_w = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD;
    const int grid_h = UI_CONTENT_HEIGHT - UI_PAGE_PAD - UI_GUTTER_WIDE - kDetailRowHeight -
                       UI_GUTTER - UI_HINT_HEIGHT;
    const int cell_w = (grid_w - 3 * UI_GUTTER) / 4;
    const int cell_h = (grid_h - 3 * UI_GUTTER) / 4;

    for (uint8_t i = 0; i < cells_.size(); ++i) {
        auto& c = cells_[i];
        c.owner = this;
        c.index = i;
        const int col = i % 4, row = i / 4;
        c.card = cardCreate(root_,
                            grid_x + col * (cell_w + UI_GUTTER),
                            grid_y + row * (cell_h + UI_GUTTER),
                            cell_w,
                            cell_h);
        lv_obj_add_flag(c.card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c.card, choose, LV_EVENT_CLICKED, &c);

        c.number = lv_label_create(c.card);
        lv_obj_set_style_text_font(c.number, UI_FONT_MONO_VALUE, 0);
        lv_obj_set_style_text_color(c.number, UI_COLOR_DIM, 0);
        lv_obj_set_width(c.number, kCellNumberW);
        lv_label_set_text(c.number, "");
        lv_obj_align(c.number, LV_ALIGN_LEFT_MID, UI_PADDING_MEDIUM, 0);

        c.meter = lv_bar_create(c.card);
        lv_bar_set_range(c.meter, 0, 255);
        lv_obj_set_size(c.meter, kCellMeterW, cell_h - 2 * UI_PADDING_MEDIUM);
        lv_obj_align(c.meter, LV_ALIGN_RIGHT_MID, -UI_PADDING_MEDIUM, 0);
        lv_obj_set_style_bg_color(c.meter, UI_COLOR_BG, LV_PART_MAIN);
        lv_obj_set_style_bg_color(c.meter, UI_COLOR_METER, LV_PART_INDICATOR);
        lv_obj_set_style_radius(c.meter, kCellMeterW / 2, LV_PART_MAIN);
        lv_obj_set_style_radius(c.meter, kCellMeterW / 2, LV_PART_INDICATOR);
        lv_obj_remove_flag(c.meter, LV_OBJ_FLAG_CLICKABLE);

        c.mute_chip = lv_label_create(c.card);
        lv_obj_remove_style_all(c.mute_chip);
        lv_obj_set_size(c.mute_chip, kCellChipW, kCellChipH);
        lv_obj_set_style_radius(c.mute_chip, UI_RADIUS_BADGE, 0);
        lv_obj_set_style_text_font(c.mute_chip, UI_FONT_MONO_MICRO, 0);
        lv_obj_set_style_text_align(c.mute_chip, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_bg_opa(c.mute_chip, LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(c.mute_chip, UI_COLOR_LINE, 0);
        lv_label_set_text(c.mute_chip, "M");
        lv_obj_align(
            c.mute_chip, LV_ALIGN_RIGHT_MID, -(UI_PADDING_MEDIUM + UI_GUTTER + kCellMeterW), 0);
        lv_obj_remove_flag(c.mute_chip, LV_OBJ_FLAG_CLICKABLE);

        const int name_x = UI_PADDING_MEDIUM + kCellNumberW + UI_GUTTER;
        const int name_w =
            cell_w - name_x - UI_GUTTER - kCellChipW - UI_GUTTER - kCellMeterW - UI_PADDING_MEDIUM;
        c.inst = lv_label_create(c.card);
        lv_obj_set_style_text_font(c.inst, UI_FONT_SMALL, 0);
        lv_obj_set_style_text_color(c.inst, UI_COLOR_DIMMER, 0);
        lv_label_set_long_mode(c.inst, LV_LABEL_LONG_DOT);
        lv_obj_set_width(c.inst, name_w);
        lv_obj_set_pos(c.inst, name_x, UI_PADDING_MEDIUM);
        lv_label_set_text(c.inst, "");

        c.info = lv_label_create(c.card);
        lv_obj_set_style_text_font(c.info, UI_FONT_MONO_MICRO, 0);
        lv_obj_set_style_text_color(c.info, UI_COLOR_DIM, 0);
        lv_obj_set_width(c.info, name_w);
        lv_obj_set_pos(c.info, name_x, UI_PADDING_MEDIUM + 24);
        lv_label_set_text(c.info, "");
    }

    const int row_y = grid_y + grid_h + UI_GUTTER_WIDE;
    const int row_unit = (grid_w - 3 * UI_GUTTER_WIDE) / kRowRatioSum;
    const int midi_w = row_unit * kRowRatioMidi;
    const int level_w = row_unit * kRowRatioLevel;
    const int pan_w = row_unit * kRowRatioPan;
    const int mute_w = grid_w - midi_w - level_w - pan_w - 3 * UI_GUTTER_WIDE;

    midi_card_ = cardCreate(root_, grid_x, row_y, midi_w, kDetailRowHeight);
    lv_obj_add_flag(midi_card_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(midi_card_, controlEvent, LV_EVENT_PRESSED, this);
    midi_caps_ = capsLabelCreate(midi_card_, "MIDI INPUT", UI_PADDING_LARGE, UI_PADDING_LARGE);
    midi_badge_ = badgeCreate(midi_card_, "E1", UI_PADDING_LARGE, UI_PADDING_LARGE - 2);
    midi_stepper_ = stepperCreate(
        midi_card_, UI_PADDING_LARGE, 55, midi_w - 2 * UI_PADDING_LARGE, UI_CONTROL_HEIGHT);
    stepperSetOnStep(midi_stepper_, [this](int delta) {
        focusControl(0);
        adjust(delta);
    });
    lv_obj_t* midi_hint = lv_label_create(midi_card_);
    lv_obj_set_style_text_font(midi_hint, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(midi_hint, UI_COLOR_DIM, 0);
    lv_obj_set_width(midi_hint, midi_w - 2 * UI_PADDING_LARGE);
    lv_label_set_long_mode(midi_hint, LV_LABEL_LONG_WRAP);
    lv_label_set_text(midi_hint, "USB + DIN / Omni is below Ch 1");
    lv_obj_set_pos(midi_hint, UI_PADDING_LARGE, 55 + UI_CONTROL_HEIGHT + UI_PADDING_MEDIUM);

    level_ = valueTileCreate(
        root_, grid_x + midi_w + UI_GUTTER_WIDE, row_y, level_w, kDetailRowHeight, "LEVEL", "dB");
    valueTileSetBadge(level_, "E2");
    valueTileSetOnAdjust(level_, [this](int delta) {
        focusControl(1);
        adjust(delta);
    });

    pan_ = valueTileCreate(root_,
                           grid_x + midi_w + level_w + 2 * UI_GUTTER_WIDE,
                           row_y,
                           pan_w,
                           kDetailRowHeight,
                           "PAN",
                           "");
    valueTileSetBadge(pan_, "E3");
    valueTileSetOnAdjust(pan_, [this](int delta) {
        focusControl(2);
        adjust(delta);
    });
    // The tile's own moving fill/knob reads as "progress from zero", which is
    // the wrong shape for a bipolar value centred on zero; hide them and draw
    // a fixed centre tick on the (still visible) track instead. bar_fill,
    // knob and bar_track are public ValueTile fields for exactly this kind of
    // page-local composition - see components/ui_value_tile.h.
    lv_obj_add_flag(pan_.bar_fill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(pan_.knob, LV_OBJ_FLAG_HIDDEN);
    pan_center_ = lv_obj_create(pan_.bar_track);
    lv_obj_remove_style_all(pan_center_);
    lv_obj_set_size(pan_center_, 3, lv_pct(100));
    lv_obj_set_style_bg_color(pan_center_, UI_COLOR_FG, 0);
    lv_obj_set_style_bg_opa(pan_center_, LV_OPA_COVER, 0);
    lv_obj_align(pan_center_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(pan_center_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(pan_center_, LV_OBJ_FLAG_SCROLLABLE);

    for (auto* card: {level_.card, pan_.card})
        lv_obj_add_event_cb(card, controlEvent, LV_EVENT_PRESSED, this);

    mute_card_ = cardCreate(root_,
                            grid_x + midi_w + level_w + pan_w + 3 * UI_GUTTER_WIDE,
                            row_y,
                            mute_w,
                            kDetailRowHeight);
    lv_obj_add_flag(mute_card_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mute_card_, controlEvent, LV_EVENT_PRESSED, this);
    mute_caps_ = capsLabelCreate(mute_card_, "MUTE", UI_PADDING_LARGE, UI_PADDING_LARGE);
    mute_badge_ = badgeCreate(mute_card_, "E4", UI_PADDING_LARGE, UI_PADDING_LARGE - 2);
    mute_toggle_ = toggleCreate(mute_card_, UI_PADDING_LARGE, kDetailRowHeight / 2);
    toggleSetOnChange(mute_toggle_, [this](bool on) {
        focusControl(3);
        adjust(on ? 1 : -1);
    });
    mute_label_ = lv_label_create(mute_card_);
    lv_obj_set_style_text_font(mute_label_, UI_FONT_MONO_VALUE, 0);
    lv_obj_set_style_text_color(mute_label_, UI_COLOR_FG, 0);
    lv_label_set_text(mute_label_, "");
    lv_obj_align_to(mute_label_, mute_toggle_.sw, LV_ALIGN_OUT_RIGHT_MID, UI_PADDING_MEDIUM, 0);

    hint_ = hintCreate(root_);

    binding_poll_ = 0;
    meter_sub_at_ = lv_tick_get() - 1000;
    timer_ = lv_timer_create(tick, 100, this);
    onTrackChanged();
}
void UITrackPage::onExit() {
    inter_mcu_send_mix_op(MIX_OP_UNSUB_METERS, 0, 0);
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    if (root_)
        lv_obj_delete(root_);
    root_ = hint_ = midi_card_ = midi_caps_ = midi_badge_ = nullptr;
    mute_card_ = mute_caps_ = mute_badge_ = mute_label_ = pan_center_ = nullptr;
    cells_ = {};
    level_ = pan_ = {};
    midi_stepper_ = {};
    mute_toggle_ = {};
    mix_pending_ = false;
    mix_.Reset(getCurrentTrack());
    pending_ = false;
    model_.Reset(getCurrentTrack());
    binding_poll_ = 0;
}
void UITrackPage::onTrackChanged() {
    model_.Reset(getCurrentTrack());
    mix_.Reset(getCurrentTrack());
    mix_pending_ = false;
    alive_ = inter_mcu_backend_link_alive();
    pending_ = false;
    soft_state_ = UINT32_MAX;
    read();
    readMix();
    render();
}
void UITrackPage::read() {
    if (!alive_)
        return;
    TrackStateRequest r{nextId(), getCurrentTrack()};
    read_at_ = lv_tick_get();
    if (inter_mcu_request_track_state(r) == ESP_OK) {
        read_id_ = r.request_id;
        model_.Expect(read_id_);
        pending_ = true;
    }
}
void UITrackPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != alive_) {
        onTrackChanged();
        return;
    }
    serviceMix();
    TrackStateMessage s{};
    if (pending_ && inter_mcu_get_track_state(&s) && model_.Accept(s)) {
        pending_ = false;
        accepted_at_ = lv_tick_get();
    }
    if (model_.Valid() && lv_tick_elaps(accepted_at_) > 2000)
        model_.Reset(getCurrentTrack());
    if ((pending_ && lv_tick_elaps(read_at_) > 1500) ||
        (!pending_ && lv_tick_elaps(read_at_) > 500))
        read();
    // Bounded cadence: one Track's binding per 100ms tick, round robin, so
    // all sixteen cards stay fresh without bursting the link (brief: "request
    // the others at a bounded cadence"). The selected Track also gets an
    // immediate request from select(), as before.
    if (alive_) {
        inter_mcu_request_track_binding(binding_poll_);
        binding_poll_ = static_cast<uint8_t>((binding_poll_ + 1) % cells_.size());
    }
    if (alive_ && lv_tick_elaps(meter_sub_at_) >= 1000 &&
        inter_mcu_send_mix_op(MIX_OP_SUB_METERS, 0, 0) == ESP_OK)
        meter_sub_at_ = lv_tick_get();
    render();
}
void UITrackPage::select(uint8_t track) {
    if (track >= 16)
        return;
    setCurrentTrack(track);
    inter_mcu_request_track_binding(track);
    onTrackChanged();
}
void UITrackPage::choose(lv_event_t* e) {
    auto* c = static_cast<Cell*>(lv_event_get_user_data(e));
    c->owner->select(c->index);
}
void UITrackPage::setMidi(uint8_t value) {
    if (!alive_ || !model_.Ready() || !TrackMidiInValid(value))
        return;
    if (inter_mcu_send_track_op(TRACK_OP_SET_MIDI_IN, getCurrentTrack(), value) != ESP_OK) {
        labelSet(hint_, "Link busy. Try again.");
        return;
    }
    model_.Reset(getCurrentTrack());
    pending_ = false;
    read();
    render();
}
void UITrackPage::setProgramChange(bool enabled) {
    if (!alive_ || !model_.Ready())
        return;
    if (inter_mcu_send_track_op(TRACK_OP_SET_PROGRAM_CHANGE, getCurrentTrack(), enabled) !=
        ESP_OK) {
        labelSet(hint_, "Link busy. Try again.");
        return;
    }
    model_.Reset(getCurrentTrack());
    pending_ = false;
    read();
    render();
}
void UITrackPage::focusControl(uint8_t control) {
    if (control_ == control)
        return;
    control_ = control;
    render();
}
void UITrackPage::controlEvent(lv_event_t* event) {
    auto* page = static_cast<UITrackPage*>(lv_event_get_user_data(event));
    auto* card = lv_event_get_current_target(event);
    page->focusControl(card == page->midi_card_
                           ? 0
                           : (card == page->level_.card ? 1 : (card == page->pan_.card ? 2 : 3)));
}
void UITrackPage::adjust(int delta) {
    if (control_ == 0) {
        if (model_.Ready())
            setMidi(TrackPageModel::StepMidi(model_.State().midi_in, delta));
    } else {
        adjustMix(control_ == 1   ? MIX_OP_SET_GAIN
                  : control_ == 2 ? MIX_OP_SET_PAN
                                  : MIX_OP_SET_MUTE,
                  delta);
    }
}
void UITrackPage::readMix() {
    if (!alive_)
        return;
    const MixStateRequest request{nextId(), getCurrentTrack()};
    mix_read_at_ = lv_tick_get();
    if (inter_mcu_request_mix_state(request) == ESP_OK) {
        mix_.Expect(request.request_id);
        mix_pending_ = true;
    }
}
void UITrackPage::serviceMix() {
    MixStateMessage state{};
    if (mix_pending_ && inter_mcu_get_mix_state(&state) && mix_.Accept(state)) {
        mix_pending_ = false;
        mix_accepted_at_ = lv_tick_get();
    }
    if (mix_.Valid() && lv_tick_elaps(mix_accepted_at_) > 2000)
        mix_.Reset(getCurrentTrack());
    if ((mix_pending_ && lv_tick_elaps(mix_read_at_) > 1500) ||
        (!mix_pending_ && lv_tick_elaps(mix_read_at_) > 500))
        readMix();
}
void UITrackPage::setMix(uint8_t op, uint16_t value) {
    if (!alive_ || !mix_.Ready())
        return;
    if (inter_mcu_set_track_mix(MixOpMessage{op, getCurrentTrack(), value}) != ESP_OK) {
        labelSet(hint_, "Link busy. Try again.");
        return;
    }
    mix_.Block();
    mix_pending_ = false;
    readMix();
    render();
}
void UITrackPage::adjustMix(uint8_t op, int delta) {
    if (!mix_.Ready())
        return;
    const auto& state = mix_.State();
    if (op == MIX_OP_SET_GAIN) {
        setMix(
            op,
            static_cast<uint16_t>(std::clamp(static_cast<int>(state.gain) + delta * 50, 0, 6600)));
    } else if (op == MIX_OP_SET_MUTE) {
        setMix(op, delta > 0 ? 1 : 0);
    } else {
        const int percent = static_cast<int>(std::lround(WaveX::Mix::WireToPan(state.pan) * 100));
        const int value = std::clamp(percent + delta, -100, 100);
        setMix(op, value == 0 ? 32768 : WaveX::Mix::PanToWire(static_cast<float>(value) / 100));
    }
}
void UITrackPage::render() {
    if (!root_)
        return;
    char text[64];
    MixMetersMessage meters{};
    const bool have_meters = alive_ && inter_mcu_get_mix_meters(&meters);
    const auto& s = model_.State();
    const auto& mix = mix_.State();
    for (uint8_t i = 0; i < cells_.size(); ++i) {
        auto& c = cells_[i];
        const bool selected = i == getCurrentTrack();

        std::snprintf(text, sizeof(text), "%02u", trackDisplayNumber(i));
        labelSet(c.number, text);
        const auto number_color = selected ? UI_COLOR_ACCENT : UI_COLOR_DIM;
        if (!lv_color_eq(lv_obj_get_style_text_color(c.number, LV_PART_MAIN), number_color))
            lv_obj_set_style_text_color(c.number, number_color, 0);
        cardSetFocus(c.card, selected);

        TrackBindingMessage binding{};
        const bool known = inter_mcu_get_track_binding(i, &binding);
        const char* name = !known                                   ? "..."
                           : binding.state == TRACK_BINDING_EMPTY   ? "Empty"
                           : binding.state == TRACK_BINDING_LOADING ? "Loading"
                           : binding.name[0]                        ? binding.name
                                                                    : "Unnamed";
        labelSet(c.inst, name);
        const bool bound = known && binding.state != TRACK_BINDING_EMPTY;
        const auto inst_color = bound ? UI_COLOR_FG : UI_COLOR_DIMMER;
        if (!lv_color_eq(lv_obj_get_style_text_color(c.inst, LV_PART_MAIN), inst_color))
            lv_obj_set_style_text_color(c.inst, inst_color, 0);

        // Level is only fetched for the selected Track (the existing single-
        // Track mix_ poll); the other fifteen cards show "the level when
        // known" as the brief puts it, which for them is: not known.
        if (selected && mix_.Valid()) {
            if (!mix.gain)
                std::snprintf(text, sizeof(text), "Ch %u - -inf dB", trackDisplayNumber(i));
            else
                std::snprintf(text,
                              sizeof(text),
                              "Ch %u - %.1f dB",
                              trackDisplayNumber(i),
                              static_cast<double>(WaveX::Mix::WireToGainDb(mix.gain)));
        } else {
            std::snprintf(text, sizeof(text), "Ch %u", trackDisplayNumber(i));
        }
        labelSet(c.info, text);

        // Same limitation as level: mute is only known for the selected
        // Track. Never paint the chip red on a guess.
        const bool muted = selected && mix_.Valid() && mix.mute;
        const lv_opa_t chip_opa = muted ? LV_OPA_COVER : LV_OPA_TRANSP;
        if (lv_obj_get_style_bg_opa(c.mute_chip, LV_PART_MAIN) != chip_opa)
            lv_obj_set_style_bg_opa(c.mute_chip, chip_opa, 0);
        if (!lv_color_eq(lv_obj_get_style_bg_color(c.mute_chip, LV_PART_MAIN), UI_COLOR_ERR))
            lv_obj_set_style_bg_color(c.mute_chip, UI_COLOR_ERR, 0);
        const auto chip_fg = muted ? UI_COLOR_ACCENT_FG : UI_COLOR_LINE;
        if (!lv_color_eq(lv_obj_get_style_text_color(c.mute_chip, LV_PART_MAIN), chip_fg))
            lv_obj_set_style_text_color(c.mute_chip, chip_fg, 0);

        const int peak = have_meters ? meters.peak[i] : 0;
        if (lv_bar_get_value(c.meter) != peak)
            lv_bar_set_value(c.meter, peak, LV_ANIM_OFF);
    }

    if (!model_.Valid())
        std::snprintf(text, sizeof(text), "--");
    else if (s.midi_in == TRACK_MIDI_IN_OFF)
        std::snprintf(text, sizeof(text), "Off");
    else if (s.midi_in == TRACK_MIDI_IN_OMNI)
        std::snprintf(text, sizeof(text), "Omni");
    else
        std::snprintf(text, sizeof(text), "Ch %u", s.midi_in);
    stepperSetValue(midi_stepper_, text);
    stepperSetEnabled(midi_stepper_, alive_ && model_.Ready());
    cardSetFocus(midi_card_, control_ == 0);
    badgeSetActive(midi_badge_, control_ == 0);
    const auto midi_label_color = control_ == 0 ? UI_COLOR_ACCENT : UI_COLOR_DIM;
    if (!lv_color_eq(lv_obj_get_style_text_color(midi_caps_, LV_PART_MAIN), midi_label_color))
        lv_obj_set_style_text_color(midi_caps_, midi_label_color, 0);

    if (!mix_.Valid())
        std::snprintf(text, sizeof(text), "--");
    else if (!mix.gain)
        std::snprintf(text, sizeof(text), "-inf");
    else
        std::snprintf(
            text, sizeof(text), "%.1f", static_cast<double>(WaveX::Mix::WireToGainDb(mix.gain)));
    valueTileSetValue(level_, text);
    valueTileSetFill(level_, mix_.Valid() ? static_cast<float>(mix.gain) / 6600 : 0);
    valueTileSetFocus(level_, control_ == 1 && alive_ && mix_.Ready());

    const int pan = static_cast<int>(std::lround(WaveX::Mix::WireToPan(mix.pan) * 100));
    if (!mix_.Valid())
        std::snprintf(text, sizeof(text), "--");
    else if (pan == 0)
        std::snprintf(text, sizeof(text), "C");
    else
        std::snprintf(text, sizeof(text), "%s %d", pan < 0 ? "L" : "R", std::abs(pan));
    valueTileSetValue(pan_, text);
    valueTileSetFocus(pan_, control_ == 2 && alive_ && mix_.Ready());

    toggleSet(mute_toggle_, mix_.Valid() && mix.mute);
    toggleSetEnabled(mute_toggle_, alive_ && mix_.Ready());
    labelSet(mute_label_, !mix_.Valid() ? "--" : (mix.mute ? "On" : "Off"));
    cardSetFocus(mute_card_, control_ == 3);
    badgeSetActive(mute_badge_, control_ == 3);
    const auto mute_label_color = control_ == 3 ? UI_COLOR_ACCENT : UI_COLOR_DIM;
    if (!lv_color_eq(lv_obj_get_style_text_color(mute_caps_, LV_PART_MAIN), mute_label_color))
        lv_obj_set_style_text_color(mute_caps_, mute_label_color, 0);

    labelSet(
        hint_,
        !alive_
            ? "Audio engine disconnected"
            : (!model_.Valid()
                   ? "Reading Track settings..."
                   : (s.busy ? "Instrument loading..."
                             : (!mix_.Valid() ? "Reading mixer settings..."
                                              : "Tap a card to select a Track. Tap a control or "
                                                "click encoder to focus."))));
    uint32_t state =
        (alive_ && model_.Ready() ? 1u : 0u) | (static_cast<uint32_t>(s.program_change) << 1);
    if (state != soft_state_) {
        soft_state_ = state;
        UINavigator::instance().refreshSoftkeys();
    }
}
std::array<Softkey, NUM_SOFTKEYS> UITrackPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> k{};
    k[0] = {"Back", [] { UINavigator::instance().pop(); }};
    k[1] = Softkey{"Assign",
                   [] {
                       if (auto page = createInstrumentBrowserPage())
                           UINavigator::instance().push(page);
                   },
                   true,
                   "",
                   false,
                   SoftkeyRole::Primary};
    k[2] = {"Edit sound", [] { UINavigator::instance().jumpToRoot(RootGroup::Instrument); }};
    k[3] = {"Polyphony", [] {
                UINavigator::instance().push(createAllocationPage(WaveX::Protocol::ALLOC_TRACK));
            }};
    k[4] = {"Mixer", [] { UINavigator::instance().jumpToRoot(RootGroup::Mixer); }};
    k[5] = {"Files", [] { UINavigator::instance().push(createProjectFilesPage()); }};
    return k;
}
std::array<Softkey, NUM_SOFTKEYS> UITrackPage::getShiftedSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    keys[0] = {"Back", [] { UINavigator::instance().pop(); }};
    keys[1] = {"Banks", [] { UINavigator::instance().push(createBankGridPage()); }};
    keys[2] = {"Project files", [] { UINavigator::instance().push(createProjectFilesPage()); }};
    keys[4] = {"Track poly", [] {
                   UINavigator::instance().push(createAllocationPage(WaveX::Protocol::ALLOC_TRACK));
               }};
    keys[5] = {"Sound poly", [] {
                   UINavigator::instance().push(createAllocationPage(WaveX::Protocol::ALLOC_SOUND));
               }};
    keys[3] = {model_.State().program_change ? "Program: On" : "Program: Off",
               [this] { setProgramChange(!model_.State().program_change); },
               alive_ && model_.Ready(),
               "Reading Track settings"};
    return keys;
}
void UITrackPage::onInput(const InputEvent& e) {
    if (e.type == InputType::EncoderRight || e.type == InputType::EncoderLeft)
        adjust(e.steps());
    else if (e.type == InputType::EncoderClick || e.type == InputType::ButtonPress)
        focusControl(static_cast<uint8_t>((control_ + 1) % 4));
}
size_t UITrackPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "trackready", alive_ && model_.Ready());
    // All sixteen Tracks are always on screen now (no more first_ paging
    // window); the key is kept for the HIL suite and always reads 1.
    len = AppendKvInt(out, cap, len, "trackfirst", 1);
    len = AppendKvInt(out, cap, len, "trackloaded", model_.Valid() && model_.State().loaded);
    len = AppendKvInt(out, cap, len, "mixready", alive_ && mix_.Ready());
    len = AppendKvInt(out, cap, len, "mixgain", mix_.State().gain);
    len = AppendKvInt(out, cap, len, "mixpan", mix_.State().pan);
    len = AppendKvInt(out, cap, len, "mixmute", mix_.State().mute);
    len = AppendKvInt(out, cap, len, "program", model_.State().program_change);
    return AppendKvInt(out, cap, len, "midiin", model_.State().midi_in);
}
bool UITrackPage::consoleCommand(const char* args, char* reply, size_t cap) {
    char field[12], extra;
    int value;
    if (!args || std::sscanf(args, "%11s %d %c", field, &value, &extra) != 2)
        return false;
    if (!std::strcmp(field, "SELECT") && value >= 1 && value <= 16)
        select(static_cast<uint8_t>(value - 1));
    else if (!std::strcmp(field, "MIDI") && value >= 0 && value <= 255 &&
             TrackMidiInValid(static_cast<uint8_t>(value)) && alive_ && model_.Ready())
        setMidi(static_cast<uint8_t>(value));
    else if (!std::strcmp(field, "PROGRAM") && value >= 0 && value <= 1 && alive_ && model_.Ready())
        setProgramChange(value != 0);
    else if (!std::strcmp(field, "LEVEL") && value >= 0 && value <= 6600 && alive_ && mix_.Ready())
        setMix(MIX_OP_SET_GAIN, static_cast<uint16_t>(value));
    else if (!std::strcmp(field, "PAN") && value >= 0 && value <= 65535 && alive_ && mix_.Ready())
        setMix(MIX_OP_SET_PAN, static_cast<uint16_t>(value));
    else if (!std::strcmp(field, "MUTE") && value >= 0 && value <= 1 && alive_ && mix_.Ready())
        setMix(MIX_OP_SET_MUTE, static_cast<uint16_t>(value));
    else
        return false;
    std::snprintf(reply, cap, "ok");
    return true;
}
void UITrackPage::tick(lv_timer_t* t) {
    static_cast<UITrackPage*>(lv_timer_get_user_data(t))->service();
}
std::shared_ptr<UIPage> createTrackPage() {
    return std::make_shared<UITrackPage>();
}
}  // namespace wavex_ui
