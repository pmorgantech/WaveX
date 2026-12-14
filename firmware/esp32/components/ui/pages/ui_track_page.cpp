#include "ui/ui_track_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_allocation_page.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_presets_page.h"
#include "ui/ui_project_files_page.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {
// WaveX UI v2 project.html mock (now Track setup): a fixed 200px detail row below the 4x4
// track grid; the grid gets whatever is left of the 637px content area
// after the page pad, the wide gutter and the one hint line.
constexpr int kDetailRowHeight = 200;
constexpr int kCellNumberW = 40;
constexpr int kCellMeterW = 6;
// Track setup's detail row: MIDI INPUT, PROGRAM CHANGE, PRESET. Level, pan and
// mute are the Mixer's (Voice/Preset roadmap Stage 7b); the three cards share the
// row, the Preset card taking the remainder.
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
    // The picker has no detail row: its cards take the whole area above the hint.
    const int grid_h = pick_ ? UI_CONTENT_HEIGHT - 2 * UI_PAGE_PAD - UI_GUTTER - UI_HINT_HEIGHT
                             : UI_CONTENT_HEIGHT - UI_PAGE_PAD - UI_GUTTER_WIDE - kDetailRowHeight -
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

        const int name_x = UI_PADDING_MEDIUM + kCellNumberW + UI_GUTTER;
        const int name_w = cell_w - name_x - UI_GUTTER - kCellMeterW - UI_PADDING_MEDIUM;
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

    if (pick_) {
        hint_ = hintCreate(root_);
        focus_ = getCurrentTrack() < 16 ? getCurrentTrack() : 0;
        picked_ = 0xFF;
        binding_poll_ = 0;
        meter_sub_at_ = lv_tick_get() - 1000;
        timer_ = lv_timer_create(tick, 100, this);
        onTrackChanged();
        return;
    }

    const int row_y = grid_y + grid_h + UI_GUTTER_WIDE;
    const int midi_w = (grid_w - 2 * UI_GUTTER_WIDE) / 3;
    const int pc_w = midi_w;
    const int preset_w = grid_w - midi_w - pc_w - 2 * UI_GUTTER_WIDE;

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

    pc_card_ = cardCreate(root_, grid_x + midi_w + UI_GUTTER_WIDE, row_y, pc_w, kDetailRowHeight);
    lv_obj_add_flag(pc_card_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(pc_card_, controlEvent, LV_EVENT_PRESSED, this);
    pc_caps_ = capsLabelCreate(pc_card_, "PROGRAM CHANGE", UI_PADDING_LARGE, UI_PADDING_LARGE);
    pc_badge_ = badgeCreate(pc_card_, "E2", UI_PADDING_LARGE, UI_PADDING_LARGE - 2);
    pc_toggle_ = toggleCreate(pc_card_, UI_PADDING_LARGE, kDetailRowHeight / 2);
    toggleSetOnChange(pc_toggle_, [this](bool on) {
        focusControl(1);
        adjust(on ? 1 : -1);
    });
    pc_label_ = lv_label_create(pc_card_);
    lv_obj_set_style_text_font(pc_label_, UI_FONT_MONO_VALUE, 0);
    lv_obj_set_style_text_color(pc_label_, UI_COLOR_FG, 0);
    lv_label_set_text(pc_label_, "");
    lv_obj_align_to(pc_label_, pc_toggle_.sw, LV_ALIGN_OUT_RIGHT_MID, UI_PADDING_MEDIUM, 0);

    // The Preset this Track plays, read-only here: Assign (below) replaces it.
    preset_card_ = cardCreate(
        root_, grid_x + midi_w + pc_w + 2 * UI_GUTTER_WIDE, row_y, preset_w, kDetailRowHeight);
    preset_caps_ = capsLabelCreate(preset_card_, "PRESET", UI_PADDING_LARGE, UI_PADDING_LARGE);
    preset_label_ = lv_label_create(preset_card_);
    lv_obj_set_style_text_font(preset_label_, UI_FONT_MONO_VALUE, 0);
    lv_obj_set_style_text_color(preset_label_, UI_COLOR_FG, 0);
    lv_label_set_long_mode(preset_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(preset_label_, preset_w - 2 * UI_PADDING_LARGE);
    lv_label_set_text(preset_label_, "");
    lv_obj_set_pos(preset_label_, UI_PADDING_LARGE, 55);
    lv_obj_t* preset_hint = lv_label_create(preset_card_);
    lv_obj_set_style_text_font(preset_hint, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(preset_hint, UI_COLOR_DIM, 0);
    lv_obj_set_width(preset_hint, preset_w - 2 * UI_PADDING_LARGE);
    lv_label_set_long_mode(preset_hint, LV_LABEL_LONG_WRAP);
    lv_label_set_text(preset_hint,
                      "Assign picks the Preset. Level, pan and mute are on the Mixer.");
    lv_obj_set_pos(preset_hint, UI_PADDING_LARGE, 55 + UI_CONTROL_HEIGHT + UI_PADDING_MEDIUM);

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
    lv_async_call_cancel(pickAsync, this);  // a tap queued its finish; the page is going
    picked_ = 0xFF;
    if (root_)
        lv_obj_delete(root_);
    root_ = hint_ = midi_card_ = midi_caps_ = midi_badge_ = nullptr;
    pc_card_ = pc_caps_ = pc_badge_ = pc_label_ = nullptr;
    preset_card_ = preset_caps_ = preset_label_ = nullptr;
    cells_ = {};
    midi_stepper_ = {};
    pc_toggle_ = {};
    pending_ = false;
    model_.Reset(getCurrentTrack());
    binding_poll_ = 0;
}
void UITrackPage::onTrackChanged() {
    model_.Reset(getCurrentTrack());
    alive_ = inter_mcu_backend_link_alive();
    pending_ = false;
    soft_state_ = UINT32_MAX;
    read();
    render();
}
void UITrackPage::read() {
    if (!alive_ || pick_)  // the picker shows bindings only; Track settings are the setup page's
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
    if (pick_) {
        pick(track);
        return;
    }
    if (track == getCurrentTrack())
        followCurrentTrack();  // selecting the same Track again re-points the cursor at it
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
    page->focusControl(card == page->midi_card_ ? 0 : 1);
}
void UITrackPage::adjust(int delta) {
    if (!model_.Ready())
        return;
    if (control_ == 0)
        setMidi(TrackPageModel::StepMidi(model_.State().midi_in, delta));
    else
        setProgramChange(delta > 0);
}
void UITrackPage::render() {
    if (!root_)
        return;
    char text[64];
    MixMetersMessage meters{};
    const bool have_meters = alive_ && inter_mcu_get_mix_meters(&meters);
    const auto& s = model_.State();
    for (uint8_t i = 0; i < cells_.size(); ++i) {
        auto& c = cells_[i];
        const bool current = i == getCurrentTrack();
        // The picker's focus ring follows the encoder; the current Track keeps its
        // accent number so what Cancel would leave stays visible.
        const bool selected = pick_ ? i == focus_ : current;

        std::snprintf(text, sizeof(text), "%02u", trackDisplayNumber(i));
        labelSet(c.number, text);
        const auto number_color = current ? UI_COLOR_ACCENT : UI_COLOR_DIM;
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
        const auto voice_color = bound ? UI_COLOR_FG : UI_COLOR_DIMMER;
        if (!lv_color_eq(lv_obj_get_style_text_color(c.inst, LV_PART_MAIN), voice_color))
            lv_obj_set_style_text_color(c.inst, voice_color, 0);

        // Level and mute are the Mixer's now; the card names the Track's MIDI channel
        // number, as it always did.
        std::snprintf(text, sizeof(text), "Ch %u", trackDisplayNumber(i));
        labelSet(c.info, text);

        const int peak = have_meters ? meters.peak[i] : 0;
        if (lv_bar_get_value(c.meter) != peak)
            lv_bar_set_value(c.meter, peak, LV_ANIM_OFF);
    }

    if (pick_) {
        labelSet(hint_,
                 !alive_ ? "Audio engine disconnected"
                         : "Tap a Track to make it current. Nothing is loaded or replaced here.");
        return;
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

    toggleSet(pc_toggle_, model_.Valid() && s.program_change);
    toggleSetEnabled(pc_toggle_, alive_ && model_.Ready());
    labelSet(pc_label_, !model_.Valid() ? "--" : (s.program_change ? "On" : "Off"));
    cardSetFocus(pc_card_, control_ == 1);
    badgeSetActive(pc_badge_, control_ == 1);
    const auto pc_label_color = control_ == 1 ? UI_COLOR_ACCENT : UI_COLOR_DIM;
    if (!lv_color_eq(lv_obj_get_style_text_color(pc_caps_, LV_PART_MAIN), pc_label_color))
        lv_obj_set_style_text_color(pc_caps_, pc_label_color, 0);

    // The Preset the selected Track plays, from the binding the Daisy pushed.
    TrackBindingMessage current{};
    const bool current_known = alive_ && inter_mcu_get_track_binding(getCurrentTrack(), &current);
    labelSet(preset_label_,
             !current_known                           ? "..."
             : current.state == TRACK_BINDING_EMPTY   ? "None"
             : current.state == TRACK_BINDING_LOADING ? "Loading"
             : current.name[0]                        ? current.name
                                                      : "Unnamed");

    labelSet(hint_,
             !alive_ ? "Audio engine disconnected"
                     : (!model_.Valid()
                            ? "Reading Track settings..."
                            : (s.busy ? "Voice loading..."
                                      : "Tap a card to select a Track. Tap a control or click "
                                        "encoder to focus.")));
    uint32_t state =
        (alive_ && model_.Ready() ? 1u : 0u) | (static_cast<uint32_t>(s.program_change) << 1);
    if (state != soft_state_) {
        soft_state_ = state;
        UINavigator::instance().refreshSoftkeys();
    }
}
std::array<Softkey, NUM_SOFTKEYS> UITrackPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> k{};
    if (pick_) {
        // A picker's row: Cancel, and the one action named with its destination.
        k[0] = {"Cancel", [] { UINavigator::instance().pop(); }};
        char label[16];
        std::snprintf(label, sizeof(label), "Use T%u", trackDisplayNumber(focus_));
        k[5] = Softkey{
            label, [this] { pick(focus_); }, picked_ == 0xFF, "", false, SoftkeyRole::Primary};
        return k;
    }
    // A Track plays a Preset (Voice/Preset roadmap Stage 6b): Assign opens Preset
    // selection, which names what the Track plays now and asks before replacing it.
    k[5] = Softkey{"Assign...",
                   [] { UINavigator::instance().push(createPresetsPage(true)); },
                   true,
                   "",
                   false,
                   SoftkeyRole::Primary};
    // Track setup is the Edit hub's Track card (Stage 7b): the Track's own overrides.
    // Sound editing, mixing and the Bank/Project lists are their own pages.
    k[1] = {"Polyphony", [] {
                UINavigator::instance().push(createAllocationPage(WaveX::Protocol::ALLOC_TRACK));
            }};
    k[2] = {model_.State().program_change ? "Program Off" : "Program On",
            [this] { setProgramChange(!model_.State().program_change); },
            alive_ && model_.Ready(),
            "Reading Track settings"};
    return k;
}
void UITrackPage::onInput(const InputEvent& e) {
    if (pick_) {
        // NAV_A walks the cards one at a time, NAV_B a row of four; a push takes the
        // focused one.
        if (e.steps()) {
            const int step = e.isNavBTurn() ? 4 * e.steps() : e.steps();
            focus_ = static_cast<uint8_t>(((static_cast<int>(focus_) + step) % 16 + 16) % 16);
            render();
            UINavigator::instance().refreshSoftkeys();
        } else if (e.isPush())
            pick(focus_);
        return;
    }
    // NAV_A chooses the control, NAV_B changes it, a push moves on to the next.
    if (e.type == InputType::EncoderRight || e.type == InputType::EncoderLeft)
        focusControl(e.steps() > 0 ? 1 : 0);
    else if (e.isNavBTurn())
        adjust(e.steps());
    else if (e.isPush())
        focusControl(static_cast<uint8_t>((control_ + 1) % 2));
}
size_t UITrackPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "pick", pick_ ? 1 : 0);
    if (pick_)
        len = AppendKvInt(out, cap, len, "pickfocus", focus_);
    len = AppendKvInt(out, cap, len, "trackready", alive_ && model_.Ready());
    // All sixteen Tracks are always on screen now (no more first_ paging
    // window); the key is kept for the HIL suite and always reads 1.
    len = AppendKvInt(out, cap, len, "trackfirst", 1);
    len = AppendKvInt(out, cap, len, "trackloaded", model_.Valid() && model_.State().loaded);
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
    else
        return false;
    std::snprintf(reply, cap, "ok");
    return true;
}
void UITrackPage::tick(lv_timer_t* t) {
    static_cast<UITrackPage*>(lv_timer_get_user_data(t))->service();
}
// Pick mode. A card tap arrives from the card's own event and pop() deletes that
// card, so the finish is deferred to after LVGL has dispatched it, the way the main
// menu defers its card activation; the softkey and Select routes share it.
void UITrackPage::pick(uint8_t track) {
    if (!pick_ || track >= 16 || picked_ != 0xFF)
        return;
    picked_ = track;
    focus_ = track;
    render();
    UINavigator::instance().refreshSoftkeys();
    lv_async_call(pickAsync, this);
}
void UITrackPage::pickAsync(void* self) {
    static_cast<UITrackPage*>(self)->finishPick();
}
void UITrackPage::finishPick() {
    const uint8_t track = picked_;
    picked_ = 0xFF;
    if (track >= 16)
        return;
    auto& nav = UINavigator::instance();
    auto keep = nav.active();  // this page, kept alive past the pop below
    if (track == getCurrentTrack())
        followCurrentTrack();  // choosing the current Track again re-points the cursor at it
    setCurrentTrack(track);
    inter_mcu_request_track_binding(track);
    nav.pop();
    // What the InputDispatcher does after TRACK_PREV / TRACK_NEXT: the page showing
    // again redraws for the Track, and its softkeys follow.
    if (auto page = nav.active(); page && page != keep)
        page->onTrackChanged();
    nav.refreshSoftkeys();
}
std::shared_ptr<UIPage> createTrackPage() {
    return std::make_shared<UITrackPage>();
}
std::shared_ptr<UIPage> createTrackPickerPage() {
    return std::make_shared<UITrackPage>(true);
}
}  // namespace wavex_ui
