#include "ui/ui_pad_map_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pad_sound_page.h"
#include "ui/ui_sample_browser_picker.h"
#include "ui/ui_sample_process_page.h"
#include "ui/voice_cursor_hint.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {

// ---------------------------------------------------------------------------
// Layout: 4x4 pad grid + 420 px inspector (Pad Map), or a 360 px zone list +
// zone map + value-tile row (Key Map). See docs/ui-design-constraints.md for
// the shared geometry constants this builds on.
// ---------------------------------------------------------------------------
constexpr int kInspectorW = 420;
constexpr int kZoneListW = 360;

constexpr int kPadGridCols = 4;
constexpr int kPadGridRows = 4;
constexpr int kPadGridW = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE - kInspectorW;
constexpr int kPadCellW = (kPadGridW - (kPadGridCols - 1) * UI_GUTTER) / kPadGridCols;
constexpr int kPadCellH =
    (UI_CONTENT_HEIGHT - UI_HINT_HEIGHT - 2 * UI_PAGE_PAD - (kPadGridRows - 1) * UI_GUTTER) /
    kPadGridRows;
constexpr int kInspectorX = UI_CONTENT_WIDTH - UI_PAGE_PAD - kInspectorW;
constexpr int kInspectorH = UI_CONTENT_HEIGHT - UI_HINT_HEIGHT - 2 * UI_PAGE_PAD;
constexpr int kInspectorPad = UI_PADDING_LARGE;
constexpr int kInspectorInnerW = kInspectorW - 2 * kInspectorPad;
constexpr int kHeadingY = kInspectorPad;
constexpr int kSampleLabelY = kHeadingY + 52;
constexpr int kSampleRowY = kSampleLabelY + 24;
constexpr int kSampleRowH = 52;
constexpr int kChangeBtnW = 120;
constexpr int kChokeLabelY = kSampleRowY + kSampleRowH + UI_GUTTER_WIDE;
constexpr int kChokeRowY = kChokeLabelY + 24;
constexpr int kChokeRowH = UI_CONTROL_HEIGHT;

constexpr int kZoneListHeaderH = 28;
constexpr int kZoneRows = 8;
constexpr int kZoneRowGutter = UI_PADDING_SMALL;
constexpr int kZoneRowH = (UI_CONTENT_HEIGHT - UI_HINT_HEIGHT - 2 * UI_PAGE_PAD - kZoneListHeaderH -
                           (kZoneRows - 1) * kZoneRowGutter) /
                          kZoneRows;
static_assert(kZoneRowH >= UI_TOUCH_TARGET_MIN,
              "zone rows remain touch-sized with the hint gutter");
constexpr int kZoneRightX = UI_PAGE_PAD + kZoneListW + UI_GUTTER_WIDE;
constexpr int kZoneRightW = UI_CONTENT_WIDTH - kZoneRightX - UI_PAGE_PAD;
constexpr int kValueTileRowH = 150;
constexpr int kZoneMapPanelH =
    UI_CONTENT_HEIGHT - UI_HINT_HEIGHT - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE - kValueTileRowH;
constexpr int kZoneMapPad = UI_PADDING_LARGE;
constexpr int kZoneMapHeaderH = 24;
constexpr int kZoneAxisH = 20;
constexpr int kZoneMapAreaY = kZoneMapPad + kZoneMapHeaderH + UI_GUTTER;
constexpr int kZoneMapAreaW = kZoneRightW - 2 * kZoneMapPad;
constexpr int kZoneMapAreaH =
    kZoneMapPanelH - kZoneMapHeaderH - UI_GUTTER - kZoneAxisH - UI_GUTTER - 2 * kZoneMapPad;
constexpr int kValueTileRowY = UI_PAGE_PAD + kZoneMapPanelH + UI_GUTTER_WIDE;
constexpr int kValueTileCols = 5;
constexpr int kValueTileW = (kZoneRightW - (kValueTileCols - 1) * UI_GUTTER) / kValueTileCols;

const char* const kZoneAxisLabels[6] = {"C-1", "C1", "C3", "C5", "C7", "G9"};
const char* const keyNames[] = {"KEY LOW", "KEY HIGH", "VEL LOW", "VEL HIGH", "ROOT"};
const char* const keyBadges[] = {"E1", "E2", "E3", "E4", "SE1"};

uint32_t nextId() {
    static uint32_t id = 0;
    if (!id)
        id = esp_random();
    if (++id == 0)
        ++id;
    return id;
}

const char* errorText(uint8_t error) {
    switch (error) {
        case VOICE_ERROR_NONE:
            return "Done";
        case VOICE_ERROR_EXISTS:
            return "Name already exists. Save with a new name.";
        case VOICE_ERROR_BUSY:
            return "Voice loader busy. Try again.";
        case VOICE_ERROR_MISSING_SAMPLES:
            return "A referenced sample is missing from memory or the card.";
        case VOICE_ERROR_UNSUPPORTED_SAMPLE:
            return "A sample exceeds Voice recall limits or has an unsupported format.";
        case VOICE_ERROR_TOO_MANY_REGIONS:
            return "Pads needs zones 1-16 only; move later zones first.";
        case VOICE_ERROR_PRESET_TOO_MANY_KEYS:
            return "A Preset using this sound would exceed 128 keys.";
        case VOICE_ERROR_NO_SPACE:
            return "Not enough free space on the card. Free space and try again.";
        case VOICE_ERROR_IO:
            return "Card save failed. Existing copies are unchanged.";
        default:
            return "Cannot apply this edit.";
    }
}

// Scientific pitch notation, where MIDI 60 is C4 - matches ui_play_page.cpp's
// local table; no shared note-name helper exists yet to reuse.
const char* const kNoteNames[12] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
void noteName(uint8_t note, char* out, size_t len) {
    std::snprintf(out, len, "%s%d", kNoteNames[note % 12], note / 12 - 1);
}

void setPosIfChanged(lv_obj_t* obj, int32_t x, int32_t y) {
    if (!obj)
        return;
    if (lv_obj_get_x(obj) != x || lv_obj_get_y(obj) != y)
        lv_obj_set_pos(obj, x, y);
}

// The rectangle/line geometry the zone map redraws every service tick:
// compare before writing so an unchanged draft never invalidates them.
void setGeom(lv_obj_t* obj, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!obj)
        return;
    setPosIfChanged(obj, x, y);
    if (lv_obj_get_width(obj) != w || lv_obj_get_height(obj) != h)
        lv_obj_set_size(obj, w, h);
}

// A left-anchored mono chip in the "chip"/"chip_checked" visual language
// (ui_styles.h) - badgeCreate() only anchors to a card's top-right corner,
// which does not fit a zone row's left-hand "Z3" position.
lv_obj_t* chipCreate(lv_obj_t* parent, const char* text) {
    lv_obj_t* chip = lv_label_create(parent);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(chip, UI_COLOR_LINE, 0);
    lv_obj_set_style_radius(chip, UI_RADIUS_BADGE, 0);
    lv_obj_set_style_pad_hor(chip, 7, 0);
    lv_obj_set_style_pad_ver(chip, 3, 0);
    lv_obj_set_style_text_color(chip, UI_COLOR_DIM, 0);
    lv_obj_set_style_text_font(chip, UI_FONT_MONO_MICRO, 0);
    lv_label_set_text(chip, text);
    return chip;
}
void chipSetActive(lv_obj_t* chip, bool active) {
    if (!chip)
        return;
    const auto bg = active ? UI_COLOR_ACCENT : UI_COLOR_LINE;
    const auto fg = active ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM;
    if (!lv_color_eq(lv_obj_get_style_bg_color(chip, LV_PART_MAIN), bg))
        lv_obj_set_style_bg_color(chip, bg, 0);
    if (!lv_color_eq(lv_obj_get_style_text_color(chip, LV_PART_MAIN), fg))
        lv_obj_set_style_text_color(chip, fg, 0);
}

// The sample picker's "Change"/choice cards have no disabled style in the
// shared "card" style (only card_focus, for LV_STATE_CHECKED), so enabled
// state is carried by the clickable flag plus a compare-guarded text colour.
void setCardEnabled(lv_obj_t* card, lv_obj_t* label, bool enabled) {
    if (!card)
        return;
    if (lv_obj_has_flag(card, LV_OBJ_FLAG_CLICKABLE) != enabled) {
        if (enabled)
            lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        else
            lv_obj_remove_flag(card, LV_OBJ_FLAG_CLICKABLE);
    }
    const auto fg = enabled ? UI_COLOR_ACCENT : UI_COLOR_DIMMER;
    if (label && !lv_color_eq(lv_obj_get_style_text_color(label, LV_PART_MAIN), fg))
        lv_obj_set_style_text_color(label, fg, 0);
}

}  // namespace

void UIPadMapPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    if (keyboard_) {
        capsLabelCreate(root_, "ZONES", UI_PAGE_PAD + 4, 2);
        zones_range_ = lv_label_create(root_);
        lv_obj_set_style_text_font(zones_range_, UI_FONT_MONO_SMALL, 0);
        lv_obj_set_style_text_color(zones_range_, UI_COLOR_DIM, 0);
        lv_label_set_text(zones_range_, "1-8 of 32");
        lv_obj_set_width(zones_range_, kZoneListW);
        lv_obj_set_style_text_align(zones_range_, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(zones_range_, UI_PAGE_PAD, 2);

        for (uint8_t i = 0; i < 8; ++i) {
            auto& b = pads_[i];
            b.owner = this;
            b.index = i;
            b.object = cardCreate(root_,
                                  UI_PAGE_PAD,
                                  kZoneListHeaderH + i * (kZoneRowH + kZoneRowGutter),
                                  kZoneListW,
                                  kZoneRowH);
            lv_obj_add_flag(b.object, LV_OBJ_FLAG_CLICKABLE);
            b.label = chipCreate(b.object, "Z1");
            lv_obj_align(b.label, LV_ALIGN_LEFT_MID, UI_PADDING_MEDIUM, 0);
            b.label2 = lv_label_create(b.object);
            lv_obj_set_style_text_font(b.label2, UI_FONT_SMALL, 0);
            lv_obj_set_width(b.label2, kZoneListW - 2 * UI_PADDING_MEDIUM - 52);
            lv_label_set_long_mode(b.label2, LV_LABEL_LONG_DOT);
            lv_obj_set_pos(b.label2, 52, UI_PADDING_MEDIUM);
            b.label3 = lv_label_create(b.object);
            lv_obj_set_style_text_font(b.label3, UI_FONT_MONO_MICRO, 0);
            lv_obj_set_style_text_color(b.label3, UI_COLOR_DIM, 0);
            lv_obj_align(b.label3, LV_ALIGN_BOTTOM_LEFT, 52, -UI_PADDING_MEDIUM + 4);
            lv_obj_add_event_cb(b.object, padEvent, LV_EVENT_CLICKED, &b);
        }

        zone_map_panel_ = cardCreate(root_, kZoneRightX, UI_PAGE_PAD, kZoneRightW, kZoneMapPanelH);
        capsLabelCreate(zone_map_panel_, "ZONE MAP / KEY > / VELOCITY ^", kZoneMapPad, kZoneMapPad);
        zone_map_label_ = lv_label_create(zone_map_panel_);
        lv_obj_set_style_text_font(zone_map_label_, UI_FONT_MONO_SMALL, 0);
        lv_obj_set_style_text_color(zone_map_label_, UI_COLOR_DIM, 0);
        lv_obj_align(zone_map_label_, LV_ALIGN_TOP_RIGHT, -kZoneMapPad, kZoneMapPad);

        zone_map_area_ = lv_obj_create(zone_map_panel_);
        lv_obj_remove_style_all(zone_map_area_);
        lv_obj_set_pos(zone_map_area_, kZoneMapPad, kZoneMapAreaY);
        lv_obj_set_size(zone_map_area_, kZoneMapAreaW, kZoneMapAreaH);
        lv_obj_set_style_bg_color(zone_map_area_, UI_COLOR_BG, 0);
        lv_obj_set_style_bg_opa(zone_map_area_, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(zone_map_area_, UI_RADIUS_CONTROL, 0);
        lv_obj_set_style_border_width(zone_map_area_, UI_BORDER_WIDTH, 0);
        lv_obj_set_style_border_color(zone_map_area_, UI_COLOR_LINE, 0);
        lv_obj_remove_flag(zone_map_area_, LV_OBJ_FLAG_SCROLLABLE);

        zone_rect_ = lv_obj_create(zone_map_area_);
        lv_obj_remove_style_all(zone_rect_);
        lv_obj_set_style_bg_color(zone_rect_, UI_COLOR_ACCENT, 0);
        lv_obj_set_style_bg_opa(zone_rect_, LV_OPA_40, 0);
        lv_obj_set_style_border_width(zone_rect_, UI_BORDER_WIDTH_FOCUS, 0);
        lv_obj_set_style_border_color(zone_rect_, UI_COLOR_ACCENT, 0);
        lv_obj_set_style_radius(zone_rect_, UI_RADIUS_CHIP, 0);
        lv_obj_remove_flag(zone_rect_, LV_OBJ_FLAG_SCROLLABLE);

        zone_root_line_ = lv_obj_create(zone_map_area_);
        lv_obj_remove_style_all(zone_root_line_);
        lv_obj_set_style_bg_color(zone_root_line_, UI_COLOR_FG, 0);
        lv_obj_set_style_bg_opa(zone_root_line_, LV_OPA_COVER, 0);
        lv_obj_remove_flag(zone_root_line_, LV_OBJ_FLAG_SCROLLABLE);

        zone_root_label_ = lv_label_create(zone_map_area_);
        lv_obj_set_style_text_font(zone_root_label_, UI_FONT_MONO_MICRO, 0);
        lv_obj_set_style_text_color(zone_root_label_, UI_COLOR_FG, 0);

        for (uint8_t i = 0; i < 6; ++i) {
            auto* axis = lv_label_create(zone_map_panel_);
            lv_obj_set_style_text_font(axis, UI_FONT_MONO_MICRO, 0);
            lv_obj_set_style_text_color(axis, UI_COLOR_DIMMER, 0);
            lv_label_set_text(axis, kZoneAxisLabels[i]);
            const int32_t x = kZoneMapPad + i * (kZoneMapAreaW - 30) / 5;
            lv_obj_set_pos(axis, x, kZoneMapAreaY + kZoneMapAreaH + UI_GUTTER);
        }

        for (uint8_t i = 0; i < 5; ++i) {
            key_tiles_[i] = valueTileCreate(root_,
                                            kZoneRightX + i * (kValueTileW + UI_GUTTER),
                                            kValueTileRowY,
                                            kValueTileW,
                                            kValueTileRowH,
                                            keyNames[i],
                                            "");
            valueTileSetBadge(key_tiles_[i], keyBadges[i]);
            valueTileSetOnAdjust(key_tiles_[i], [this, i](int delta) { adjustKey(i, delta); });
        }
    } else {
        for (uint8_t i = 0; i < 16; ++i) {
            auto& b = pads_[i];
            b.owner = this;
            b.index = i;
            const int col = i % kPadGridCols;
            const int row = i / kPadGridCols;
            b.object = cardCreate(root_,
                                  UI_PAGE_PAD + col * (kPadCellW + UI_GUTTER),
                                  UI_PAGE_PAD + row * (kPadCellH + UI_GUTTER),
                                  kPadCellW,
                                  kPadCellH);
            lv_obj_add_flag(b.object, LV_OBJ_FLAG_CLICKABLE);
            b.label = lv_label_create(b.object);
            lv_obj_set_style_text_font(b.label, UI_FONT_MONO_VALUE, 0);
            lv_obj_align(b.label, LV_ALIGN_TOP_LEFT, UI_PADDING_MEDIUM, UI_PADDING_MEDIUM);
            b.label2 = lv_label_create(b.object);
            lv_obj_set_style_text_font(b.label2, UI_FONT_MONO_SMALL, 0);
            lv_obj_align(b.label2, LV_ALIGN_TOP_RIGHT, -UI_PADDING_MEDIUM, UI_PADDING_MEDIUM);
            b.label3 = lv_label_create(b.object);
            lv_obj_set_style_text_font(b.label3, UI_FONT_SMALL, 0);
            lv_obj_set_width(b.label3, kPadCellW - 2 * UI_PADDING_MEDIUM);
            lv_label_set_long_mode(b.label3, LV_LABEL_LONG_DOT);
            lv_obj_align(b.label3, LV_ALIGN_BOTTOM_LEFT, UI_PADDING_MEDIUM, -UI_PADDING_MEDIUM);
            lv_obj_add_event_cb(b.object, padEvent, LV_EVENT_CLICKED, &b);
        }

        inspector_ = cardCreate(root_, kInspectorX, UI_PAGE_PAD, kInspectorW, kInspectorH);
        pad_heading_ = lv_label_create(inspector_);
        lv_obj_set_style_text_font(pad_heading_, UI_FONT_HEADING, 0);
        lv_obj_set_style_text_color(pad_heading_, UI_COLOR_FG, 0);
        lv_obj_set_pos(pad_heading_, kInspectorPad, kHeadingY);

        pad_note_ = lv_label_create(inspector_);
        lv_obj_set_style_text_font(pad_note_, UI_FONT_MONO_SMALL, 0);
        lv_obj_set_style_text_color(pad_note_, UI_COLOR_DIM, 0);
        lv_obj_set_pos(pad_note_, kInspectorPad + 132, kHeadingY + 10);

        capsLabelCreate(inspector_, "SAMPLE", kInspectorPad, kSampleLabelY);
        sample_name_ = lv_label_create(inspector_);
        lv_obj_set_style_text_font(sample_name_, UI_FONT_BODY, 0);
        lv_obj_set_style_text_color(sample_name_, UI_COLOR_FG, 0);
        lv_obj_set_width(sample_name_, kInspectorInnerW - kChangeBtnW - UI_GUTTER_WIDE);
        lv_label_set_long_mode(sample_name_, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(sample_name_,
                       kInspectorPad,
                       kSampleRowY + (kSampleRowH - lv_font_get_line_height(UI_FONT_BODY)) / 2);

        sample_change_ = lv_button_create(inspector_);
        lv_obj_remove_style_all(sample_change_);
        lv_obj_set_style_bg_color(sample_change_, UI_COLOR_CARD_ALT, 0);
        lv_obj_set_style_bg_opa(sample_change_, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(sample_change_, UI_COLOR_ACCENT, LV_STATE_PRESSED);
        lv_obj_set_style_radius(sample_change_, UI_RADIUS_CONTROL, 0);
        lv_obj_set_pos(sample_change_, kInspectorPad + kInspectorInnerW - kChangeBtnW, kSampleRowY);
        lv_obj_set_size(sample_change_, kChangeBtnW, kSampleRowH);
        auto* change_label = lv_label_create(sample_change_);
        lv_obj_set_style_text_font(change_label, UI_FONT_BODY, 0);
        lv_obj_set_style_text_color(change_label, UI_COLOR_ACCENT, 0);
        lv_obj_set_style_text_color(change_label, UI_COLOR_ACCENT_FG, LV_STATE_PRESSED);
        lv_label_set_text(change_label, "Change");
        lv_obj_center(change_label);
        lv_obj_add_event_cb(
            sample_change_,
            [](lv_event_t* e) {
                static_cast<UIPadMapPage*>(lv_event_get_user_data(e))->changeSample();
            },
            LV_EVENT_CLICKED,
            this);

        capsLabelCreate(inspector_, "CHOKE GROUP", kInspectorPad, kChokeLabelY);
        choke_stepper_ =
            stepperCreate(inspector_, kInspectorPad, kChokeRowY, kInspectorInnerW, kChokeRowH);
        stepperSetOnStep(choke_stepper_, [this](int dir) { adjustChoke(dir); });
    }

    hint_ = hintCreate(root_);

    timer_ = lv_timer_create(tick, 100, this);
    onTrackChanged();
}
void UIPadMapPage::onExit() {
    closeOverlay();
    assignments_ = MapAssignmentModel{};
    mode_pending_ = false;
    picker_hint_ = nullptr;
    inter_mcu_retire_notes(WaveX::Comm::NoteSource::PadMap);
    for (auto& tile: key_tiles_)
        tile = ValueTile{};
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    if (root_)
        lv_obj_delete(root_);
    root_ = overlay_ = inspector_ = pad_heading_ = pad_note_ = sample_name_ = sample_change_ =
        zones_range_ = zone_map_panel_ = zone_map_label_ = zone_map_area_ = zone_rect_ =
            zone_root_line_ = zone_root_label_ = hint_ = nullptr;
    choke_stepper_ = Stepper{};
    // The name sheet's widgets are children of root_ and were just deleted
    // with it; forget the handle rather than deleting it again.
    name_sheet_ = NameSheet{};
    valid_ = false;
    pending_id_ = 0;
    view_ = View::Pads;
}
void UIPadMapPage::onTrackChanged() {
    failed_ = false;
    quick_kit_ = fill_after_new_ = false;
    assignments_ = MapAssignmentModel{};
    mode_pending_ = false;
    new_pending_ = false;
    inter_mcu_retire_notes(WaveX::Comm::NoteSource::PadMap);
    bindVoice();
    if (keyboard_)
        selected_ = 0;
    closeOverlay();
    valid_ = false;
    pending_id_ = 0;
    alive_ = inter_mcu_backend_link_alive();
    std::snprintf(message_, sizeof(message_), "Reading Voice...");
    read();
    render();
}
void UIPadMapPage::bindVoice() {
    const auto& voice = getCurrentVoice();
    voice_slot_ = voice.valid() ? voice.slot : kCursorNoSlot;
    voice_id_ = voice.valid() ? voice.id : 0;
    key_model_.Reset(voice_slot_, voice_id_);
}
bool UIPadMapPage::cursorMoved() const {
    const auto& voice = getCurrentVoice();
    return (voice.valid() ? voice.slot : kCursorNoSlot) != voice_slot_ ||
           (voice.valid() ? voice.id : 0) != voice_id_;
}
bool UIPadMapPage::canCreate() const {
    // New / New Keyboard are Track-addressed, so they work with no cursor Voice.
    return alive_ && !pending_id_ && !keyDirty() && !assignments_.Active() &&
           (!voice_id_ || (valid_ && !map_.busy));
}
const char* UIPadMapPage::withHint(const char* message) const {
    static char line[200];
    char hint[80];
    if (!voice_id_ || pending_id_ || failed_ || view_ != View::Pads ||
        !formatVoiceNotOnTrackHint(hint, sizeof(hint)))
        return message;
    std::snprintf(line, sizeof(line), "%s", hint);
    return line;
}
bool UIPadMapPage::editable() const {
    return alive_ && voice_id_ && valid_ && map_.editable && !map_.busy && !pending_id_ &&
           (!keyboard_ || key_model_.Editable());
}
void UIPadMapPage::read() {
    if (!alive_)
        return;
    read_id_ = nextId();
    requested_at_ = lv_tick_get();
    if (!voice_id_) {
        // No cursor Voice: there is nothing to read and nothing is sent.
    } else if (keyboard_) {
        VoiceKeyMapOpMessage request;
        request.request_id = read_id_;
        request.voice = voice_slot_;
        request.voice_id = voice_id_;
        if (inter_mcu_send_key_map(request) == ESP_OK)
            key_model_.Expect(read_id_);
    } else {
        VoiceOpMessage request(read_id_, voice_slot_, VOICE_OP_GET_PAD_MAP, "");
        request.voice_id = voice_id_;
        inter_mcu_send_voice_edit(request);
    }
    if (view_ == View::Samples)
        inter_mcu_request_sample_meta_page(sample_first_, 8);
}
bool UIPadMapPage::send(VoiceOpMessage request) {
    if (!alive_ || pending_id_)
        return false;
    const bool create = request.op == VOICE_OP_NEW || request.op == VOICE_OP_NEW_KEYBOARD;
    if (create) {
        request.slot = getCurrentTrack();  // New is Track-addressed
        request.voice_id = 0;
        request.revision = 0;
    } else {
        if (!voice_id_ || !valid_ || !map_.revision)
            return false;
        request.slot = voice_slot_;
        request.voice_id = voice_id_;
        request.revision = map_.revision;
    }
    request.request_id = nextId();
    if (inter_mcu_send_voice_edit(request) != ESP_OK) {
        failed_ = true;
        std::snprintf(message_, sizeof(message_), "Link busy. Try again.");
        render();
        return false;
    }
    failed_ = false;
    if (keyboard_)
        key_model_.MutationSent(request.request_id);
    pending_id_ = request.request_id;
    new_pending_ = create;
    read_id_ = request.request_id;
    pending_at_ = requested_at_ = lv_tick_get();
    std::snprintf(message_,
                  sizeof(message_),
                  "%s",
                  request.op == VOICE_OP_SAVE && (request.flags & VOICE_OP_FLAG_WITH_SAMPLES)
                      ? "Copying samples..."
                      : "Applying...");
    render();
    UINavigator::instance().refreshSoftkeys();
    return true;
}
void UIPadMapPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != alive_) {
        alive_ = alive;
        new_pending_ = false;
        bindVoice();
        key_model_.Select(selected_);
        valid_ = false;
        pending_id_ = 0;
        mode_pending_ = false;
        assignments_.Fail();
        closeOverlay();
        std::snprintf(
            message_, sizeof(message_), alive ? "Reading Voice..." : "Audio engine disconnected");
        if (alive)
            read();
        UINavigator::instance().refreshSoftkeys();
    }
    // A successful New can move the global cursor before the map reply is serviced.
    // Consume its correlated result before interpreting that move as another edit target.
    if (new_pending_) {
        VoiceZoneSyncMessage created;
        if (alive_ && inter_mcu_get_voice_map(&created) && pending_id_ &&
            created.completed_request_id == pending_id_) {
            finishNew(created);
            return;
        }
    }
    if (cursorMoved()) {
        onTrackChanged();  // the cursor Voice changed: re-address and re-read
        UINavigator::instance().refreshSoftkeys();
        return;
    }
    if (card_picker_ && card_done_) {
        const auto sample = card_sample_;
        const bool unchanged = valid_ && map_.revision == card_revision_ &&
                               inter_mcu_sample_session().epoch == card_epoch_;
        closeOverlay();
        if (sample && unchanged && editable() && !keyDirty())
            setPad(sample, keyboard_ ? 0 : map_.pads[selected_].choke_group);
        else if (sample) {
            failed_ = true;
            std::snprintf(message_,
                          sizeof(message_),
                          "Sample loaded. Voice changed; choose the destination again.");
        }
    }
    VoiceZoneSyncMessage received;
    bool got = false;
    if (!new_pending_ && keyboard_) {
        VoiceKeyMapSyncMessage keys;
        if (alive_ && inter_mcu_get_key_map(&keys) && key_model_.Accept(keys)) {
            // Common editor controls derive their summary from the authoritative
            // Key Map; the 32-zone record remains in key_model_.
            received.request_id = keys.request_id;
            received.completed_request_id = keys.completed_request_id;
            received.voice = keys.voice;
            received.voice_id = keys.voice_id;
            received.loaded = keys.loaded;
            received.mode = keys.mode;
            received.revision = keys.revision;
            received.tags = 0;
            received.editable = keys.loaded && keys.mode == 0;
            received.busy = keys.busy;
            received.error = keys.error;
            std::memcpy(received.name, keys.name, sizeof(received.name));
            got = true;
        }
    } else if (!new_pending_)
        got = inter_mcu_get_voice_map(&received);
    if (alive_ && got && voice_id_ && received.request_id == read_id_ &&
        received.voice == voice_slot_ && received.voice_id == voice_id_ && received.loaded <= 1 &&
        received.editable <= 1 && received.busy <= 1 && received.mode <= 1 &&
        std::memchr(received.name, 0, sizeof(received.name))) {
        const bool changed = !valid_ || std::memcmp(&map_, &received, sizeof(map_)) != 0;
        map_ = received;
        valid_ = true;
        if (pending_id_ && received.completed_request_id == pending_id_) {
            failed_ = received.error != VOICE_ERROR_NONE;
            pending_id_ = 0;
            assignments_.Accept(received.completed_request_id, received.revision, received.error);
            if (mode_pending_) {
                mode_pending_ = false;
                if (!failed_) {
                    rebuild(received.mode == 0);
                    return;
                }
            }
            if (assignments_.Status() == MapAssignmentModel::State::Done)
                std::snprintf(message_,
                              sizeof(message_),
                              "Assigned %u samples. Tap a destination to try it.",
                              assignments_.Done());
            else if (assignments_.Status() == MapAssignmentModel::State::Stopped)
                std::snprintf(message_,
                              sizeof(message_),
                              "Stopped after %u/%u confirmed assignments.",
                              assignments_.Done(),
                              assignments_.Count());
            else if (assignments_.Status() == MapAssignmentModel::State::Failed)
                std::snprintf(message_,
                              sizeof(message_),
                              "Assignment stopped after %u/%u. %s",
                              assignments_.Done(),
                              assignments_.Count(),
                              errorText(received.error));
            else
                std::snprintf(message_, sizeof(message_), "%s", errorText(received.error));
        } else if (pending_id_ && received.busy) {
            // A portable save can legitimately copy for longer than the edit
            // timeout. Keep the pending request while the backend confirms it
            // is still working; silence for five seconds still times out.
            pending_at_ = lv_tick_get();
        } else if (!message_[0] || std::strcmp(message_, "Reading Voice...") == 0) {
            std::snprintf(message_,
                          sizeof(message_),
                          "%s",
                          map_.editable
                              ? (keyboard_ ? "Choose a zone and Choose sample. Multiple spreads "
                                             "samples across keys."
                                           : "Tap a pad to try it. Choose sample replaces it; "
                                             "Multiple fills consecutive pads.")
                              : (keyboard_ ? "Shift > New keys... creates a keyboard Voice. "
                                             "Use Pads switches mode."
                                           : "Shift > New drum kit... creates a drum Voice. Use "
                                             "Keys switches mode."));
        }
        // A following page (the Map tab, To Voice) shows the Voice's own kind: whenever
        // a loaded readback disagrees with the view, rebuild as the other kind. Not a
        // one-shot: the tab outlives the Voice it was built for, and a readback that
        // arrives before the map is loaded must not use the chance up. A conversion
        // the user asks for lands as the Daisy's new mode, so the view and the Voice
        // never fight.
        if (follow_mode_ && map_.loaded && keyboard_ != (map_.mode == 0)) {
            rebuild(map_.mode == 0);
            return;
        }
        if (changed)
            UINavigator::instance().refreshSoftkeys();
    }
    if (alive_ && valid_ && map_.editable) {
        uint8_t requested = 0;
        for (uint8_t i = 0; i < (keyboard_ ? 8 : VOICE_PAD_COUNT); ++i) {
            const auto sample = keyboard_
                                    ? key_model_.Snapshot().zones[(selected_ / 8) * 8 + i].sample_id
                                    : map_.pads[i].sample_id;
            SampleMetadata meta;
            if (sample && !inter_mcu_get_sample_meta(sample, &meta)) {
                inter_mcu_request_sample_meta(sample);
                if (++requested == 2)
                    break;  // bound metadata traffic after a reload
            }
        }
    }
    if (pending_id_ && static_cast<uint32_t>(lv_tick_get() - pending_at_) > 5000) {
        failed_ = true;
        pending_id_ = 0;
        new_pending_ = false;
        mode_pending_ = false;
        assignments_.Fail();
        if (keyboard_) {
            bindVoice();
            key_model_.Select(selected_);
            valid_ = false;
        }
        if (assignments_.Count())
            std::snprintf(message_,
                          sizeof(message_),
                          "Stopped after %u/%u confirmed. Last edit unconfirmed; check the map.",
                          assignments_.Done(),
                          assignments_.Count());
        else
            std::snprintf(
                message_, sizeof(message_), "Edit not confirmed. Check the map before retrying.");
        UINavigator::instance().refreshSoftkeys();
    }
    if (alive_ && !new_pending_ &&
        static_cast<uint32_t>(lv_tick_get() - requested_at_) >= (keyboard_ ? 500u : 300u))
        read();
    serviceAssignments();
    if (fill_after_new_ && editable()) {
        fill_after_new_ = false;
        fillPads();
    }
    render();
}
void UIPadMapPage::finishNew(const VoiceZoneSyncMessage& created) {
    pending_id_ = 0;
    new_pending_ = false;
    if (created.error == VOICE_ERROR_NONE && created.voice != kCursorNoSlot && created.voice_id) {
        // The editor continues on the new Voice (the Track's Preset changed with it).
        CursorObject voice;
        voice.slot = created.voice;
        voice.id = created.voice_id;
        std::snprintf(
            voice.name, sizeof(voice.name), "%.*s", int(sizeof(voice.name) - 1), created.name);
        const bool fill = quick_kit_;
        setCurrentVoice(voice);
        if (fill && keyboard_)
            rebuild(false);
        else
            onTrackChanged();
        fill_after_new_ = fill;
        return;
    }
    failed_ = true;
    std::snprintf(
        message_, sizeof(message_), "%s", errorText(created.error ? created.error : uint8_t{0xFF}));
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::render() {
    if (!root_)
        return;
    char text[192];
    if (voice_id_)
        std::snprintf(text,
                      sizeof(text),
                      "Voice %u / %s",
                      voice_slot_ + 1u,
                      valid_ && map_.loaded       ? (map_.name[0] ? map_.name : "Quick Voice")
                      : getCurrentVoice().name[0] ? getCurrentVoice().name
                                                  : "Empty");
    else
        std::snprintf(text, sizeof(text), "No Voice selected");
    if (std::strcmp(context_, text)) {
        std::snprintf(
            context_, sizeof(context_), "%.*s", static_cast<int>(sizeof(context_) - 1), text);
        UINavigator::instance().refreshContext();
    }
    if (keyboard_) {
        renderKeys();
    } else {
        char heading[8];
        std::snprintf(heading, sizeof(heading), "Pad %02u", selected_ + 1);
        labelSet(pad_heading_, heading);
        char note[8];
        noteName(static_cast<uint8_t>(VOICE_PAD_FIRST_NOTE + selected_), note, sizeof(note));
        char noteLine[24];
        std::snprintf(
            noteLine, sizeof(noteLine), "%s / note %u", note, VOICE_PAD_FIRST_NOTE + selected_);
        labelSet(pad_note_, noteLine);

        SampleMetadata selMeta;
        const uint16_t selId =
            valid_ && map_.editable ? map_.pads[selected_].sample_id : uint16_t{0};
        const bool selKnown = selId && inter_mcu_get_sample_meta(selId, &selMeta);
        const char* selName = selKnown ? std::strrchr(selMeta.name, '/') : nullptr;
        labelSet(sample_name_,
                 selId ? (selKnown ? (selName ? selName + 1 : selMeta.name) : "Sample") : "Empty");
        setCardEnabled(sample_change_, lv_obj_get_child(sample_change_, 0), editable());

        const uint8_t choke = valid_ ? map_.pads[selected_].choke_group : 0;
        if (choke)
            std::snprintf(text, sizeof(text), "%u", choke);
        else
            std::snprintf(text, sizeof(text), "Off");
        stepperSetValue(choke_stepper_, text);
        stepperSetEnabled(choke_stepper_, editable() && selectedSample() != 0);

        for (uint8_t i = 0; i < 16; ++i) {
            SampleMetadata meta;
            const uint16_t id = valid_ && map_.editable ? map_.pads[i].sample_id : uint16_t{0};
            const bool known = id && inter_mcu_get_sample_meta(id, &meta);
            const char* nm = known ? std::strrchr(meta.name, '/') : nullptr;
            char num[4];
            std::snprintf(num, sizeof(num), "%02u", i + 1);
            labelSet(pads_[i].label, num);
            char nt[8];
            noteName(static_cast<uint8_t>(VOICE_PAD_FIRST_NOTE + i), nt, sizeof(nt));
            labelSet(pads_[i].label2, nt);
            labelSet(pads_[i].label3,
                     id ? (known ? (nm ? nm + 1 : meta.name) : "Sample") : "Empty");

            const bool selected = selected_ == i;
            auto& cell = pads_[i];
            const auto bg = selected ? UI_COLOR_ACCENT : UI_COLOR_CARD;
            if (!lv_color_eq(lv_obj_get_style_bg_color(cell.object, LV_PART_MAIN), bg))
                lv_obj_set_style_bg_color(cell.object, bg, 0);
            const auto fg = selected ? UI_COLOR_ACCENT_FG : UI_COLOR_FG;
            const auto dim = selected ? UI_COLOR_ACCENT_FG : UI_COLOR_DIMMER;
            if (!lv_color_eq(lv_obj_get_style_text_color(cell.label, LV_PART_MAIN), fg))
                lv_obj_set_style_text_color(cell.label, fg, 0);
            if (!lv_color_eq(lv_obj_get_style_text_color(cell.label2, LV_PART_MAIN), dim))
                lv_obj_set_style_text_color(cell.label2, dim, 0);
            if (!lv_color_eq(lv_obj_get_style_text_color(cell.label3, LV_PART_MAIN), fg))
                lv_obj_set_style_text_color(cell.label3, fg, 0);
        }
    }
    if (view_ == View::Samples) {
        SampleMetadata page[8];
        uint16_t total = 0, first = 0;
        const auto count = inter_mcu_get_sample_meta_page(page, 8, &total, &first);
        if (first == sample_first_) {
            if (sample_total_ != total) {
                sample_total_ = total;
                UINavigator::instance().refreshSoftkeys();
            }
            for (uint8_t i = 0; i < 8; ++i) {
                auto& b = choices_[i];
                b.sample = i < count ? page[i].sample_id : 0;
                const char* base = i < count ? std::strrchr(page[i].name, '/') : nullptr;
                char choice[160];
                const auto order = assignments_.Order(b.sample);
                if (order)
                    std::snprintf(
                        choice, sizeof(choice), "%u. %s", order, base ? base + 1 : page[i].name);
                else
                    std::snprintf(choice,
                                  sizeof(choice),
                                  "%s",
                                  i < count ? (base ? base + 1 : page[i].name) : "--");
                labelSet(b.label, choice);
                cardSetFocus(b.object, order != 0);
                setCardEnabled(b.object, b.label, b.sample != 0 && editable());
                // The encoder cursor: an accent outline, apart from the tap-order fill.
                const int32_t ring = sample_first_ + i == sample_cursor_ ? 3 : 0;
                if (lv_obj_get_style_outline_width(b.object, LV_PART_MAIN) != ring) {
                    lv_obj_set_style_outline_width(b.object, ring, 0);
                    lv_obj_set_style_outline_color(b.object, UI_COLOR_ACCENT, 0);
                }
            }
        }
    }
    if (view_ == View::Samples && picker_hint_) {
        if (multiple_)
            std::snprintf(text,
                          sizeof(text),
                          "%u selected in tap order -> %s %u-%u. Push or tap toggles; Apply "
                          "replaces these destinations.%s",
                          assignments_.Count(),
                          keyboard_ ? "zones" : "pads",
                          selected_ + 1,
                          selected_ + std::max<uint8_t>(1, assignments_.Count()),
                          keyboard_ && spread_keys_ ? " Spread divides C-1 to G9 evenly." : "");
        else
            std::snprintf(text,
                          sizeof(text),
                          "Turn or tap to pick a Pool sample for %s %u; push assigns it. Multiple "
                          "builds a map in one pass.",
                          keyboard_ ? "zone" : "pad",
                          selected_ + 1);
        labelSet(picker_hint_, text);
    }
    if (!keyboard_)
        labelSet(
            hint_,
            !alive_ ? "Audio engine disconnected"
            : !voice_id_ && !pending_id_ && !failed_
                ? "No Voice selected. New drum kit... creates one, or pick one in Voices."
            : assign_sample_ && editable() && !failed_
                ? "Select a pad or key zone, then Assign sample. Its sound settings are preserved."
                : withHint(message_));
}
void UIPadMapPage::select(uint8_t pad, bool audition) {
    if (view_ != View::Pads || pending_id_ || assignments_.Active() ||
        pad >= (keyboard_ ? VOICE_KEY_ZONE_COUNT : VOICE_PAD_COUNT))
        return;
    if (keyboard_ && !key_model_.Select(pad))
        return;
    selected_ = pad;
    if (audition && editable() && selectedSample()) {
        const auto& z = key_model_.Draft();
        inter_mcu_audition_note(
            keyboard_ ? std::clamp(z.root_note, z.key_lo, z.key_hi) : VOICE_PAD_FIRST_NOTE + pad,
            keyboard_ ? static_cast<uint8_t>((z.vel_lo + z.vel_hi) / 2) : 100,
            getCurrentTrack(),
            WaveX::Comm::NoteSource::PadMap);
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::setPad(uint16_t sample, uint8_t choke) {
    if (keyboard_) {
        if (editable() && !keyDirty())
            sendKey(key_model_.Request(nextId(), KEY_MAP_ASSIGN, sample));
        return;
    }
    if (!editable())
        return;
    VoiceOpMessage request;
    request.op = VOICE_OP_SET_PAD_SAMPLE;
    request.pad_index = selected_;
    request.pad_sample_id = sample;
    request.pad_choke = choke;
    request.revision = map_.revision;
    send(request);
}
void UIPadMapPage::changeSample() {
    if (assign_sample_)
        setPad(assign_sample_, keyboard_ ? 0 : map_.pads[selected_].choke_group);
    else {
        assignments_ = MapAssignmentModel{};
        multiple_ = false;
        spread_keys_ = true;
        sample_cursor_ = 0;
        showSamples();
    }
}
void UIPadMapPage::newVoice() {
    if (!canCreate())
        return;
    closeOverlay();
    quick_kit_ = false;
    view_ = View::ConfirmNew;
    std::snprintf(message_,
                  sizeof(message_),
                  "Replace Track %u's Voice? Confirm to name the replacement.",
                  trackDisplayNumber(getCurrentTrack()));
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::auditionSelected() {
    if (!keyboard_ || !editable() || !selectedSample())
        return;
    const auto& z = key_model_.Draft();
    inter_mcu_audition_note(std::clamp(z.root_note, z.key_lo, z.key_hi),
                            static_cast<uint8_t>((z.vel_lo + z.vel_hi) / 2),
                            getCurrentTrack(),
                            WaveX::Comm::NoteSource::PadMap);
}
void UIPadMapPage::newKit() {
    if (!canCreate())
        return;
    quick_kit_ = true;
    view_ = View::ConfirmNew;
    std::snprintf(message_,
                  sizeof(message_),
                  "Create a drum kit on Track %u? Its previous sound stays in the Pool.",
                  getCurrentTrack() + 1u);
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::fillPads() {
    if (keyboard_ || !editable() || keyDirty())
        return;
    assignments_ = MapAssignmentModel{};
    multiple_ = true;
    sample_cursor_ = 0;
    showSamples();
}
void UIPadMapPage::showCardSamples() {
    if (!editable() || keyDirty())
        return;
    char destination[120];
    std::snprintf(destination,
                  sizeof(destination),
                  "Voice %u - %s %u\nLoad and assign this sample.\nSound settings are kept.",
                  voice_slot_ + 1u,
                  keyboard_ ? "zone" : "pad",
                  selected_ + 1u);
    auto picker = createSampleBrowserPicker(destination, [this](uint16_t sample) {
        card_sample_ = sample;
        card_done_ = true;
    });
    if (!picker)
        return;
    closeOverlay();
    card_revision_ = map_.revision;
    card_epoch_ = inter_mcu_sample_session().epoch;
    card_picker_ = std::move(picker);
    card_picker_->onEnter(root_);
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::rebuild(bool keyboard) {
    auto* parent = lv_obj_get_parent(root_);
    onExit();
    keyboard_ = keyboard;
    selected_ = 0;
    message_[0] = 0;
    onEnter(parent);
    UINavigator::instance().refreshContext();
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::requestMode(bool keyboard) {
    // With no cursor Voice there is nothing to convert: the view just changes, so that
    // Actions > New kit (or New keys) is reachable from either mode.
    const bool no_voice = !voice_id_;
    if (view_ != View::Pads || !alive_ || (!valid_ && !no_voice) || map_.busy || pending_id_ ||
        keyDirty() || assignments_.Active())
        return;
    if (keyboard == keyboard_)
        return;
    if (no_voice) {
        rebuild(keyboard);
        return;
    }
    if (!map_.loaded || keyboard == (map_.mode == 0)) {
        rebuild(keyboard);
        return;
    }
    view_ = View::ConfirmMode;
    overlay_ = cardCreate(
        root_, UI_PAGE_PAD, UI_PAGE_PAD, UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD, kInspectorH);
    auto* label = lv_label_create(overlay_);
    lv_obj_set_style_text_font(label, UI_FONT_BODY, 0);
    lv_obj_set_style_text_color(label, UI_COLOR_FG, 0);
    lv_obj_set_pos(label, UI_PADDING_LARGE, UI_PADDING_LARGE);
    lv_obj_set_width(label, UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - 2 * UI_PADDING_LARGE);
    lv_label_set_text(
        label,
        keyboard ? "Switch this Voice to Keys?\n\nThis Voice keeps its samples, "
                   "current key/velocity ranges, root notes and sound settings.\nPitch tracking "
                   "and held notes replace pad one-shot behavior. You can widen ranges in Key Map."
                 : "Switch this Voice to Pads?\n\nThis Voice keeps its samples, root "
                   "notes and sound settings.\nZones 1-16 become the sixteen GM drum pads, with "
                   "full velocity "
                   "ranges and one-shot playback.\nExisting key/velocity splits are replaced. Any "
                   "occupied zone after slot 16 prevents conversion.\nSave a copy first if you "
                   "want to retain the original keymap.");
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::chooseSample(uint16_t sample) {
    if (!sample || view_ != View::Samples || !editable())
        return;
    if (multiple_) {
        assignments_.Toggle(sample);
        render();
        UINavigator::instance().refreshSoftkeys();
        return;
    }
    const auto choke = keyboard_ ? uint8_t{0} : map_.pads[selected_].choke_group;
    closeOverlay();
    setPad(sample, choke);
}
void UIPadMapPage::startAssignments() {
    if (!editable() || keyDirty() || !multiple_ ||
        !assignments_.Start(
            selected_, keyboard_ ? VOICE_KEY_ZONE_COUNT : VOICE_PAD_COUNT, map_.revision))
        return;
    closeOverlay();
    serviceAssignments();
}
void UIPadMapPage::serviceAssignments() {
    if (!assignments_.Active())
        return;
    if (pending_id_)
        return;
    if (!editable() || !assignments_.Ready(map_.revision)) {
        assignments_.Fail();
        failed_ = true;
        std::snprintf(message_,
                      sizeof(message_),
                      "Assignment stopped after %u/%u. Check the map before retrying.",
                      assignments_.Done(),
                      assignments_.Count());
        UINavigator::instance().refreshSoftkeys();
        return;
    }
    selected_ = assignments_.Destination();
    bool sent = false;
    if (keyboard_) {
        key_model_.Select(selected_);
        auto request = key_model_.Request(
            nextId(), spread_keys_ ? KEY_MAP_ASSIGN_RANGE : KEY_MAP_ASSIGN, assignments_.Sample());
        if (spread_keys_)
            request.value = assignments_.SpreadZone();
        sent = sendKey(request);
    } else {
        VoiceOpMessage request;
        request.op = VOICE_OP_SET_PAD_SAMPLE;
        request.revision = map_.revision;
        request.pad_index = selected_;
        request.pad_sample_id = assignments_.Sample();
        request.pad_choke = map_.pads[selected_].choke_group;
        sent = send(request);
    }
    if (sent) {
        assignments_.Sent(pending_id_);
        std::snprintf(message_,
                      sizeof(message_),
                      "Assigning %u/%u to %s %u...",
                      assignments_.Done() + 1,
                      assignments_.Count(),
                      keyboard_ ? "zone" : "pad",
                      selected_ + 1);
    } else {
        assignments_.Fail();
        failed_ = true;
        std::snprintf(message_,
                      sizeof(message_),
                      "Assignment stopped after %u/%u. Link busy.",
                      assignments_.Done(),
                      assignments_.Count());
    }
}
void UIPadMapPage::closeOverlay() {
    if (card_picker_) {
        card_picker_->onExit();
        card_picker_.reset();
    }
    card_done_ = false;
    card_sample_ = 0;
    if (overlay_)
        lv_obj_delete(overlay_);
    overlay_ = nullptr;
    picker_hint_ = nullptr;
    nameSheetClose(name_sheet_);  // safe when already closed
    view_ = View::Pads;
    for (auto& b: choices_)
        b = Cell{};
    if (root_)
        UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::showNames(uint8_t op) {
    closeOverlay();
    view_ = View::Names;
    name_op_ = op;
    save_with_samples_ = false;
    char initial[VOICE_NAME_BYTES];
    std::snprintf(initial,
                  sizeof(initial),
                  keyboard_ ? "Keys %u" : "Kit %u",
                  trackDisplayNumber(getCurrentTrack()));
    NameSheetConfig config;
    config.initial = (op == newOp() || !map_.name[0]) ? initial : map_.name;
    config.accepted = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_";
    config.max_len = VOICE_NAME_BYTES - 1;
    name_sheet_ = nameSheetOpen(
        root_,
        config,
        [this](const char* text) {
            if (!IsValidVoiceName(text))
                return;  // no error slot on the shared sheet; leave it open to retry
            VoiceOpMessage request(0, getCurrentTrack(), name_op_, text);
            if (name_op_ == VOICE_OP_SAVE && save_with_samples_)
                request.flags = VOICE_OP_FLAG_WITH_SAMPLES;
            closeOverlay();
            send(request);
        },
        [this] { closeOverlay(); });
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::acceptName() {
    nameSheetConfirm(name_sheet_);
}
void UIPadMapPage::showSamples(uint16_t first) {
    closeOverlay();
    view_ = View::Samples;
    sample_first_ = first;
    if (sample_cursor_ < first || sample_cursor_ >= first + 8u)
        sample_cursor_ = first;
    overlay_ = lv_obj_create(root_);
    ui_theme_apply_container_style(overlay_, false);
    lv_obj_set_pos(overlay_, 0, 0);
    lv_obj_set_size(overlay_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(overlay_, 0, 0);
    lv_obj_remove_flag(overlay_, LV_OBJ_FLAG_SCROLLABLE);
    picker_hint_ = lv_label_create(overlay_);
    lv_obj_set_style_text_font(picker_hint_, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(picker_hint_, UI_COLOR_DIM, 0);
    lv_obj_set_pos(picker_hint_, UI_PAGE_PAD, UI_PADDING_SMALL);
    lv_obj_set_size(picker_hint_, UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD, 72);
    lv_label_set_long_mode(picker_hint_, LV_LABEL_LONG_WRAP);
    constexpr int kCols = 2, kRows = 4;
    constexpr int kTop = 88;
    constexpr int kColW = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE) / kCols;
    constexpr int kRowH =
        (UI_CONTENT_HEIGHT - kTop - UI_PAGE_PAD - (kRows - 1) * UI_GUTTER) / kRows;
    for (uint8_t i = 0; i < 8; ++i) {
        auto& b = choices_[i];
        b.owner = this;
        b.index = i;
        const int col = i % kCols, row = i / kCols;
        b.object = cardCreate(overlay_,
                              UI_PAGE_PAD + col * (kColW + UI_GUTTER_WIDE),
                              kTop + row * (kRowH + UI_GUTTER),
                              kColW,
                              kRowH);
        lv_obj_set_style_bg_color(b.object, UI_COLOR_ACCENT, LV_STATE_PRESSED);
        b.label = lv_label_create(b.object);
        lv_obj_set_width(b.label, kColW - 2 * UI_PADDING_LARGE);
        lv_label_set_long_mode(b.label, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_color(b.label, UI_COLOR_DIMMER, 0);
        lv_obj_set_style_text_color(b.label, UI_COLOR_ACCENT_FG, LV_STATE_PRESSED);
        lv_obj_set_style_text_font(b.label, UI_FONT_BODY, 0);
        lv_obj_center(b.label);
        lv_label_set_text(b.label, "Reading samples...");
        lv_obj_add_event_cb(b.object, sampleEvent, LV_EVENT_CLICKED, &b);
    }
    inter_mcu_request_sample_meta_page(first, 8);
    UINavigator::instance().refreshSoftkeys();
}
void UIPadMapPage::padEvent(lv_event_t* e) {
    auto* b = static_cast<Cell*>(lv_event_get_user_data(e));
    b->owner->select(
        static_cast<uint8_t>(b->index + (b->owner->keyboard_ ? (b->owner->selected_ / 8) * 8 : 0)),
        true);
}
void UIPadMapPage::sampleEvent(lv_event_t* e) {
    auto* b = static_cast<Cell*>(lv_event_get_user_data(e));
    auto* page = b->owner;
    const auto sample = b->sample;
    page->chooseSample(sample);
}
void UIPadMapPage::tick(lv_timer_t* t) {
    static_cast<UIPadMapPage*>(lv_timer_get_user_data(t))->service();
}
void UIPadMapPage::onInput(const InputEvent& e) {
    if (card_picker_) {
        card_picker_->onInput(e);
        return;
    }
    if (view_ == View::Samples) {
        inputSamples(e);
        return;
    }
    if (view_ != View::Pads)
        return;
    // NAV_A walks the pads / zones one at a time. NAV_B changes the selection's value: the
    // pad's choke group on Pads, and on Keys (whose selection is a 32-zone list) it jumps a
    // page of 8 zones, keeping the row within the page.
    if (e.type == InputType::EncoderLeft || e.type == InputType::EncoderRight)
        select(static_cast<uint8_t>(std::clamp(selected_ + e.steps(), 0, keyboard_ ? 31 : 15)),
               false);
    else if (e.type == InputType::EncoderUp || e.type == InputType::EncoderDown) {
        const int dir = e.steps() > 0 ? 1 : -1;
        if (keyboard_) {
            const int target = selected_ + 8 * dir;
            if (target >= 0 && target < VOICE_KEY_ZONE_COUNT)
                select(static_cast<uint8_t>(target), false);
        } else
            adjustChoke(dir);
    } else if (e.isPush()) {
        if (editable() && !selectedSample())
            changeSample();
        else
            select(selected_, true);
    }
}
void UIPadMapPage::adjustChoke(int dir) {
    if (view_ != View::Pads || keyboard_ || !editable() || !selectedSample())
        return;
    const int next = std::clamp(map_.pads[selected_].choke_group + dir, 0, 15);
    setPad(selectedSample(), static_cast<uint8_t>(next));
}
// The Samples overlay: NAV_A moves the highlight one Pool sample, NAV_B a page of 8; a push
// (either encoder) toggles the sample in Multiple or assigns it in Single, as a tap does.
void UIPadMapPage::inputSamples(const InputEvent& e) {
    int step = 0;
    if (e.type == InputType::EncoderLeft || e.type == InputType::EncoderRight)
        step = e.steps();
    else if (e.type == InputType::EncoderUp || e.type == InputType::EncoderDown)
        step = (e.steps() > 0 ? 1 : -1) * 8;
    if (step) {
        if (!sample_total_)
            return;
        const int last = static_cast<int>(sample_total_) - 1;
        const auto next =
            static_cast<uint16_t>(std::clamp(static_cast<int>(sample_cursor_) + step, 0, last));
        if (next == sample_cursor_)
            return;
        sample_cursor_ = next;
        const auto first = static_cast<uint16_t>(next / 8 * 8);
        if (first != sample_first_)
            showSamples(first);
        else
            render();
    } else if (e.isPush()) {
        const auto index = sample_cursor_ - sample_first_;
        if (index >= 0 && index < 8)
            chooseSample(choices_[index].sample);
    }
}
std::array<Softkey, NUM_SOFTKEYS> UIPadMapPage::getSoftkeys() {
    if (card_picker_)
        return card_picker_->getSoftkeys();
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool ready = editable() && !keyDirty() && !assignments_.Active();
    const bool idle =
        alive_ && valid_ && !map_.busy && !pending_id_ && !keyDirty() && !assignments_.Active();
    if (view_ != View::Pads) {
        // Every prompt and overlay: Cancel in slot 0, Confirm / commit in slot 5.
        keys[0] = {"Cancel", [this] { closeOverlay(); }};
        if (view_ == View::Names) {
            keys[5] = {"Confirm", [this] { acceptName(); }};
            if (name_op_ == VOICE_OP_SAVE) {
                keys[1] = {save_with_samples_ ? "Exclude WAVs" : "Include WAVs", [this] {
                               save_with_samples_ = !save_with_samples_;
                               UINavigator::instance().refreshSoftkeys();
                           }};
                keys[1].active = save_with_samples_;
            }
        } else if (view_ == View::ConfirmNew)
            keys[5] = {quick_kit_ ? "Create drum kit" : "Confirm",
                       [this] {
                           if (!quick_kit_) {
                               showNames(newOp());
                               return;
                           }
                           char name[VOICE_NAME_BYTES];
                           std::snprintf(name, sizeof(name), "Kit %u", getCurrentTrack() + 1u);
                           closeOverlay();
                           send(VoiceOpMessage(0, getCurrentTrack(), VOICE_OP_NEW, name));
                       },
                       canCreate(),
                       "Waiting for the audio engine"};
        else if (view_ == View::ConfirmMode) {
            keys[5] = {keyboard_ ? "Use Pads" : "Use Keys",
                       [this] {
                           VoiceOpMessage request;
                           request.op = VOICE_OP_SET_MAP_MODE;
                           request.reserved = keyboard_ ? 1 : 0;
                           request.revision = map_.revision;
                           closeOverlay();
                           mode_pending_ = send(request);
                       },
                       idle,
                       "Waiting for confirmed Voice"};
        } else {
            // Samples: the encoders walk the Pool list, so there are no page keys.
            keys[1] = {multiple_ ? "Single" : "Multiple", [this] {
                           multiple_ = !multiple_;
                           assignments_ = MapAssignmentModel{};
                           render();
                           UINavigator::instance().refreshSoftkeys();
                       }};
            if (!multiple_)
                keys[2] = {
                    "From card...", [this] { showCardSamples(); }, ready, "Waiting for Voice"};
            if (keyboard_ && multiple_)
                keys[2] = {spread_keys_ ? "Keep ranges" : "Spread keys", [this] {
                               spread_keys_ = !spread_keys_;
                               render();
                               UINavigator::instance().refreshSoftkeys();
                           }};
            if (multiple_)
                keys[5] = {"Apply samples",
                           [this] { startAssignments(); },
                           ready && assignments_.Count() &&
                               assignments_.Count() <= (keyboard_ ? 32 : 16) - selected_,
                           "Choose samples that fit the remaining destinations"};
            else
                keys[5] = {"Assign",
                           [this] {
                               const auto index = sample_cursor_ - sample_first_;
                               if (index >= 0 && index < 8)
                                   chooseSample(choices_[index].sample);
                           },
                           ready && sample_cursor_ >= sample_first_ &&
                               sample_cursor_ - sample_first_ < 8 &&
                               choices_[sample_cursor_ - sample_first_].sample != 0,
                           "Turn to a sample first"};
        }
        keys[5].role = SoftkeyRole::Primary;
        return keys;
    }
    // Slot 0 names the requested map type; conversion still asks for confirmation.
    keys[0] = {keyboard_ ? "Use Pads" : "Use Keys",
               [this] { requestMode(!keyboard_); },
               ready || (alive_ && !voice_id_ && !pending_id_),
               "Apply or revert the map edits first"};
    if (assignments_.Active())
        keys[0] = {"Stop batch", [this] {
                       assignments_.Stop();
                       std::snprintf(message_,
                                     sizeof(message_),
                                     "Stopping after the in-flight assignment is confirmed...");
                       render();
                       UINavigator::instance().refreshSoftkeys();
                   }};
    // The encoders pick the pad / zone (NAV_A) and its value or page (NAV_B), so the row
    // holds actions only. Rare and destructive ones are on Shift.
    keys[1] = {assign_sample_ ? "Assign sample" : "Choose sample",
               [this] { changeSample(); },
               ready,
               "Create a Voice; Apply/Revert edits first"};
    keys[1].role = SoftkeyRole::Primary;
    if (!assign_sample_)
        keys[2] = {"From card...", [this] { showCardSamples(); }, ready, "Waiting for Voice"};
    if (keyboard_)
        keys[3] = {"Audition",
                   [this] { auditionSelected(); },
                   ready && selectedSample(),
                   "Assign a sample first"};
    else
        keys[3] = {"Sound",
                   [this] { UINavigator::instance().push(createPadSoundPage(selected_)); },
                   ready && selectedSample(),
                   "Choose a populated pad"};
    keys[4] = {
        "Process", [this] { openProcess(); }, ready && selectedSample(), "Assign a sample first"};
    if (!keyboard_) {
        if (voice_id_)
            keys[5] = {"Fill pads...", [this] { fillPads(); }, ready, "Waiting for Voice"};
        else
            keys[5] = {
                "New drum kit...", [this] { newKit(); }, canCreate(), "Finish pending edits first"};
    } else if (!voice_id_)
        keys[5] = {
            "New keys...", [this] { newVoice(); }, canCreate(), "Finish pending edits first"};
    if (keyboard_ && keyDirty()) {
        keys[4] = {"Revert",
                   [this] {
                       key_model_.Revert();
                       render();
                       UINavigator::instance().refreshSoftkeys();
                   },
                   !pending_id_,
                   "Updating map"};
        keys[5] = {"Apply", [this] { applyKeys(); }, editable(), "Updating map"};
        keys[1].role = SoftkeyRole::Normal;
    }
    if (keys[5].onPress)
        keys[5].role = SoftkeyRole::Primary;
    return keys;
}
std::array<Softkey, NUM_SOFTKEYS> UIPadMapPage::getShiftedSoftkeys() {
    if (card_picker_)
        return card_picker_->getShiftedSoftkeys();
    if (view_ != View::Pads)
        return getSoftkeys();
    // Rare and destructive actions only; nothing here is used on every edit.
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool idle =
        alive_ && valid_ && !map_.busy && !pending_id_ && !keyDirty() && !assignments_.Active();
    const bool ready = editable() && !keyDirty() && !assignments_.Active();
    keys[1] = {
        "Rename...", [this] { showNames(VOICE_OP_SET_NAME); }, idle && map_.loaded, "No Voice"};
    keys[2] = {"Save copy...",
               [this] { showNames(VOICE_OP_SAVE); },
               idle && map_.loaded,
               "No Voice to save"};
    keys[3] = {keyboard_ ? "Clear zone" : "Clear pad",
               [this] { setPad(0, 0); },
               ready && selectedSample(),
               "Choose a populated destination"};
    keys[3].role = SoftkeyRole::Destructive;
    keys[4] = {keyboard_ ? "New keys..." : "New drum kit...",
               [this] { newVoice(); },
               canCreate(),
               "Waiting for the audio engine"};
    keys[4].role = SoftkeyRole::Destructive;
    if (keyboard_)
        keys[5] = {
            "New drum kit...", [this] { newKit(); }, canCreate(), "Finish pending edits first"};
    // The Track changes from the header's Track chip (the Track picker) or the panel's
    // TRACK_PREV / TRACK_NEXT, as on every page; this row once had its own "Track +".
    return keys;
}
size_t UIPadMapPage::consoleState(char* out, size_t cap, size_t len) {
    if (card_picker_)
        return card_picker_->consoleState(out, cap, len);
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "assigntake", assign_sample_);
    len = AppendKvInt(out, cap, len, "mapmultiple", multiple_);
    len = AppendKvInt(out, cap, len, "mapcursor", sample_cursor_ + 1);
    len = AppendKvInt(out, cap, len, "mapselected", assignments_.Count());
    len = AppendKvInt(out, cap, len, "mapassigned", assignments_.Done());
    len = AppendKvInt(out, cap, len, "mapbatch", static_cast<int>(assignments_.Status()));
    if (keyboard_) {
        len = AppendKvInt(
            out, cap, len, "keyready", valid_ && alive_ && key_model_.Ready() && !pending_id_);
        len = AppendKvInt(out, cap, len, "keyeditable", valid_ && map_.editable);
        len = AppendKvInt(out, cap, len, "keyzone", selected_ + 1);
        len = AppendKvInt(out, cap, len, "keyfirst", (selected_ / 8) * 8 + 1);
        len = AppendKvInt(out, cap, len, "keysample", selectedSample());
        len = AppendKvInt(out, cap, len, "keydirty", key_model_.Dirty());
        len = AppendKvInt(out, cap, len, "keyerror", map_.error);
        len = AppendKvInt(out, cap, len, "keyview", static_cast<int>(view_));
        len = AppendKvInt(out, cap, len, "keypick0", choices_[0].sample);
        const char* fields[] = {"keylo", "keyhi", "vello", "velhi", "rootnote"};
        for (uint8_t i = 0; i < 5; ++i)
            len = AppendKvInt(out, cap, len, fields[i], key_model_.Value(i));
        return AppendKvText(out, cap, len, "keyname", valid_ ? map_.name : "");
    }
    len = AppendKvInt(out, cap, len, "kitready", valid_ && alive_ && !map_.busy && !pending_id_);
    len = AppendKvInt(out, cap, len, "kiteditable", valid_ && map_.editable);
    len = AppendKvInt(out, cap, len, "kitpad", selected_ + 1);
    len = AppendKvInt(out, cap, len, "kitsample", valid_ ? selectedSample() : 0);
    len = AppendKvInt(out,
                      cap,
                      len,
                      "kitchoke",
                      valid_ ? (keyboard_ ? uint8_t{0} : map_.pads[selected_].choke_group) : 0);
    len = AppendKvInt(out, cap, len, "kiterror", map_.error);
    len = AppendKvInt(out, cap, len, "kitview", static_cast<int>(view_));
    len = AppendKvInt(out, cap, len, "kitpick0", choices_[0].sample);
    return AppendKvText(out, cap, len, "kitname", valid_ ? map_.name : "");
}
bool UIPadMapPage::consoleCommand(const char* args, char* reply, size_t cap) {
    if (card_picker_)
        return card_picker_->consoleCommand(args, reply, cap);
    int a = 0;
    if (keyboard_ && args) {
        char field[16], extra;
        int value;
        if (std::sscanf(args, "%15s %d %c", field, &value, &extra) == 2 && view_ == View::Pads) {
            if (!std::strcmp(field, "ZONE") && value >= 1 && value <= 32) {
                select(static_cast<uint8_t>(value - 1), false);
                std::snprintf(reply, cap, "ok");
                return true;
            }
            const char* fields[] = {"KEYLO", "KEYHI", "VELLO", "VELHI", "ROOT"};
            for (uint8_t i = 0; i < 5; ++i)
                if (!std::strcmp(field, fields[i]) && value >= 0 && value <= 127) {
                    if (!key_model_.Set(i, value))
                        return false;
                    render();
                    UINavigator::instance().refreshSoftkeys();
                    std::snprintf(reply, cap, "ok");
                    return true;
                }
        }
    }
    if (args && std::strncmp(args, "NAME ", 5) == 0 && name_sheet_.input)
        lv_textarea_set_text(name_sheet_.input, args + 5);
    else if (!keyboard_ && args && std::sscanf(args, "CHOKE %d", &a) == 1 && a >= 0 && a <= 15 &&
             view_ == View::Pads && editable() && selectedSample())
        setPad(selectedSample(), static_cast<uint8_t>(a));
    else if (!keyboard_ && args && std::sscanf(args, "PAD %d", &a) == 1 && a >= 1 && a <= 16)
        lv_obj_send_event(pads_[a - 1].object, LV_EVENT_CLICKED, nullptr);
    else if (args && std::sscanf(args, "CHOOSE %d", &a) == 1 && view_ == View::Samples && a >= 1 &&
             a <= 8 && choices_[a - 1].sample)
        lv_obj_send_event(choices_[a - 1].object, LV_EVENT_CLICKED, nullptr);
    else
        return false;
    std::snprintf(reply, cap, "ok");
    return true;
}

bool UIPadMapPage::sendKey(VoiceKeyMapOpMessage request) {
    if (!editable() || pending_id_ || inter_mcu_send_key_map(request) != ESP_OK)
        return false;
    failed_ = false;
    key_model_.MutationSent(request.request_id);
    key_model_.Expect(request.request_id);
    pending_id_ = read_id_ = request.request_id;
    pending_at_ = requested_at_ = lv_tick_get();
    std::snprintf(message_, sizeof(message_), "Applying...");
    render();
    UINavigator::instance().refreshSoftkeys();
    return true;
}
void UIPadMapPage::adjustKey(uint8_t field, int delta) {
    if (view_ != View::Pads || !editable())
        return;
    if (key_model_.Set(field, key_model_.Value(field) + delta)) {
        failed_ = false;
        render();
        UINavigator::instance().refreshSoftkeys();
    }
}
void UIPadMapPage::applyKeys() {
    if (editable() && keyDirty())
        sendKey(key_model_.Request(nextId(), KEY_MAP_SET_RANGE));
}
void UIPadMapPage::renderKeys() {
    char buffer[192];
    std::snprintf(
        buffer, sizeof(buffer), "%u-%u of 32", (selected_ / 8) * 8 + 1, (selected_ / 8) * 8 + 8);
    labelSet(zones_range_, buffer);

    const auto& state = key_model_.Snapshot();
    for (uint8_t i = 0; i < 8; ++i) {
        const auto index = static_cast<uint8_t>((selected_ / 8) * 8 + i);
        const auto& z = state.zones[index];
        char chip[6];
        std::snprintf(chip, sizeof(chip), "Z%u", index + 1);
        labelSet(pads_[i].label, chip);
        SampleMetadata meta;
        const bool known = z.sample_id && inter_mcu_get_sample_meta(z.sample_id, &meta);
        const char* base = known ? std::strrchr(meta.name, '/') : nullptr;
        labelSet(pads_[i].label2,
                 z.sample_id ? (known ? (base ? base + 1 : meta.name) : "Sample") : "Empty");
        char lo[8], hi[8];
        noteName(z.key_lo, lo, sizeof(lo));
        noteName(z.key_hi, hi, sizeof(hi));
        std::snprintf(buffer, sizeof(buffer), "%s-%s / v%u-%u", lo, hi, z.vel_lo, z.vel_hi);
        labelSet(pads_[i].label3, buffer);

        const bool selected = selected_ == index;
        auto& cell = pads_[i];
        cardSetFocus(cell.object, selected);
        const auto bg = selected ? UI_COLOR_CARD_ALT : UI_COLOR_CARD;
        if (!lv_color_eq(lv_obj_get_style_bg_color(cell.object, LV_PART_MAIN), bg))
            lv_obj_set_style_bg_color(cell.object, bg, 0);
        chipSetActive(cell.label, selected);
        const auto fg = selected ? UI_COLOR_FG : UI_COLOR_DIMMER;
        if (!lv_color_eq(lv_obj_get_style_text_color(cell.label2, LV_PART_MAIN), fg))
            lv_obj_set_style_text_color(cell.label2, fg, 0);
    }

    std::snprintf(buffer, sizeof(buffer), "zone %u", selected_ + 1);
    labelSet(zone_map_label_, buffer);
    renderZoneMap();

    for (uint8_t i = 0; i < 5; ++i) {
        char v[8];
        if (selectedSample())
            std::snprintf(v, sizeof(v), "%u", key_model_.Value(i));
        else
            std::snprintf(v, sizeof(v), "--");
        if (std::strcmp(lv_label_get_text(key_tiles_[i].value), v)) {
            valueTileSetValue(key_tiles_[i], v);
            valueTileSetFill(key_tiles_[i], key_model_.Value(i) / 127.0f);
        }
        char nm[8] = "";
        if (selectedSample() && (i == 0 || i == 1 || i == 4))
            noteName(key_model_.Value(i), nm, sizeof(nm));
        valueTileSetDesc(key_tiles_[i], nm);
    }

    const char* message = !alive_ ? "Audio engine disconnected"
                          : !voice_id_ && !pending_id_ && !failed_ && view_ == View::Pads
                              ? "No Voice selected. New keys... creates one."
                          : view_ == View::ConfirmNew ? message_
                          : failed_                   ? message_
                          : key_model_.Conflict()     ? "Voice changed. Staged edits discarded."
                          : pending_id_               ? "Applying..."
                          : keyDirty()                ? "Staged ranges: Apply or Revert."
                          : !valid_                   ? "Reading Voice..."
                          : !map_.editable ? "Shift > New keys..., or Use Pads to switch mode."
                          : !selectedSample()
                              ? "Choose sample assigns this zone. Multiple builds a keymap."
                              : withHint(message_);
    labelSet(hint_,
             assign_sample_ && editable() && !keyDirty() && !failed_
                 ? "Select a zone, then Assign take. Existing ranges are preserved."
                 : message);
}
void UIPadMapPage::renderZoneMap() {
    if (!zone_map_area_)
        return;
    const auto& z = key_model_.Draft();
    const float xscale = static_cast<float>(kZoneMapAreaW) / 127.0f;
    const float yscale = static_cast<float>(kZoneMapAreaH) / 127.0f;
    const auto x = static_cast<int32_t>(static_cast<float>(z.key_lo) * xscale);
    const auto w = std::max(int32_t{2},
                            static_cast<int32_t>(static_cast<float>(z.key_hi - z.key_lo) * xscale));
    const auto y = static_cast<int32_t>(static_cast<float>(127 - z.vel_hi) * yscale);
    const auto h = std::max(int32_t{2},
                            static_cast<int32_t>(static_cast<float>(z.vel_hi - z.vel_lo) * yscale));
    setGeom(zone_rect_, x, y, w, h);

    const auto lineX =
        std::clamp(static_cast<int32_t>(static_cast<float>(z.root_note) * xscale) - 1,
                   int32_t{0},
                   static_cast<int32_t>(kZoneMapAreaW - 2));
    setGeom(zone_root_line_, lineX, 0, 2, kZoneMapAreaH);

    char note[8];
    noteName(z.root_note, note, sizeof(note));
    char label[24];
    std::snprintf(label, sizeof(label), "root %s", note);
    labelSet(zone_root_label_, label);
    const auto labelX = std::clamp(lineX + 8, int32_t{0}, static_cast<int32_t>(kZoneMapAreaW - 60));
    setPosIfChanged(zone_root_label_, labelX, 8);
}
// Process acts on the selected zone's sample; Sample -> Process opens on the same zone.
void UIPadMapPage::openProcess() {
    setSampleProcessZone(selected_);
    UINavigator::instance().push(createSampleProcessPage(voice_slot_, voice_id_, selected_));
}
std::shared_ptr<UIPage> createSampleMapPage() {
    return std::make_shared<UIPadMapPage>(true, 0, true);
}
std::shared_ptr<UIPage> createKeyMapPage() {
    return std::make_shared<UIPadMapPage>(true);
}
std::shared_ptr<UIPage> createSampleAssignmentPage(uint16_t sample) {
    return std::make_shared<UIPadMapPage>(true, sample, true);
}
std::shared_ptr<UIPage> createPadMapPage() {
    return std::make_shared<UIPadMapPage>();
}
}  // namespace wavex_ui
