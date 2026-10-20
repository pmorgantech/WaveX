#include "ui/ui_sequencer_page.h"

#include "../components/ui_controls.h"
#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/mixer_solo.h"
#include "ui/parameter_lock_model.h"
#include "ui/track_kind.h"
#include "ui/ui_navigator.h"
#include "ui/ui_notes_page.h"
#include "ui/ui_pattern_slots_page.h"

#if WAVEX_UI_LATENCY_PROFILE_ENABLED
#include "esp_timer.h"
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {
constexpr const char* kScales[] = {"1/32", "1/16", "1/8", "1/4", "1/16T", "1/8T"};
constexpr const char* kBadges[4] = {"E1", "E2", "E3", "E4"};
constexpr const char* kStepChips[4] = {"1-16", "17-32", "33-48", "49-64"};
// Owned by the serialized UI domain; survives page recreation.
uint32_t s_read_id = 0;
uint32_t s_pad_read_id = 0;

// Layout: a 100-110 px row of seven parameter cards, a 4x16 step grid filling
// the rest of the content area, and a one-line hint - see docs/roadmap.md's
// UI v2 pass for the mock this mirrors. Step-window paging is softkey 1 (it
// was the header tab strip, which is the mode's now).
constexpr int kPad = UI_PAGE_PAD;
constexpr int kGutterWide = UI_GUTTER_WIDE;
constexpr int kCardGap = UI_GUTTER;
constexpr int kTileRowH = 104;
constexpr int kDetailW = (UI_CONTENT_WIDTH - 2 * kPad - 6 * kCardGap) / 7;
constexpr int kRowLabelW = 170;
constexpr int kGridY = kPad + kTileRowH + kGutterWide;
constexpr int kGridX = kPad + kRowLabelW + kGutterWide;
constexpr int kGridRowH = 111;
constexpr int kGridRowGap = 8;
constexpr int kStepGap = 6;
constexpr int kGridAreaW = UI_CONTENT_WIDTH - 2 * kPad - kRowLabelW - kGutterWide;
constexpr int kCellW = (kGridAreaW - (15 * kStepGap + 3 * kStepGap)) / 16;

int stepX(uint8_t col) {
    int x = kGridX;
    for (uint8_t c = 1; c <= col; ++c) {
        x += kCellW + kStepGap;
        if (c % 4 == 0)
            x += kStepGap;  // extra gap after every fourth step
    }
    return x;
}
int rowY(uint8_t row) {
    return kGridY + row * (kGridRowH + kGridRowGap);
}
// 1 chip when the pattern is 16 steps or fewer, up to 4 for the full 64;
// never zero, so the active step always has a chip to sit in.
uint32_t stepChipCount(uint16_t length) {
    if (length <= 16)
        return 1;
    if (length <= 32)
        return 2;
    if (length <= 48)
        return 3;
    return 4;
}

// Shared static styles for the step grid, defined once. `base` is the
// permanent foundation added at cell creation and never removed; the fill
// styles are mutually-exclusive overlays switched with add/remove_style so a
// state change costs one style swap rather than several property writes.
// `border_focus`/`border_selected` are a second, independent overlay slot
// (playhead-or-held vs. the plain cursor) that never shares a property with
// the fill styles, so add-order between fill and border never matters.
struct CellStyles {
    lv_style_t base;
    lv_style_t fill_alt;         // inactive, odd 4-group
    lv_style_t fill_active;      // on, selected row
    lv_style_t fill_active_dim;  // on, other row
    lv_style_t border_focus;     // playhead or held: 2px UI_COLOR_FG
    lv_style_t border_selected;  // the cursor step, when not playhead/held: 2px UI_COLOR_DIM
    lv_style_t disabled;         // past the Track length (LV_STATE_DISABLED)
};
const CellStyles& cellStyles() {
    static CellStyles s;
    static bool ready = false;
    if (ready)
        return s;
    lv_style_init(&s.base);
    lv_style_set_radius(&s.base, 10);
    lv_style_set_border_width(&s.base, 0);
    lv_style_set_outline_width(&s.base, 0);
    lv_style_set_shadow_width(&s.base, 0);
    lv_style_set_pad_all(&s.base, 0);
    lv_style_set_bg_opa(&s.base, LV_OPA_COVER);
    lv_style_set_bg_color(&s.base, UI_COLOR_CARD);
    lv_style_set_text_color(&s.base, UI_COLOR_DIM);

    lv_style_init(&s.fill_alt);
    lv_style_set_bg_color(&s.fill_alt, UI_COLOR_CARD_ALT);

    lv_style_init(&s.fill_active);
    lv_style_set_bg_color(&s.fill_active, UI_COLOR_ACCENT);
    lv_style_set_text_color(&s.fill_active, UI_COLOR_ACCENT_FG);

    lv_style_init(&s.fill_active_dim);
    lv_style_set_bg_color(&s.fill_active_dim, UI_COLOR_DIM);
    lv_style_set_text_color(&s.fill_active_dim, UI_COLOR_ACCENT_FG);

    lv_style_init(&s.border_focus);
    lv_style_set_border_width(&s.border_focus, UI_BORDER_WIDTH_FOCUS);
    lv_style_set_border_color(&s.border_focus, UI_COLOR_FG);

    lv_style_init(&s.border_selected);
    lv_style_set_border_width(&s.border_selected, UI_BORDER_WIDTH_FOCUS);
    lv_style_set_border_color(&s.border_selected, UI_COLOR_DIM);

    lv_style_init(&s.disabled);
    lv_style_set_opa(&s.disabled, LV_OPA_60);

    ready = true;
    return s;
}

// render()'s cell flags that change what drawCell() paints.
constexpr uint32_t kCellOn = 2u, kCellLocked = 32u;

// A step cell paints its own number (bottom-left) and parameter-lock dot
// (8 px, top-right) rather than carrying a label and a dot object: two
// fewer objects per cell takes 128 objects off the page, which costs ~1 ms
// a cell to build and lay out. Placed in the content area, as the child
// objects were, so a focus border moves them the same way.
void drawCell(lv_event_t* event, lv_obj_t* button, uint8_t number, uint32_t flags) {
    lv_area_t area;
    lv_obj_get_content_coords(button, &area);
    char text[4];
    std::snprintf(text, sizeof(text), "%02u", number);
    lv_draw_label_dsc_t label;
    lv_draw_label_dsc_init(&label);
    label.font = UI_FONT_MONO_MICRO;
    label.color = lv_obj_get_style_text_color(button, LV_PART_MAIN);
    label.text = text;
    label.text_local = 1;
    const int32_t bottom = area.y2 - 4;
    const lv_area_t at = {
        area.x1 + 6, bottom - lv_font_get_line_height(label.font) + 1, area.x2, bottom};
    lv_layer_t* layer = lv_event_get_layer(event);
    lv_draw_label(layer, &label, &at);
    if (!(flags & kCellLocked))
        return;
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.radius = 4;
    dot.bg_opa = LV_OPA_COVER;
    dot.bg_color = (flags & kCellOn) ? UI_COLOR_ACCENT_FG : UI_COLOR_FG;
    const lv_area_t dot_area = {area.x2 - 11, area.y1 + 4, area.x2 - 4, area.y1 + 11};
    lv_draw_rect(layer, &dot, &dot_area);
}

void text(lv_obj_t* label, const char* value) {
    if (label && std::strcmp(lv_label_get_text(label), value) != 0)
        lv_label_set_text(label, value);
}
void tileText(ValueTile& tile, const char* value) {
    if (tile.value && std::strcmp(lv_label_get_text(tile.value), value) != 0)
        valueTileSetValue(tile, value);
}
}  // namespace

void UISequencerPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // (1) Row of seven parameter cards: TEMPO/SWING/LENGTH/SCALE/VELOCITY/
    // PROBABILITY/NOTE in normal mode, or the four lock slots plus LOCK SLOT/
    // PARAMETER/VALUE while locks_mode_ is active - same seven tiles, just
    // relabeled (see render()/renderLocks()). Only the first four are bound
    // to a physical encoder (E1-E4), so only they carry a badge; all seven
    // stay touch-adjustable via valueTileSetOnAdjust.
    const char* names[] = {"TEMPO", "SWING", "LENGTH", "SCALE", "VELOCITY", "PROBABILITY", "NOTE"};
    const char* units[] = {"BPM", "%", "steps", " ", " ", "%", "MIDI"};
    for (uint8_t i = 0; i < 7; ++i) {
        const int x = kPad + i * (kDetailW + kCardGap);
        tiles_[i] = valueTileCreate(root_, x, kPad, kDetailW, kTileRowH, names[i], units[i]);
        if (i < 4)
            valueTileSetBadge(tiles_[i], kBadges[i]);
        valueTileSetOnAdjust(tiles_[i], [this, i](int delta) { adjust(i, delta); });
    }

    // (2) 4x16 step grid: a 170 px label card per row, plus sixteen step
    // cells with a 6 px gap (12 px after every fourth step). Each cell is
    // born as render() draws a cell with no data yet (flags 0) on the step
    // window() opens below, so the first render() restyles only what differs
    // instead of all 64 cells (~60 ms on entry).
    const CellStyles& cs = cellStyles();
    const uint8_t first_step = static_cast<uint8_t>((selected_step_ / 16) * 16);
    for (uint8_t row = 0; row < 4; ++row) {
        const int y = rowY(row);
        auto* label_card = lv_button_create(root_);
        row_buttons_[row] = label_card;
        drawn_rows_[row] = 0xff;
        lv_obj_remove_style_all(label_card);
        lv_obj_remove_flag(label_card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(label_card, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(label_card, UI_COLOR_CARD, 0);
        lv_obj_set_style_radius(label_card, UI_RADIUS_CARD, 0);
        lv_obj_set_style_border_side(label_card, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(label_card, 6, 0);
        lv_obj_set_style_border_color(label_card, UI_COLOR_DIMMER, 0);
        lv_obj_set_pos(label_card, kPad, y);
        lv_obj_set_size(label_card, kRowLabelW, kGridRowH);

        // Two labels, not one two-line label: the name and the voice
        // line read at different weights (UI_COLOR_FG vs UI_COLOR_DIM), and a
        // single lv_label can only carry one text colour.
        const int label_w = kRowLabelW - UI_PADDING_MEDIUM - 6 - UI_PADDING_SMALL;
        row_labels_[row] = lv_label_create(label_card);
        lv_obj_set_width(row_labels_[row], label_w);
        lv_obj_set_style_text_font(row_labels_[row], UI_FONT_SMALL, 0);
        lv_obj_set_style_text_color(row_labels_[row], UI_COLOR_FG, 0);
        lv_obj_set_style_text_align(row_labels_[row], LV_TEXT_ALIGN_LEFT, 0);
        lv_label_set_long_mode(row_labels_[row], LV_LABEL_LONG_DOT);
        lv_obj_align(row_labels_[row], LV_ALIGN_LEFT_MID, UI_PADDING_MEDIUM + 6, -12);

        row_details_[row] = lv_label_create(label_card);
        lv_obj_set_width(row_details_[row], label_w);
        lv_obj_set_style_text_font(row_details_[row], UI_FONT_SMALL, 0);
        lv_obj_set_style_text_color(row_details_[row], UI_COLOR_DIM, 0);
        lv_obj_set_style_text_align(row_details_[row], LV_TEXT_ALIGN_LEFT, 0);
        lv_label_set_long_mode(row_details_[row], LV_LABEL_LONG_DOT);
        lv_obj_align(row_details_[row], LV_ALIGN_LEFT_MID, UI_PADDING_MEDIUM + 6, 12);
        row_context_[row].owner = this;
        row_context_[row].row = row;
        lv_obj_add_event_cb(label_card, rowEvent, LV_EVENT_CLICKED, &row_context_[row]);

        for (uint8_t col = 0; col < 16; ++col) {
            auto& cell = cells_[row][col];
            cell.owner = this;
            cell.row = row;
            cell.column = col;
            cell.button = lv_button_create(root_);
            // Flat grid cell: shared static styles only, no per-object
            // shadow/transition baggage.
            lv_obj_remove_style_all(cell.button);
            lv_obj_remove_flag(cell.button, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_style(cell.button, &cs.base, 0);
            lv_obj_add_style(cell.button, &cs.disabled, LV_STATE_DISABLED);
            lv_obj_add_state(cell.button, LV_STATE_DISABLED);
            const uint8_t group_alt = (col / 4) % 2;
            if (group_alt)
                lv_obj_add_style(cell.button, &cs.fill_alt, 0);
            cell.drawn = 0;
            cell.fill_kind = group_alt;
            cell.border_kind = 0;
            cell.dimmed = false;
            cell.number = static_cast<uint8_t>(first_step + col + 1);
            lv_obj_set_pos(cell.button, stepX(col), y);
            lv_obj_set_size(cell.button, kCellW, kGridRowH);

            lv_obj_add_event_cb(cell.button, cellEvent, LV_EVENT_ALL, &cell);
        }
    }

    // (3) Hint line.
    hint_ = hintCreate(root_);

    drawn_lock_slot_ = 0xff;
    settings_.valid = 0;
    kit_view_ = false;
    pad_velocity_valid_ = false;
    pad_request_id_ = 0;
    link_alive_ = inter_mcu_backend_link_alive();
    window(static_cast<uint8_t>((getCurrentTrack() / 4) * 4),
           static_cast<uint8_t>((selected_step_ / 16) * 16));
    inter_mcu_request_track_binding(0xFF);
    binding_read_at_ = lv_tick_get();
    refreshKind();
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    lv_display_add_event_cb(lv_obj_get_display(root_), refreshEvent, LV_EVENT_ALL, this);
#endif
    timer_ = lv_timer_create(timerEvent, 16, this);
    service();
}

void UISequencerPage::onExit() {
    held_cell_ = nullptr;
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    if (root_)
        lv_display_remove_event_cb_with_user_data(lv_obj_get_display(root_), refreshEvent, this);
#endif
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    if (root_) {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    for (auto& row: cells_)
        for (auto& cell: row)
            cell = Cell{};
    for (auto& tile: tiles_)
        tile = ValueTile{};
    for (auto& label: row_labels_)
        label = nullptr;
    for (auto& label: row_details_)
        label = nullptr;
    for (auto& button: row_buttons_)
        button = nullptr;
    hint_ = nullptr;
    drawn_step_chip_count_ = drawn_step_chip_active_ = 0xff;
    model_.Invalidate();
    clear_armed_ = false;
    // Navigation does not stop an ongoing pattern.
}

uint8_t UISequencerPage::selectedRow() const {
    return static_cast<uint8_t>(getCurrentTrack() - model_.FirstTrack());
}
bool UISequencerPage::editable() const {
    return link_alive_ && model_.Ready(selectedRow()) && selected_step_ < settings_.length;
}
bool UISequencerPage::valueStep(SequencerGridModel::Step& step) const {
    return link_alive_ && settings_.valid && selected_step_ < settings_.length &&
           model_.CopyStepForEdit(selectedRow(), selected_step_ % 16, step);
}
void UISequencerPage::requestRow(uint8_t row) {
    if (!link_alive_ || row >= 4)
        return;
    if (++s_read_id == 0)
        ++s_read_id;
    const auto request = model_.BeginRead(s_read_id, row);
    next_row_ = row;
    requested_at_ = lv_tick_get();
    inter_mcu_request_seq_slot_page(request);  // timeout path retries a fresh id
}
void UISequencerPage::window(uint8_t track, uint8_t step) {
    if (!model_.SetWindow(track, step))
        return;
    clear_armed_ = false;
    next_row_ = 0;
    requested_at_ = lv_tick_get();
    requestRow(0);
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UISequencerPage::focus(uint8_t track, uint8_t step) {
    if (track >= SEQ_TRACK_COUNT || step >= SEQ_MAX_STEPS)
        return;
    const bool moved = getCurrentTrack() != track || selected_step_ != step;
    if (moved) {
        held_cell_ = nullptr;
        model_.DiscardPreview();
        pad_velocity_valid_ = false;
    }
    setCurrentTrack(track);
    selected_step_ = step;
    refreshKind();
    if (moved && kit_view_)
        requestPadVelocities();
    const uint8_t first_track = static_cast<uint8_t>((track / 4) * 4);
    const uint8_t first_step = static_cast<uint8_t>((step / 16) * 16);
    if (model_.FirstTrack() != first_track || model_.FirstStep() != first_step)
        window(first_track, first_step);
    clear_armed_ = false;
    render();
    UINavigator::instance().refreshSoftkeys();
    UINavigator::instance().refreshContext();
}
void UISequencerPage::onTrackChanged() {
    held_cell_ = nullptr;
    focus(getCurrentTrack(), selected_step_);
}

bool UISequencerPage::holding() const {
    return held_cell_ && held_epoch_ == model_.Epoch() && held_track_ == getCurrentTrack() &&
           held_step_ == selected_step_;
}
void UISequencerPage::service() {
    if (held_cell_ && !holding())
        held_cell_ = nullptr;
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != link_alive_) {
        link_alive_ = alive;
        model_.Invalidate();
        held_cell_ = nullptr;
        settings_.valid = 0;
        if (alive) {
            requestRow(0);
            ProjectOpMessage project;
            if (++s_read_id == 0)
                ++s_read_id;
            project.request_id = s_read_id;
            inter_mcu_send_project_op(project);  // read completion; never replay a stale Solo mask
        }
        UINavigator::instance().refreshSoftkeys();
    }
    if (alive) {
        SeqSlotPageMessage snapshot;
        const auto& page = snapshot.page;
        const bool was_ready = model_.AllReady();
        if (inter_mcu_get_seq_slot_page(&snapshot) && model_.AcceptScoped(snapshot)) {
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
            if (latency_.sent_us && !latency_.accepted_us &&
                page.request_id == latency_.request_id &&
                page.steps[latency_.column].on == latency_.expected_on)
                latency_.accepted_us = esp_timer_get_time();
#endif
            if (held_cell_ && (held_epoch_ != model_.Epoch() || model_.ReadOnly()))
                held_cell_ = nullptr;
            settings_ = page;
            next_row_ = static_cast<uint8_t>((page.track - model_.FirstTrack() + 1) % 4);
            if (was_ready != model_.AllReady())
                UINavigator::instance().refreshSoftkeys();
        }
        SeqPlayheadMessage head;
        if (inter_mcu_get_seq_playhead(&head) && head.step < SEQ_MAX_STEPS && head.playing <= 1) {
            const bool changed = head.playing != playhead_.playing;
            playhead_ = head;
            if (changed) {
                UINavigator::instance().refreshSoftkeys();
                UINavigator::instance().refreshContext();
            }
        }
        const auto elapsed = static_cast<uint32_t>(lv_tick_get() - requested_at_);
        if ((!model_.Waiting() && elapsed >= 80) || elapsed >= 600)
            requestRow(next_row_);
        // A Voice change on the Track is not pushed to the page, so ask again.
        if (static_cast<uint32_t>(lv_tick_get() - binding_read_at_) >= 1500) {
            binding_read_at_ = lv_tick_get();
            inter_mcu_request_track_binding(getCurrentTrack());
        }
        servicePadVelocities();
    }
    render();
}

bool UISequencerPage::refreshKind() {
    const bool kit = trackIsKit(getCurrentTrack());
    if (kit == kit_view_)
        return false;
    kit_view_ = kit;
    held_cell_ = nullptr;
    pad_velocity_valid_ = false;
    for (auto& row: cells_)
        for (auto& cell: row)
            cell.drawn = UINT32_MAX;
    for (auto& flags: drawn_rows_)
        flags = 0xff;
    if (kit)
        requestPadVelocities();
    UINavigator::instance().refreshSoftkeys();
    return true;
}
uint8_t UISequencerPage::cursorRow() const {
    return kit_view_ ? static_cast<uint8_t>(selected_pad_ % 4) : selectedRow();
}
uint8_t UISequencerPage::rowTrack(uint8_t row) const {
    return kit_view_ ? getCurrentTrack() : static_cast<uint8_t>(model_.FirstTrack() + row);
}
uint8_t UISequencerPage::rowData(uint8_t row) const {
    return kit_view_ ? selectedRow() : row;
}
bool UISequencerPage::cellOn(uint8_t row, uint8_t column) const {
    const uint8_t data = rowData(row);
    if (data >= 4 || !link_alive_ || !model_.HasSnapshot(data))
        return false;
    const auto& step = model_.Row(data).steps[column];
    return kit_view_ ? ((step.pad_mask >> padOf(row)) & 1u) != 0 : step.on != 0;
}
void UISequencerPage::requestPadVelocities() {
    if (!link_alive_ || !kit_view_)
        return;
    if (++s_pad_read_id == 0)
        ++s_pad_read_id;
    if (inter_mcu_request_seq_notes({s_pad_read_id, getCurrentTrack(), selected_step_, 0}) ==
        ESP_OK)
        pad_request_id_ = s_pad_read_id;
    pad_read_at_ = lv_tick_get();
}
void UISequencerPage::servicePadVelocities() {
    if (!kit_view_)
        return;
    SeqNotesMessage reply;
    if (pad_request_id_ && inter_mcu_get_seq_notes(&reply) && IsValidSeqNotes(reply) &&
        reply.request_id == pad_request_id_ && reply.track == getCurrentTrack() &&
        reply.step == selected_step_ && (!model_.Epoch() || reply.epoch == model_.Epoch())) {
        std::memcpy(pad_velocity_, reply.pad_velocity, sizeof(pad_velocity_));
        pad_velocity_mask_ = reply.pad_mask;
        pad_velocity_valid_ = true;
        pad_request_id_ = 0;
    }
    // The step can change under a recording Track, so keep the cache fresh.
    if (static_cast<uint32_t>(lv_tick_get() - pad_read_at_) >= 500)
        requestPadVelocities();
}
bool UISequencerPage::padVelocity(uint8_t pad, uint8_t& velocity) const {
    if (!pad_velocity_valid_ || pad >= 16 || !((pad_velocity_mask_ >> pad) & 1u))
        return false;
    velocity = pad_velocity_[pad];
    return velocity != 0;
}

// kind: 0 = base only (inactive, even group), 1 = fill_alt (inactive, odd
// group), 2 = fill_active (on, selected row), 3 = fill_active_dim (on, other
// row). Only ever touches the object when the resolved kind actually changes.
void UISequencerPage::setCellKind(Cell& cell, uint8_t kind) {
    if (cell.fill_kind == kind)
        return;
    const CellStyles& cs = cellStyles();
    const lv_style_t* const overlays[4] = {
        nullptr, &cs.fill_alt, &cs.fill_active, &cs.fill_active_dim};
    if (cell.fill_kind != 0xff && overlays[cell.fill_kind])
        lv_obj_remove_style(cell.button, overlays[cell.fill_kind], 0);
    if (overlays[kind])
        lv_obj_add_style(cell.button, overlays[kind], 0);
    cell.fill_kind = kind;
}

// kind: 0 none, 1 playhead/held (FG), 2 selected cursor (DIM). Mutually
// exclusive with each other, independent of setCellKind()'s fill overlay.
void UISequencerPage::setCellBorderKind(Cell& cell, uint8_t kind) {
    if (cell.border_kind == kind)
        return;
    const CellStyles& cs = cellStyles();
    const lv_style_t* const overlays[3] = {nullptr, &cs.border_focus, &cs.border_selected};
    if (cell.border_kind != 0xff && cell.border_kind < 3 && overlays[cell.border_kind])
        lv_obj_remove_style(cell.button, overlays[cell.border_kind], 0);
    if (kind < 3 && overlays[kind])
        lv_obj_add_style(cell.button, overlays[kind], 0);
    cell.border_kind = kind;
}

void UISequencerPage::render() {
    if (!root_)
        return;
    char value[192];
    const bool midi = settings_.clock_source == SEQ_CLOCK_MIDI;
    const auto bpm = midi ? playhead_.measured_bpm_x100 : settings_.tempo_bpm_x100;
    if (!locks_mode_) {
        std::snprintf(value, sizeof(value), "%u.%02u", bpm / 100, bpm % 100);
        tileText(tiles_[0], value);
        std::snprintf(value, sizeof(value), "%u", settings_.swing);
        tileText(tiles_[1], value);
        std::snprintf(value, sizeof(value), "%u", settings_.length);
        tileText(tiles_[2], value);
        tileText(tiles_[3], settings_.scale < 6 ? kScales[settings_.scale] : "--");
        if (!settings_.valid)
            for (uint8_t i = 0; i < 4; ++i)
                tileText(tiles_[i], "--");
    }
    refreshKind();
    const bool kit = kit_view_;
    for (uint8_t row = 0; row < 4; ++row) {
        // Melodic view: one Track per row. Kit view: one pad per row, all of
        // them steps of the focused Track (the model row it was read into).
        const uint8_t track = rowTrack(row);
        const uint8_t data = rowData(row);
        const uint8_t pad = padOf(row);
        const bool data_ok = data < 4;
        if (kit) {
            std::snprintf(value, sizeof(value), "Pad %u", pad + 1);
            text(row_labels_[row], value);
            std::snprintf(value, sizeof(value), "Note %u", VOICE_PAD_FIRST_NOTE + pad);
            text(row_details_[row], value);
        } else {
            TrackBindingMessage binding;
            const bool bound = inter_mcu_get_track_binding(track, &binding);
            std::snprintf(value,
                          sizeof(value),
                          "Track %u%s",
                          trackDisplayNumber(track),
                          soloed(track)                                         ? " / SOLO"
                          : model_.HasSnapshot(row) && !model_.Row(row).enabled ? " / MUTE"
                                                                                : "");
            text(row_labels_[row], value);
            text(row_details_[row], bound && binding.name[0] ? binding.name : "Empty");
        }
        // Row state: the label rail lights accent when this row is selected;
        // the name is UI_COLOR_FG and the voice line UI_COLOR_DIM on the
        // shared card fill, always fully opaque, so both stay legible on the
        // panel. A muted row (its own mute, or another Track soloed) dims
        // only the two labels to LV_OPA_50 rather than the whole card, so the
        // card fill and rail keep reading at full strength. Solo/mute
        // themselves stay legible via the " / SOLO"/" / MUTE" text above, not
        // a second accent colour, per the restrained-colour rule. In kit view
        // the rail marks the cursor pad and mute/solo dim the whole Track.
        const bool selected_row = kit ? pad == selected_pad_ : getCurrentTrack() == track;
        const bool solo_here = soloed(track);
        const bool row_muted = data_ok && model_.HasSnapshot(data) && !model_.Row(data).enabled;
        const bool dim = row_muted || (soloActive() && !solo_here);
        const uint8_t row_flags = (selected_row ? 1u : 0u) | (dim ? 2u : 0u) | (kit ? 4u : 0u);
        if (drawn_rows_[row] != row_flags) {
            lv_obj_set_style_border_color(
                row_buttons_[row], selected_row ? UI_COLOR_ACCENT : UI_COLOR_DIMMER, 0);
            const auto label_opa = dim ? LV_OPA_50 : LV_OPA_COVER;
            lv_obj_set_style_opa(row_labels_[row], label_opa, 0);
            lv_obj_set_style_opa(row_details_[row], label_opa, 0);
            drawn_rows_[row] = row_flags;
        }
        for (uint8_t col = 0; col < 16; ++col) {
            auto& cell = cells_[row][col];
            const uint8_t step = model_.FirstStep() + col;
            const bool ready = link_alive_ && data_ok && model_.HasSnapshot(data);
            const bool enabled = ready && step < model_.Row(data).length;
            const bool on = ready && cellOn(row, col);
            const bool head = link_alive_ && playhead_.playing && playhead_.step == step;
            const bool held = held_cell_ == &cell;
            // The cursor: the step velocity/probability/note edits apply to
            // when nothing is held. Distinct from selected_row (every step in
            // the current Track) and drawn with UI_COLOR_DIM rather than the
            // FG playhead/held border, so the two never look the same.
            const bool selected = selected_row && step == selected_step_;
            bool locked = false;
            if (ready && (!kit || selected_row))  // locks belong to the step, not a pad
                for (const auto& lock: model_.Row(data).steps[col].locks)
                    locked |= lock.parameter != 0;
            const uint32_t flags = (enabled ? 1u : 0u) | (on ? kCellOn : 0u) |
                                   (selected_row ? 4u : 0u) | (head ? 8u : 0u) | (held ? 16u : 0u) |
                                   (locked ? kCellLocked : 0u) | (dim ? 64u : 0u) |
                                   (selected ? 128u : 0u);
            if (flags != cell.drawn) {
                if (enabled)
                    lv_obj_remove_state(cell.button, LV_STATE_DISABLED);
                else
                    lv_obj_add_state(cell.button, LV_STATE_DISABLED);
                const uint8_t group_alt = (col / 4) % 2;
                setCellKind(cell, !on ? group_alt : (selected_row ? 2 : 3));
                setCellBorderKind(cell, (head || held) ? 1 : (selected ? 2 : 0));
                if ((flags ^ cell.drawn) & (kCellOn | kCellLocked))
                    lv_obj_invalidate(cell.button);  // the dot drawCell() paints
                if (cell.dimmed != dim) {
                    lv_obj_set_style_opa(cell.button, dim ? LV_OPA_50 : LV_OPA_COVER, 0);
                    cell.dimmed = dim;
                }
                cell.drawn = flags;
            }
            if (cell.number != step + 1) {
                cell.number = static_cast<uint8_t>(step + 1);
                lv_obj_invalidate(cell.button);
            }
        }
    }
    char hint[128];
    if (locks_mode_)
        renderLocks();
    else {
        const char* labels[] = {
            "TEMPO", "SWING", "LENGTH", "SCALE", "VELOCITY", "PROBABILITY", kit ? "PAD" : "NOTE"};
        const char* units[] = {"BPM", "%", "steps", "", "", "%"};
        for (uint8_t i = 0; i < 7; ++i) {
            text(tiles_[i].label, labels[i]);
            if (i < 6)
                text(tiles_[i].unit, i == 0 && midi ? "BPM MIDI" : units[i]);
        }
        valueTileSetFill(tiles_[0],
                         settings_.valid ? static_cast<float>(bpm - 2000) / (30000 - 2000) : 0.0f);
        valueTileSetFill(tiles_[1],
                         settings_.valid ? static_cast<float>(settings_.swing - 50) / 25.0f : 0.0f);
        valueTileSetFill(tiles_[2],
                         settings_.valid ? static_cast<float>(settings_.length - 1) / 63.0f : 0.0f);
        valueTileSetFill(tiles_[3],
                         settings_.valid ? static_cast<float>(settings_.scale) / 5.0f : 0.0f);

        SequencerGridModel::Step step;
        bool have_step = valueStep(step);
        if (!have_step && link_alive_ && model_.HasSnapshot(selectedRow()) &&
            selected_step_ < model_.Row(selectedRow()).length) {
            step = model_.Row(selectedRow()).steps[selected_step_ % 16];
            have_step = true;
        }
        if (have_step) {
            // VELOCITY: in kit view the selected cell's pad velocity when the
            // pad is on, otherwise the velocity a newly added pad starts with.
            uint8_t shown = step.velocity;
            bool known = true;
            const char* velocity_unit = "";
            char pad_unit[16];
            if (kit) {
                if ((step.pad_mask >> selected_pad_) & 1u) {
                    known = padVelocity(selected_pad_, shown);
                    std::snprintf(pad_unit, sizeof(pad_unit), "Pad %u", selected_pad_ + 1);
                    velocity_unit = pad_unit;
                } else
                    velocity_unit = "new hits";
            }
            char velocity_text[16];
            if (known)
                std::snprintf(velocity_text, sizeof(velocity_text), "%u", shown);
            else
                std::snprintf(velocity_text, sizeof(velocity_text), "--");
            tileText(tiles_[4], velocity_text);
            text(tiles_[4].unit, velocity_unit);
            valueTileSetFill(tiles_[4], known ? static_cast<float>(shown - 1) / 126.0f : 0.0f);
            std::snprintf(value, sizeof(value), "%u", step.probability);
            tileText(tiles_[5], value);
            valueTileSetFill(tiles_[5], static_cast<float>(step.probability) / 100.0f);
            if (kit) {
                std::snprintf(value, sizeof(value), "%u", selected_pad_ + 1);
                tileText(tiles_[6], value);
                std::snprintf(
                    value, sizeof(value), "Note %u", VOICE_PAD_FIRST_NOTE + selected_pad_);
                text(tiles_[6].unit, value);
                valueTileSetFill(tiles_[6], static_cast<float>(selected_pad_) / 15.0f);
            } else {
                // A melodic step has no single note: its lanes live on the Notes page.
                tileText(tiles_[6], "--");
                text(tiles_[6].unit, "Notes");
                valueTileSetFill(tiles_[6], 0.0f);
            }
        } else {
            tileText(tiles_[4], "--");
            tileText(tiles_[5], "--");
            tileText(tiles_[6], "--");
            text(tiles_[4].unit, "");
            text(tiles_[6].unit, kit ? "" : "Notes");
            valueTileSetFill(tiles_[4], 0.0f);
            valueTileSetFill(tiles_[5], 0.0f);
            valueTileSetFill(tiles_[6], 0.0f);
        }

        const char* detail = !link_alive_         ? "Audio engine disconnected"
                             : clear_armed_       ? "Confirm clear?"
                             : model_.ReadOnly()  ? "Stop Song to edit"
                             : !model_.AllReady() ? "Reading pattern..."
                             : midi               ? (playhead_.sync_state == 2   ? "Clock locked"
                                                     : playhead_.sync_state == 3 ? "Freewheel"
                                                     : playhead_.sync_state == 1 ? "Acquiring clock"
                                                                                 : "Waiting for clock")
                                                  : "Internal clock";
        if (kit)
            std::snprintf(hint,
                          sizeof(hint),
                          "Track %u / Pad %u / Step %02u - %s",
                          trackDisplayNumber(getCurrentTrack()),
                          selected_pad_ + 1,
                          selected_step_ + 1,
                          detail);
        else
            std::snprintf(hint,
                          sizeof(hint),
                          "Track %u / Step %02u - %s",
                          trackDisplayNumber(getCurrentTrack()),
                          selected_step_ + 1,
                          detail);
        text(hint_, hint);
    }
    syncStepChips();
    char context[sizeof(context_)];
    // The step window used to be spelled out here ("Steps 1-16"), but the
    // header tab strip now shows it as a chip beside this line, and the two
    // together overflowed the header width. Pattern/tempo/clock/status still
    // fit comfortably without it.
    std::snprintf(context,
                  sizeof(context),
                  "Pattern %u / %u.%02u BPM %s / %s",
                  model_.PatternSlot() + 1,
                  bpm / 100,
                  bpm % 100,
                  midi ? "MIDI" : "INT",
                  !link_alive_        ? "Disconnected"
                  : playhead_.playing ? "Playing"
                                      : "Stopped");
    if (std::strcmp(context, context_) != 0) {
        std::snprintf(context_, sizeof(context_), "%s", context);
        UINavigator::instance().refreshContext();
    }
}

// Redraws the softkeys when the step window or the pattern length changed, however the
// change happened - the Steps softkey, paging via FOCUS/onInput crossing a window
// boundary, or a fresh length reading back from the backend. The window softkey names the
// window showing ("Steps 17-32"), so it is stale the moment either moves; the drawn_*
// gate keeps an unchanged tick from touching the bar.
void UISequencerPage::syncStepChips() {
    const uint32_t count = stepChipCount(settings_.valid ? settings_.length : 64);
    const uint32_t active = model_.FirstStep() / 16;
    if (count != drawn_step_chip_count_ || active != drawn_step_chip_active_) {
        drawn_step_chip_count_ = static_cast<uint8_t>(count);
        drawn_step_chip_active_ = static_cast<uint8_t>(active);
        UINavigator::instance().refreshSoftkeys();
    }
}
void UISequencerPage::onStepChip(void* user, uint32_t index) {
    auto& page = *static_cast<UISequencerPage*>(user);
    // Preserve the within-window offset, exactly like the old Steps -/Steps +
    // softkeys (focus(selected_step_ +/- 16)) did.
    page.focus(getCurrentTrack(), static_cast<uint8_t>(index * 16 + (page.selected_step_ % 16)));
}

bool UISequencerPage::edit(const SeqPatternOpMessage& message) {
    if (!link_alive_)
        return false;
    if (inter_mcu_send_seq_slot_edit(model_.ScopedEdit(message)) != ESP_OK)
        return false;
    const uint8_t row = static_cast<uint8_t>(message.track - model_.FirstTrack());
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    const bool measured = latency_.pressed_us && !latency_.sent_us &&
                          message.op == SEQ_OP_SET_STEP && row == latency_.row &&
                          message.step == model_.FirstStep() + latency_.column;
    if (measured) {
        latency_.sent_us = esp_timer_get_time();
        latency_.expected_on = message.arg_u8 != 0;
    }
#endif
    if (message.op == SEQ_OP_PATTERN_LENGTH || message.op == SEQ_OP_PATTERN_SCALE ||
        message.op == SEQ_OP_PATTERN_SWING) {
        model_.Invalidate();
        requestRow(0);
    } else {
        model_.InvalidateRow(row);
        requestRow(row);
    }
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    if (measured)
        latency_.request_id = s_read_id;
#endif
    render();
    UINavigator::instance().refreshSoftkeys();
    return true;
}

// Kit view: the cell is (pad, step) of the focused Track. A new hit takes the
// step's default velocity; touching a lit cell removes just that pad.
void UISequencerPage::togglePad(uint8_t row, uint8_t column) {
    const uint8_t data = rowData(row);
    if (row >= 4 || column >= 16 || data >= 4 || !model_.Ready(data) || !link_alive_)
        return;
    const uint8_t step = model_.FirstStep() + column;
    if (step >= model_.Row(data).length)
        return;
    const auto saved = model_.Row(data).steps[column];
    const uint8_t pad = padOf(row);
    selected_pad_ = pad;
    focus(getCurrentTrack(), step);
    if (locks_mode_)
        return;
    const bool on = (saved.pad_mask >> pad) & 1u;
    const uint8_t velocity = static_cast<uint8_t>(std::clamp<int>(saved.velocity, 1, 127));
    const uint16_t pad_velocity = on ? uint16_t{0} : static_cast<uint16_t>(velocity);
    if (edit({SEQ_OP_SET_PAD, getCurrentTrack(), step, pad, pad_velocity, 0})) {
        pad_velocity_valid_ = false;
        requestPadVelocities();
    }
}
void UISequencerPage::movePad(int delta) {
    selected_pad_ = static_cast<uint8_t>(std::clamp(selected_pad_ + delta, 0, 15));
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UISequencerPage::toggle(uint8_t row, uint8_t column) {
    if (kit_view_) {
        togglePad(row, column);
        return;
    }
    if (row >= 4 || column >= 16 || !model_.Ready(row) || !link_alive_)
        return;
    const uint8_t step = model_.FirstStep() + column;
    if (step >= model_.Row(row).length)
        return;
    const auto saved = model_.Row(row).steps[column];
    if (locks_mode_) {
        focus(model_.FirstTrack() + row, step);
        return;
    }
    focus(model_.FirstTrack() + row, step);
    edit({SEQ_OP_SET_STEP,
          getCurrentTrack(),
          step,
          static_cast<uint8_t>(!saved.on),
          saved.velocity,
          0});
}

void UISequencerPage::adjust(uint8_t parameter, int delta) {
    if (!link_alive_ || !settings_.valid || delta == 0)
        return;
    if (locks_mode_) {
        adjustLock(parameter, delta);
        return;
    }
    if (parameter == 0) {
        if (settings_.clock_source == SEQ_CLOCK_MIDI)
            return;
        const int bpm =
            std::clamp(static_cast<int>(settings_.tempo_bpm_x100) + delta * 100, 2000, 30000);
        if (inter_mcu_send_seq_transport({SEQ_TRANSPORT_CONFIGURE,
                                          settings_.clock_source,
                                          settings_.input_mode,
                                          settings_.quantize,
                                          static_cast<uint16_t>(bpm),
                                          0}) != ESP_OK)
            return;
        settings_.tempo_bpm_x100 = static_cast<uint16_t>(bpm);
        model_.Invalidate();
        requestRow(0);
    } else if (parameter <= 3) {
        const int old = parameter == 1   ? settings_.swing
                        : parameter == 2 ? settings_.length
                                         : settings_.scale;
        const int next = std::clamp(old + delta,
                                    parameter == 1   ? 50
                                    : parameter == 2 ? 1
                                                     : 0,
                                    parameter == 1   ? 75
                                    : parameter == 2 ? 64
                                                     : 5);
        if (edit({static_cast<uint8_t>(parameter == 1   ? SEQ_OP_PATTERN_SWING
                                       : parameter == 2 ? SEQ_OP_PATTERN_LENGTH
                                                        : SEQ_OP_PATTERN_SCALE),
                  0,
                  0,
                  static_cast<uint8_t>(next),
                  static_cast<uint16_t>(next),
                  0})) {
            if (parameter == 1)
                settings_.swing = static_cast<uint8_t>(next);
            else if (parameter == 2)
                settings_.length = static_cast<uint8_t>(next);
            else
                settings_.scale = static_cast<uint8_t>(next);
        }
    } else {
        if (parameter == 6 && kit_view_) {
            movePad(delta);  // the PAD tile moves the cursor pad
            return;
        }
        SequencerGridModel::Step saved;
        if (!valueStep(saved) || (parameter == 6 && !kit_view_))
            return;
        bool sent = false;
        if (parameter == 4) {
            uint8_t pad_velocity = 0;
            if (kit_view_ && ((saved.pad_mask >> selected_pad_) & 1u)) {
                // A lit pad: the tile edits that pad's own velocity.
                if (!padVelocity(selected_pad_, pad_velocity))
                    return;
                const uint8_t next =
                    static_cast<uint8_t>(std::clamp<int>(pad_velocity + delta, 1, 127));
                if (edit({SEQ_OP_SET_PAD,
                          getCurrentTrack(),
                          selected_step_,
                          selected_pad_,
                          static_cast<uint16_t>(next),
                          0})) {
                    pad_velocity_[selected_pad_] = next;
                    model_.PreviewStep(selectedRow(), selected_step_ % 16, saved);
                    requestPadVelocities();
                    render();
                }
                return;
            }
            saved.velocity = static_cast<uint8_t>(std::clamp(saved.velocity + delta, 1, 127));
            sent = edit(
                {SEQ_OP_SET_STEP, getCurrentTrack(), selected_step_, saved.on, saved.velocity, 0});
        } else if (parameter == 5) {
            saved.probability = static_cast<uint8_t>(std::clamp(saved.probability + delta, 0, 100));
            sent = edit(
                {SEQ_OP_SET_STEP_PROB, getCurrentTrack(), selected_step_, saved.probability, 0, 0});
        }
        if (sent) {
            model_.PreviewStep(selectedRow(), selected_step_ % 16, saved);
            render();
        }
    }
}
void UISequencerPage::lockMode(bool enabled) {
    if (locks_mode_ == enabled)
        return;
    // Seed the seven fixed card areas before changing their labels. Otherwise
    // old/new label bounds can overflow LVGL's finite invalidation list and
    // turn a mode change into a full-screen refresh, including the stable grid.
    for (const auto& tile: tiles_)
        if (tile.card)
            lv_obj_invalidate(tile.card);
    locks_mode_ = enabled;
    drawn_lock_slot_ = 0xff;
    if (!enabled)
        for (auto& tile: tiles_)
            valueTileSetFocus(tile, false);
    clear_armed_ = false;
    render();
    UINavigator::instance().refreshSoftkeys();
}
bool UISequencerPage::setLock(uint8_t id, uint16_t value) {
    SequencerGridModel::Step step;
    if (!valueStep(step) || !ParameterLocks::Replace(step, lock_slot_, id, value))
        return false;
    if (!edit(
            {SEQ_OP_SET_PARAM_LOCK_SLOT, getCurrentTrack(), selected_step_, id, value, lock_slot_}))
        return false;
    model_.PreviewStep(selectedRow(), selected_step_ % 16, step);
    render();
    return true;
}
void UISequencerPage::adjustLock(uint8_t parameter, int delta) {
    if (parameter == 4) {
        lock_slot_ = static_cast<uint8_t>(std::clamp(lock_slot_ + delta, 0, 3));
        UINavigator::instance().refreshSoftkeys();
        render();
        return;
    }
    if (parameter < 4) {
        lock_slot_ = parameter;
        UINavigator::instance().refreshSoftkeys();
    }
    SequencerGridModel::Step step;
    if (!valueStep(step))
        return;
    auto lock = step.locks[lock_slot_];
    if (parameter == 5) {
        const auto id = ParameterLocks::Next(step, lock_slot_, delta);
        setLock(id, ParameterLocks::choices[ParameterLocks::Index(id)].initial);
    } else if (lock.parameter) {
        setLock(lock.parameter,
                static_cast<uint16_t>(
                    std::clamp(static_cast<int>(lock.value) + delta * 256, 0, 65535)));
    }
    render();
}
void UISequencerPage::renderLocks() {
    SequencerGridModel::Step step;
    const bool ready = valueStep(step);
    char value[64], label[48];
    const char* unit = "";
    for (uint8_t i = 0; i < 4; ++i) {
        const auto lock = ready ? step.locks[i] : SeqLockState{};
        std::snprintf(label, sizeof(label), "%u  %s", i + 1, ParameterLocks::Name(lock.parameter));
        text(tiles_[i].label, label);
        ParameterLocks::Format(lock, value, sizeof(value), unit);
        text(tiles_[i].unit, unit);
        tileText(tiles_[i], value);
        valueTileSetFill(tiles_[i],
                         lock.parameter ? static_cast<float>(lock.value) / 65535.0f : 0.0f);
        if (drawn_lock_slot_ != lock_slot_)
            valueTileSetFocus(tiles_[i], lock_slot_ == i);
    }
    drawn_lock_slot_ = lock_slot_;
    text(tiles_[4].label, "LOCK SLOT");
    text(tiles_[4].unit, "of 4");
    std::snprintf(value, sizeof(value), "%u", lock_slot_ + 1);
    tileText(tiles_[4], value);
    valueTileSetFill(tiles_[4], static_cast<float>(lock_slot_) / 3.0f);
    text(tiles_[5].label, "PARAMETER");
    text(tiles_[5].unit, "");
    const auto current = ready ? step.locks[lock_slot_] : SeqLockState{};
    const char* parameter_name = ParameterLocks::Name(current.parameter);
    if (std::strcmp(lv_label_get_text(tiles_[5].value), parameter_name) != 0)
        valueTileSetValue(tiles_[5], parameter_name, true);
    valueTileSetFill(tiles_[5], 0.0f);
    text(tiles_[6].label, "VALUE");
    ParameterLocks::Format(current, value, sizeof(value), unit);
    text(tiles_[6].unit, unit);
    tileText(tiles_[6], value);
    valueTileSetFill(tiles_[6],
                     current.parameter ? static_cast<float>(current.value) / 65535.0f : 0.0f);

    const char* detail = !link_alive_ ? "Audio engine disconnected"
                         : !ready     ? "Reading step..."
                         : held_cell_ ? "held - turn E1-E4 to write a lock"
                                      : "dot marks a locked step, hold to write a lock";
    char hint[128];
    std::snprintf(hint,
                  sizeof(hint),
                  "Track %u / Step %02u %s",
                  trackDisplayNumber(getCurrentTrack()),
                  selected_step_ + 1,
                  detail);
    text(hint_, hint);
}
bool UISequencerPage::clockSource(uint8_t source) {
    if (!link_alive_ || !settings_.valid || playhead_.playing || model_.ReadOnly() ||
        source > SEQ_CLOCK_MIDI)
        return false;
    if (inter_mcu_send_seq_transport({SEQ_TRANSPORT_STOP,
                                      source,
                                      settings_.input_mode,
                                      settings_.quantize,
                                      settings_.tempo_bpm_x100,
                                      0}) != ESP_OK)
        return false;
    settings_.valid = 0;  // wait for authoritative source readback before another command
    model_.Invalidate();
    requestRow(0);
    return true;
}
void UISequencerPage::stop() {
    if (link_alive_)
        inter_mcu_send_seq_transport(SeqTransportMessage{});
}
void UISequencerPage::transport() {
    if (playhead_.playing) {
        stop();
        return;
    }
    if (!link_alive_ || !model_.AllReady())
        return;
    inter_mcu_send_seq_transport(
        {static_cast<uint8_t>(playhead_.playing ? SEQ_TRANSPORT_STOP : SEQ_TRANSPORT_PLAY),
         settings_.clock_source,
         settings_.input_mode,
         settings_.quantize,
         settings_.tempo_bpm_x100,
         0});
}
void UISequencerPage::clearRow() {
    clear_armed_ = false;
    edit({SEQ_OP_CLEAR_TRACK, getCurrentTrack(), 0, 0, 0, 0});
}
void UISequencerPage::cellEvent(lv_event_t* event) {
    auto* cell = static_cast<Cell*>(lv_event_get_user_data(event));
    const auto code = lv_event_get_code(event);
    if (code == LV_EVENT_DRAW_MAIN_END) {
        drawCell(event, cell->button, cell->number, cell->drawn);
        return;
    }
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    auto& trace = cell->owner->latency_;
    if (code == LV_EVENT_PRESSED) {
        const uint32_t sequence = trace.sequence + 1;
        trace = LatencyTrace{};
        trace.sequence = sequence;
        trace.row = cell->row;
        trace.column = cell->column;
        trace.pressed_us = esp_timer_get_time();
    } else if (code == LV_EVENT_RELEASED && trace.row == cell->row &&
               trace.column == cell->column) {
        trace.released_us = esp_timer_get_time();
    }
#endif
    auto& page = *cell->owner;
    if (code == LV_EVENT_LONG_PRESSED && page.link_alive_ &&
        page.model_.Ready(page.rowData(cell->row)) && !page.model_.ReadOnly()) {
        if (page.kit_view_)
            page.selected_pad_ = page.padOf(cell->row);
        page.focus(page.rowTrack(cell->row), page.model_.FirstStep() + cell->column);
        page.held_cell_ = cell;
        page.held_track_ = getCurrentTrack();
        page.held_step_ = page.selected_step_;
        page.held_epoch_ = page.model_.Epoch();
        page.lockMode(true);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (page.held_cell_ == cell) {
            page.held_cell_ = nullptr;
            page.render();
        }
    } else if (code == LV_EVENT_SHORT_CLICKED)
        page.toggle(cell->row, cell->column);
}
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
void UISequencerPage::refreshEvent(lv_event_t* event) {
    auto& page = *static_cast<UISequencerPage*>(lv_event_get_user_data(event));
    auto& trace = page.latency_;
    switch (lv_event_get_code(event)) {
        case LV_EVENT_REFR_START:
            page.refresh_pixels_ = 0;
            break;
        case LV_EVENT_FLUSH_START: {
            // The pinned LVGL 9.5 flush event supplies the submitted strip area.
            const auto* area = static_cast<const lv_area_t*>(lv_event_get_param(event));
            if (area)
                page.refresh_pixels_ += lv_area_get_size(area);
            break;
        }
        case LV_EVENT_REFR_READY:
            if (trace.accepted_us && !trace.refreshed_us) {
                trace.refreshed_us = esp_timer_get_time();
                trace.pixels = page.refresh_pixels_;
            }
            break;
        default:
            break;
    }
}
#endif
void UISequencerPage::rowEvent(lv_event_t* event) {
    auto* row = static_cast<Cell*>(lv_event_get_user_data(event));
    if (row->owner->kit_view_) {  // a pad row: move the cursor pad, stay on the Track
        row->owner->selected_pad_ = row->owner->padOf(row->row);
        row->owner->render();
        UINavigator::instance().refreshSoftkeys();
        return;
    }
    row->owner->focus(row->owner->model_.FirstTrack() + row->row, row->owner->selected_step_);
}
void UISequencerPage::timerEvent(lv_timer_t* timer) {
    static_cast<UISequencerPage*>(lv_timer_get_user_data(timer))->service();
}
EncoderBindings UISequencerPage::encoderBindings() {
    EncoderBindings bindings{};
    SequencerGridModel::Step step;
    const bool enabled = holding() && valueStep(step);
    for (uint8_t i = 0; i < 4; ++i) {
        auto& b = bindings[i];
        b.label = enabled ? ParameterLocks::Name(step.locks[i].parameter) : "Hold step";
        b.owner = this;
        b.parameter = i;
        b.enabled = enabled;
        b.coarse_step = 4;
        b.onSteps = [](void* self, uint8_t slot, int delta) {
            static_cast<UISequencerPage*>(self)->heldLock(slot, delta);
        };
        if (enabled) {
            const char* unit;
            ParameterLocks::Format(step.locks[i], b.value.data(), b.value.size(), unit);
        }
    }
    return bindings;
}
void UISequencerPage::heldLock(uint8_t slot, int delta) {
    SequencerGridModel::Step step;
    if (!holding() || slot >= 4 || !valueStep(step))
        return;
    lock_slot_ = slot;
    auto lock = step.locks[slot];
    if (!lock.parameter) {
        lock.parameter = ParameterLocks::Next(step, slot, 1);
        lock.value = ParameterLocks::choices[ParameterLocks::Index(lock.parameter)].initial;
    }
    setLock(lock.parameter,
            static_cast<uint16_t>(std::clamp(int(lock.value) + delta * 256, 0, 65535)));
}
void UISequencerPage::onInput(const InputEvent& event) {
    if (event.type == InputType::EncoderLeft || event.type == InputType::EncoderRight ||
        event.type == InputType::EncoderUp || event.type == InputType::EncoderDown)
        focus(getCurrentTrack(),
              static_cast<uint8_t>(std::clamp(selected_step_ + event.steps(), 0, 63)));
    else if (event.type == InputType::ButtonPress || event.type == InputType::EncoderClick)
        toggle(cursorRow(), selected_step_ % 16);
}
PanelPageLeds UISequencerPage::panelLeds() const {
    PanelPageLeds result;
    const auto row = selectedRow();
    if (!link_alive_ || !model_.HasSnapshot(row))
        return result;
    const auto& page = model_.Row(row);
    for (uint8_t i = 0; i < 16; ++i) {
        const auto step = model_.FirstStep() + i;
        if (step >= page.length)
            continue;
        if (kit_view_ ? ((page.steps[i].pad_mask >> selected_pad_) & 1u) != 0 : page.steps[i].on)
            result.defined |= static_cast<uint16_t>(1u << i);
        if (playhead_.playing && playhead_.pattern == model_.PatternSlot() &&
            playhead_.step == step)
            result.active |= static_cast<uint16_t>(1u << i);
    }
    result.recording =
        page.input_mode == SEQ_INPUT_STEP_RECORD || page.input_mode == SEQ_INPUT_LIVE_RECORD;
    return result;
}
HeaderStatus UISequencerPage::headerStatus() const {
    if (link_alive_ && playhead_.playing)
        return {"PLAYING", HeaderTone::Ok};
    return {};
}

std::array<Softkey, NUM_SOFTKEYS> UISequencerPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    {
        // Slot 0 names the next step window, wrapping while preserving the step within it.
        const uint32_t count = stepChipCount(settings_.valid ? settings_.length : 64);
        const uint32_t active = std::min<uint32_t>(model_.FirstStep() / 16, count - 1);
        char window[24];
        std::snprintf(window, sizeof(window), "Steps %s", kStepChips[(active + 1) % count]);
        keys[0] = {window,
                   [this, count, active] { onStepChip(this, (active + 1) % count); },
                   count > 1,
                   "The pattern is 16 steps or fewer"};
    }
    const bool ready = link_alive_ && model_.AllReady();
    const bool transport_ready = link_alive_ && (playhead_.playing || model_.AllReady());
    if (locks_mode_) {
        keys[1] = {"Grid", [this] { lockMode(false); }};
        keys[2] = {"< Lock", [this] { adjustLock(4, -1); }, lock_slot_ > 0, "First lock"};
        keys[3] = {"Lock >", [this] { adjustLock(4, 1); }, lock_slot_ < 3, "Last lock"};
        keys[4] = {"Clear lock", [this] { setLock(0, 0); }, editable(), "Reading step"};
        keys[4].role = SoftkeyRole::Destructive;
        keys[5] = {playhead_.playing                          ? "Stop"
                   : settings_.clock_source == SEQ_CLOCK_MIDI ? "Arm"
                                                              : "Play",
                   [this] { transport(); },
                   transport_ready,
                   "Waiting for the audio engine"};
        keys[5].active = link_alive_ && playhead_.playing;
        keys[5].role = SoftkeyRole::Primary;
        return keys;
    }
    if (clear_armed_) {
        // The prompt owns the row: Cancel takes slot 0 from the step window for its duration.
        keys[0] = {"Cancel", [this] {
                       clear_armed_ = false;
                       render();
                       UINavigator::instance().refreshSoftkeys();
                   }};
        keys[2] = {"Confirm", [this] { clearRow(); }, ready, "Waiting for the audio engine"};
        keys[2].role = SoftkeyRole::Destructive;
        return keys;
    }
    keys[1] = {playhead_.playing                          ? "Stop"
               : settings_.clock_source == SEQ_CLOCK_MIDI ? "Arm"
                                                          : "Play",
               [this] { transport(); },
               transport_ready,
               "Waiting for the audio engine"};
    keys[1].active = link_alive_ && playhead_.playing;
    keys[1].role = SoftkeyRole::Primary;
    if (kit_view_) {
        // The same paging as the Tracks keys below, over the kit's sixteen pads.
        keys[2] = {"< Pads", [this] { movePad(-4); }, selected_pad_ >= 4, "First four pads"};
        keys[3] = {"Pads >", [this] { movePad(4); }, selected_pad_ < 12, "Last four pads"};
    } else {
        keys[2] = {"< Tracks",
                   [this] { focus(getCurrentTrack() - 4, selected_step_); },
                   model_.FirstTrack() > 0,
                   "First four Tracks"};
        keys[3] = {"Tracks >",
                   [this] { focus(getCurrentTrack() + 4, selected_step_); },
                   model_.FirstTrack() < 12,
                   "Last four Tracks"};
    }
    // The step window is softkey 1 (above), which leaves these two slots for the
    // controls that used to live as content-area buttons: Notes and the clock-source
    // toggle.
    keys[4] = {"Notes", [this] { UINavigator::instance().push(createNotesPage(selected_step_)); }};
    const bool can_change_clock =
        link_alive_ && settings_.valid && !playhead_.playing && !model_.ReadOnly();
    keys[5] = {settings_.clock_source == SEQ_CLOCK_MIDI ? "Clock INT" : "Clock MIDI",
               [this] {
                   clockSource(settings_.clock_source == SEQ_CLOCK_MIDI ? SEQ_CLOCK_INTERNAL
                                                                        : SEQ_CLOCK_MIDI);
               },
               can_change_clock,
               !link_alive_ ? "Audio engine disconnected" : "Stop the transport to change clock"};
    return keys;
}
std::array<Softkey, NUM_SOFTKEYS> UISequencerPage::getShiftedSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool ready = link_alive_ && model_.Ready(selectedRow());
    if (locks_mode_)
        return getSoftkeys();
    keys[1] = {ready && !model_.Row(selectedRow()).enabled ? "Unmute" : "Mute",
               [this] {
                   if (model_.Ready(selectedRow()))
                       edit({SEQ_OP_TRACK_MUTE,
                             getCurrentTrack(),
                             0,
                             static_cast<uint8_t>(!model_.Row(selectedRow()).enabled),
                             0,
                             0});
               },
               ready,
               "Waiting for the Track"};
    keys[2] = {"Clear row...",
               [this] {
                   clear_armed_ = true;
                   render();
                   UINavigator::instance().refreshSoftkeys();
               },
               ready,
               "Waiting for the Track"};
    keys[2].role = SoftkeyRole::Destructive;
    // Solo replaced "Step off" here (2026-09-14): a step is turned off by
    // tapping it or clicking the encoder on it, so that key only duplicated
    // toggle(); solo had no home at all.
    keys[3] = {soloed(getCurrentTrack()) ? "Unsolo" : "Solo",
               [this] { solo(soloed(getCurrentTrack()) ? 0xFF : getCurrentTrack()); },
               link_alive_,
               "Audio engine disconnected"};
    keys[4] = {
        "Patterns",
        [] { UINavigator::instance().openModeTab(UiMode::Sequence, modetab::kSequencePatterns); },
        link_alive_,
        "Audio engine disconnected"};
    keys[5] = {"Locks", [this] { lockMode(true); }, editable(), "Select an active step window"};
    return keys;
}
bool UISequencerPage::soloed(uint8_t track) const {
    return mixerSolo.Contains(track);
}
bool UISequencerPage::soloActive() const {
    return mixerSolo.Active();
}
void UISequencerPage::solo(uint8_t track) {
    if (inter_mcu_send_mix_op(MIX_OP_SET_SOLO_MASK, 0, MixerSolo::Mask(track)) != ESP_OK)
        return;
    mixerSolo.Select(track);
    render();
    UINavigator::instance().refreshSoftkeys();
}
size_t UISequencerPage::consoleState(char* out, size_t cap, size_t len) {
    len = WaveX::Debug::AppendKvInt(out, cap, len, "holding", held_cell_ != nullptr);
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "seqlocks", locks_mode_);
    len = AppendKvInt(
        out, cap, len, "seqsolo", soloActive() ? trackDisplayNumber(mixerSolo.Track()) : 0);
    len = AppendKvInt(out, cap, len, "lockslot", lock_slot_ + 1);
    SequencerGridModel::Step selected;
    if (valueStep(selected)) {
        len = AppendKvInt(out, cap, len, "lockparam", selected.locks[lock_slot_].parameter);
        len = AppendKvInt(out, cap, len, "lockvalue", selected.locks[lock_slot_].value);
    }
    len = AppendKvInt(out, cap, len, "seqready", model_.AllReady() && link_alive_);
    len = AppendKvInt(out, cap, len, "seqpattern", model_.PatternSlot() + 1);
    len = AppendKvInt(out, cap, len, "seqplaying", playhead_.playing);
    len = AppendKvInt(out, cap, len, "seqstep", playhead_.step + 1);
    len = AppendKvInt(out, cap, len, "seqtrack", trackDisplayNumber(getCurrentTrack()));
    len = AppendKvInt(out, cap, len, "seqpage", model_.FirstStep() + 1);
    len = AppendKvInt(out, cap, len, "seqlen", settings_.length);
    len = AppendKvInt(out, cap, len, "seqtempo", settings_.tempo_bpm_x100);
    len = AppendKvInt(out, cap, len, "seqclock", settings_.clock_source);
    len = AppendKvInt(out, cap, len, "seqsync", playhead_.sync_state);
    len = AppendKvInt(out, cap, len, "seqmeasured", playhead_.measured_bpm_x100);
    len = AppendKvInt(out, cap, len, "seqswing", settings_.swing);
    uint16_t bits = 0;
    if (model_.Ready(selectedRow())) {
        const auto& page = model_.Row(selectedRow());
        for (uint8_t i = 0; i < 16; ++i)
            if (kit_view_ ? ((page.steps[i].pad_mask >> selected_pad_) & 1u) != 0
                          : page.steps[i].on != 0)
                bits |= static_cast<uint16_t>(1u << i);
        len = AppendKvInt(out, cap, len, "seqkit", kit_view_);
        len = AppendKvInt(out, cap, len, "seqpad", selected_pad_ + 1);
        len = AppendKvInt(out, cap, len, "seqpads", page.steps[selected_step_ % 16].pad_mask);
        uint8_t pad_velocity = 0;
        padVelocity(selected_pad_, pad_velocity);
        len = AppendKvInt(out, cap, len, "seqpadvel", pad_velocity);
        len = AppendKvInt(out, cap, len, "seqvel", page.steps[selected_step_ % 16].velocity);
        len = AppendKvInt(out, cap, len, "seqprob", page.steps[selected_step_ % 16].probability);
        len = AppendKvInt(out, cap, len, "seqmuted", !page.enabled);
    }
    return AppendKvInt(out, cap, len, "seqbits", bits);
}
bool UISequencerPage::consoleCommand(const char* args, char* reply, size_t cap) {
    char verb[24]{};
    int a = 0, b = 0;
    SequencerGridModel::Step step;
    if (args && !std::strcmp(args, "NOTES")) {
        UINavigator::instance().push(createNotesPage(selected_step_));
        std::snprintf(reply, cap, "ok");
        return true;
    }
    const int count = std::sscanf(args ? args : "", "%23s %d %d", verb, &a, &b);
#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    if (count == 1 && std::strcmp(verb, "LATENCY") == 0) {
        std::snprintf(
            reply,
            cap,
            "id=%lu down=%lld up=%lld sent=%lld read=%lld frame=%lld row=%u col=%u pixels=%lu",
            static_cast<unsigned long>(latency_.sequence),
            static_cast<long long>(latency_.pressed_us),
            static_cast<long long>(latency_.released_us),
            static_cast<long long>(latency_.sent_us),
            static_cast<long long>(latency_.accepted_us),
            static_cast<long long>(latency_.refreshed_us),
            latency_.row,
            latency_.column,
            static_cast<unsigned long>(latency_.pixels));
        return true;
    }
#endif
    if (count == 3 && std::strcmp(verb, "CELL") == 0 && a >= 1 && a <= 4 && b >= 1 && b <= 16) {
        lv_obj_update_layout(root_);
        lv_area_t area;
        lv_obj_get_coords(cells_[a - 1][b - 1].button, &area);
        std::snprintf(reply,
                      cap,
                      "x=%ld y=%ld",
                      static_cast<long>((area.x1 + area.x2) / 2),
                      static_cast<long>((area.y1 + area.y2) / 2));
        return true;
    }
    if (count == 2 && std::strcmp(verb, "HOLD") == 0 && (a == 0 || a == 1)) {
        lv_obj_send_event(cells_[cursorRow()][selected_step_ % 16].button,
                          a ? LV_EVENT_LONG_PRESSED : LV_EVENT_RELEASED,
                          nullptr);
    } else if (count == 3 && std::strcmp(verb, "HELDLOCK") == 0 && a >= 0 && a < 4 && held_cell_) {
        heldLock(a, b);
    } else if (count == 2 && std::strcmp(verb, "CLOCK") == 0 && a >= 0 && a <= 1) {
        if (!clockSource(static_cast<uint8_t>(a)))
            return false;
    } else if (count == 1 && std::strcmp(verb, "STOP") == 0 && link_alive_) {
        stop();
    } else if (count == 3 && locks_mode_ && std::strcmp(verb, "LOCK") == 0 && a >= 0 && a <= 255 &&
               b >= 0 && b <= 65535) {
        if (!setLock(static_cast<uint8_t>(a), static_cast<uint16_t>(b)))
            return false;
    } else if (count == 2 && locks_mode_ && std::strcmp(verb, "SLOT") == 0 && a >= 1 && a <= 4) {
        adjustLock(4, a - lock_slot_ - 1);
    } else if (count == 2 && locks_mode_ && std::strcmp(verb, "PARAMETER") == 0 && a != 0) {
        adjustLock(5, a);
    } else if (count == 3 && std::strcmp(verb, "FOCUS") == 0 && a >= 1 && a <= 16 && b >= 1 &&
               b <= 64)
        focus(static_cast<uint8_t>(a - 1), static_cast<uint8_t>(b - 1));
    else if (count == 1 && std::strcmp(verb, "TOGGLE") == 0 && editable())
        lv_obj_send_event(
            cells_[cursorRow()][selected_step_ % 16].button, LV_EVENT_SHORT_CLICKED, nullptr);
    else if (count == 2 && link_alive_ && std::strcmp(verb, "SOLO") == 0 && a >= 0 && a <= 16)
        solo(a == 0 ? 0xFF : static_cast<uint8_t>(a - 1));
    else if (count == 2 && link_alive_ && settings_.valid) {
        if (std::strcmp(verb, "TEMPO") == 0 && a >= 2000 && a <= 30000 && a % 100 == 0)
            adjust(0, (a - settings_.tempo_bpm_x100) / 100);
        else if (std::strcmp(verb, "SWING") == 0 && a >= 50 && a <= 75)
            adjust(1, a - settings_.swing);
        else if (std::strcmp(verb, "LENGTH") == 0 && a >= 1 && a <= 64)
            adjust(2, a - settings_.length);
        else if (std::strcmp(verb, "PAD") == 0 && kit_view_ && a >= 1 && a <= 16) {
            selected_pad_ = static_cast<uint8_t>(a - 1);
            requestPadVelocities();
            render();
            UINavigator::instance().refreshSoftkeys();
        } else if (std::strcmp(verb, "VELOCITY") == 0 && a >= 1 && a <= 127 && valueStep(step)) {
            uint8_t current = step.velocity;
            if (kit_view_ && ((step.pad_mask >> selected_pad_) & 1u) &&
                !padVelocity(selected_pad_, current))
                return false;
            adjust(4, a - current);
        } else if (std::strcmp(verb, "PROBABILITY") == 0 && a >= 0 && a <= 100 && valueStep(step))
            adjust(5, a - step.probability);
        else
            return false;
    } else
        return false;
    std::snprintf(reply, cap, "ok");
    return true;
}
std::shared_ptr<UIPage> createSequencerPage() {
    return std::make_shared<UISequencerPage>();
}
}  // namespace wavex_ui
