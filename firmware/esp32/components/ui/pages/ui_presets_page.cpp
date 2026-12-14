#include "ui/ui_presets_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/preset_commands.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pool_page.h"
#include "ui/ui_preset_edit_page.h"

#include "wxcf/bank_file.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {
constexpr int kInspectorW = 360;
constexpr int kPageStripH = 48;
constexpr uint32_t kFreshMs = 1500;
constexpr uint32_t kReadMs = 50;
constexpr uint32_t kRefreshMs = 300;
constexpr uint32_t kPendingMs = 5000;
constexpr uint32_t kBindingsMs = 1000;
constexpr uint32_t kDetailMs = 150;
constexpr uint32_t kDetailRetryMs = 1000;
// The inspector's vertical rhythm: the Preset, then (browsing) its Voices, the
// Tracks that play it and the Pool count; picking a Track or confirming a
// removal replaces those with the choice.
constexpr int kBlockY = 120;
constexpr int kVoicesH = 176;
constexpr int kPickerRowH = 46;
// Runs a softkey the way a press would, so an encoder push and the key cannot drift apart.
void press(const std::array<Softkey, NUM_SOFTKEYS>& keys, size_t slot) {
    if (keys[slot].enabled && keys[slot].onPress)
        keys[slot].onPress();
}
const char* const kPresetNameChars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_";
uint32_t nextId() {
    static uint32_t id = 0;
    if (!id)
        id = esp_random();
    if (++id == 0)
        ++id;
    return id;
}
uint32_t since(uint32_t then) {
    return static_cast<uint32_t>(lv_tick_get() - then);
}
void setHidden(lv_obj_t* object, bool hidden) {
    if (!object)
        return;
    if (hidden)
        lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
}
size_t appendTracks(char* out, size_t cap, size_t n, uint16_t mask) {
    for (uint8_t t = 0; t < 16 && n < cap; ++t)
        if (mask & (1u << t))
            n += std::snprintf(out + n, cap - n, " T%u", t + 1u);
    return n;
}
}  // namespace

UIPresetsPage::UIPresetsPage(bool from_track) : from_track_(from_track) {
    refreshContext();  // the header reads the context line before onEnter runs
}

void UIPresetsPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    const int grid_x = UI_PAGE_PAD, grid_y = UI_PAGE_PAD;
    const int grid_w = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE - kInspectorW;
    const int grid_h = UI_CONTENT_HEIGHT - UI_PAGE_PAD - UI_GUTTER - UI_HINT_HEIGHT;
    // The strip under the cards is the touch route to the other pages.
    const int cards_h = grid_h - kPageStripH - UI_GUTTER;
    const int cell_w = (grid_w - 3 * UI_GUTTER) / 4;
    const int cell_h = (cards_h - 3 * UI_GUTTER) / 4;
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        auto& c = cells_[i];
        c.owner = this;
        c.index = i;
        c.card = cardCreate(root_,
                            grid_x + (i % 4) * (cell_w + UI_GUTTER),
                            grid_y + (i / 4) * (cell_h + UI_GUTTER),
                            cell_w,
                            cell_h);
        lv_obj_add_flag(c.card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c.card, cellClicked, LV_EVENT_CLICKED, &c);
        c.number = lv_label_create(c.card);
        lv_obj_set_style_text_font(c.number, UI_FONT_MONO_SMALL, 0);
        lv_obj_set_style_text_color(c.number, UI_COLOR_DIM, 0);
        lv_obj_set_pos(c.number, UI_PADDING_MEDIUM, UI_PADDING_MEDIUM);
        lv_label_set_text(c.number, "");
        c.name = lv_label_create(c.card);
        lv_obj_set_style_text_font(c.name, UI_FONT_BODY, 0);
        lv_obj_set_style_text_color(c.name, UI_COLOR_FG, 0);
        lv_label_set_long_mode(c.name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(c.name, cell_w - 2 * UI_PADDING_MEDIUM);
        lv_obj_set_pos(c.name, UI_PADDING_MEDIUM, UI_PADDING_MEDIUM + 28);
        lv_label_set_text(c.name, "");
        c.state = lv_label_create(c.card);
        lv_obj_set_style_text_font(c.state, UI_FONT_MONO_MICRO, 0);
        lv_obj_set_style_text_color(c.state, UI_COLOR_DIM, 0);
        lv_label_set_long_mode(c.state, LV_LABEL_LONG_DOT);
        lv_obj_set_width(c.state, cell_w - 2 * UI_PADDING_MEDIUM);
        lv_obj_align(c.state, LV_ALIGN_BOTTOM_LEFT, UI_PADDING_MEDIUM, -UI_PADDING_MEDIUM);
        lv_label_set_text(c.state, "");
    }

    page_strip_ =
        pageStripCreate(root_, grid_x, grid_y + cards_h + UI_GUTTER, grid_w, kPageStripH, kPages);
    segmentedSetOnSelect(page_strip_, [this](int i) { stripTapped(static_cast<uint8_t>(i)); });

    const int inspector_x = grid_x + grid_w + UI_GUTTER_WIDE;
    inspector_ = cardCreate(root_, inspector_x, grid_y, kInspectorW, grid_h);
    const int inner_w = kInspectorW - 2 * UI_PADDING_MEDIUM;
    const auto body = [&](lv_obj_t*& out, const lv_font_t* font, lv_color_t color, int y, int h) {
        out = lv_label_create(inspector_);
        lv_obj_set_style_text_font(out, font, 0);
        lv_obj_set_style_text_color(out, color, 0);
        lv_label_set_long_mode(out, h ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
        lv_obj_set_width(out, inner_w);
        if (h)
            lv_obj_set_height(out, h);
        lv_obj_set_pos(out, UI_PADDING_MEDIUM, y);
    };
    capsLabelCreate(inspector_, "PRESET", UI_PADDING_MEDIUM, UI_PADDING_MEDIUM);
    body(preset_label_, UI_FONT_TITLE, UI_COLOR_FG, UI_PADDING_MEDIUM + 24, 0);
    body(info_label_, UI_FONT_SMALL, UI_COLOR_DIM, UI_PADDING_MEDIUM + 62, 44);
    voices_caption_ = capsLabelCreate(inspector_, "VOICES", UI_PADDING_MEDIUM, kBlockY);
    body(voices_label_, UI_FONT_SMALL, UI_COLOR_FG, kBlockY + 24, kVoicesH);
    tracks_caption_ = capsLabelCreate(inspector_, "PLAYED BY", UI_PADDING_MEDIUM, kBlockY + 206);
    body(tracks_label_, UI_FONT_SMALL, UI_COLOR_FG, kBlockY + 230, 24);
    pool_caption_ = capsLabelCreate(inspector_, "POOL", UI_PADDING_MEDIUM, kBlockY + 264);
    body(count_label_, UI_FONT_MONO_VALUE, UI_COLOR_FG, kBlockY + 288, 0);
    detail_caption_ = capsLabelCreate(inspector_, "LAST RESULT", UI_PADDING_MEDIUM, kBlockY + 332);
    // Assign's Track picker: four rows of four, sharing the detail area.
    for (uint8_t row = 0; row < 4; ++row) {
        char labels[4][4];
        const char* map[4];
        for (uint8_t i = 0; i < 4; ++i) {
            std::snprintf(labels[i], sizeof(labels[i]), "T%u", row * 4 + i + 1);
            map[i] = labels[i];
        }
        track_rows_[row] = segmentedCreate(
            inspector_, UI_PADDING_MEDIUM, kBlockY + 24 + row * kPickerRowH, inner_w, 40, map, 4);
        segmentedSetOnSelect(track_rows_[row],
                             [this, row](int i) { pickTrack(static_cast<uint8_t>(row * 4 + i)); });
    }
    body(detail_label_, UI_FONT_SMALL, UI_COLOR_FG, kBlockY + 356, 0);
    lv_label_set_long_mode(detail_label_, LV_LABEL_LONG_WRAP);
    hint_ = hintCreate(root_);

    page_generation_.fill(0);
    detail_ = PresetEditSyncMessage{};
    detail_request_ = 0;
    voice_names_.Reset();
    alive_ = inter_mcu_backend_link_alive();
    backend_epoch_ = inter_mcu_sample_session().epoch;
    if (from_track_) {
        TrackBindingMessage binding;
        const uint8_t track = getCurrentTrack() < 16 ? getCurrentTrack() : 0;
        if (inter_mcu_get_track_binding(track, &binding) && PresetBridge::HasPreset(binding)) {
            focus_ = binding.preset_slot;
            page_ = static_cast<uint8_t>(focus_ / kPageSlots);
            focus_pending_ = false;
        } else
            focus_pending_ = !inter_mcu_get_track_binding(track, &binding);
        char text[96];
        std::snprintf(text,
                      sizeof(text),
                      "Focus the Preset Track %u should play, then Assign.",
                      trackDisplayNumber(track));
        setMessage(text);
    } else
        setMessage(
            "Tap a Preset to focus it. Edit shapes it; Assign puts it on a Track; Shift: new from "
            "a Voice, rename, remove.");
    refreshContext();
    if (alive_) {
        inter_mcu_request_track_binding(0xFF);
        bindings_at_ = lv_tick_get();
        sendRead(page_);
    }
    timer_ = lv_timer_create(tick, 100, this);
    render();
}

void UIPresetsPage::onExit() {
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    nameSheetClose(sheet_);
    if (root_)
        lv_obj_delete(root_);
    root_ = inspector_ = preset_label_ = info_label_ = nullptr;
    voices_caption_ = voices_label_ = tracks_caption_ = tracks_label_ = nullptr;
    pool_caption_ = count_label_ = detail_caption_ = detail_label_ = hint_ = nullptr;
    page_strip_ = Segmented{};
    for (auto& row: track_rows_)
        row = Segmented{};
    for (auto& c: cells_)
        c.card = c.number = c.name = c.state = nullptr;
    mode_ = Mode::Browse;
    sheet_mode_ = Sheet::None;
    bank_read_id_ = export_id_ = 0;
}

void UIPresetsPage::refreshContext() {
    if (from_track_)
        std::snprintf(context_,
                      sizeof(context_),
                      "Choose a Preset for Track %u",
                      trackDisplayNumber(getCurrentTrack()));
    else
        std::snprintf(context_, sizeof(context_), "%s", "The Project's 128 Presets");
}

bool UIPresetsPage::known(uint8_t slot) const {
    return slot < kSlots && page_generation_[slot / kPageSlots] != 0;
}
bool UIPresetsPage::ready() const {
    return alive_ && page_generation_[page_] == generation_ && generation_ &&
           since(received_at_) < kFreshMs && !pending_id_ && !export_id_ && !bank_read_id_;
}
void UIPresetsPage::setMessage(const char* text) {
    std::snprintf(message_, sizeof(message_), "%s", text);
}

void UIPresetsPage::sendRead(uint8_t page) {
    PresetPageReqMessage request;
    request.request_id = read_id_ = nextId();
    request.page = read_page_ = page;
    requested_at_ = lv_tick_get();
    inter_mcu_request_preset_page(request);
}

// One outstanding read: this page while stale, then again to keep the
// generation fresh.
void UIPresetsPage::readNext() {
    if (!alive_ || since(requested_at_) < kReadMs)
        return;
    const bool answered = seen_id_ == read_id_;
    if (!answered && since(requested_at_) < kRefreshMs)
        return;
    if (page_generation_[page_] != generation_ || !generation_ ||
        since(requested_at_) >= kRefreshMs)
        sendRead(page_);
}

void UIPresetsPage::absorb(const PresetPageMessage& received) {
    if (received.generation != generation_) {
        generation_ = received.generation;  // every other cached page is now stale
        UINavigator::instance().refreshSoftkeys();
    }
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        slots_[received.page * kPageSlots + i] = received.entries[i];
        notePresetSlot(static_cast<uint8_t>(received.page * kPageSlots + i),
                       received.entries[i].id);
    }
    page_generation_[received.page] = received.generation;
    count_ = received.count;
    received_at_ = lv_tick_get();
}

// The focused Preset's refs: one GET per Preset identity and revision.
void UIPresetsPage::serviceDetail() {
    PresetEditSyncMessage sync;
    if (detail_request_ && inter_mcu_get_preset_edit_sync(&sync) &&
        sync.request_id == detail_request_) {
        detail_request_ = 0;
        detail_ = sync.error == PRESET_OK ? sync : PresetEditSyncMessage{};
        detail_at_ = lv_tick_get() + (sync.error == PRESET_OK ? 0 : kDetailRetryMs);
    }
    if (!alive_ || !occupied(focus_) || since(detail_at_) < kDetailMs)
        return;
    const auto& entry = slots_[focus_];
    if (detail_.id == entry.id && detail_.revision == entry.revision && detail_.slot == focus_)
        return;
    if (detail_request_ && since(detail_at_) < kRefreshMs)
        return;
    PresetEditOpMessage op;
    op.request_id = nextId();
    op.op = PRESET_EDIT_GET;
    op.slot = focus_;
    if (inter_mcu_send_preset_edit(op) == ESP_OK)
        detail_request_ = op.request_id;
    detail_at_ = lv_tick_get();
}

// Focusing a Preset makes it the cursor Preset and its first ref's Voice the cursor
// Voice. The Preset's refs come from the detail read and the Voice's id from the
// Voice Pool names; when the id is not known yet the Preset is set at once and the
// Voice filled in later, unless the user has picked a Voice in the meantime.
void UIPresetsPage::syncCursor() {
    if (voice_fill_) {
        const auto& preset = getCurrentPreset();
        const auto& voice = getCurrentVoice();
        if (!preset.valid() || preset.slot != fill_preset_.slot || preset.id != fill_preset_.id ||
            voice.valid()) {
            voice_fill_ = false;  // the cursor moved on, or a Voice was selected
        } else {
            const char* name = voice_names_.Name(fill_slot_);
            if (name && !voice_names_.Id(fill_slot_)) {
                voice_fill_ = false;  // the ref names an empty slot: nothing to select
            } else if (name) {
                CursorObject first;
                first.slot = fill_slot_;
                first.id = voice_names_.Id(fill_slot_);
                std::snprintf(first.name, sizeof(first.name), "%s", name);
                setCurrentVoice(first);
                voice_fill_ = false;
            }
        }
    }
    if (!cursor_pending_ || !known(focus_))
        return;
    if (!slots_[focus_].id) {
        cursor_pending_ = false;  // an empty slot leaves the cursor alone
        return;
    }
    const auto& entry = slots_[focus_];
    if (detail_.id != entry.id || detail_.slot != focus_)
        return;  // refs not read yet
    cursor_pending_ = false;
    CursorObject preset;
    preset.slot = focus_;
    preset.id = entry.id;
    std::snprintf(preset.name, sizeof(preset.name), "%s", entry.name);
    CursorObject first;
    voice_fill_ = false;
    if (detail_.count) {
        const uint8_t slot = detail_.refs[0].voice;
        const char* name = voice_names_.Name(slot);  // queues the Voice Pool page
        if (name && voice_names_.Id(slot)) {
            first.slot = slot;
            first.id = voice_names_.Id(slot);
            std::snprintf(first.name, sizeof(first.name), "%s", name);
        } else if (!name) {
            voice_fill_ = true;
            fill_slot_ = slot;
        }
    }
    setCurrentPreset(preset, first);
    fill_preset_ = preset;
}

void UIPresetsPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    const uint32_t epoch = inter_mcu_sample_session().epoch;
    if (alive != alive_ || epoch != backend_epoch_) {
        alive_ = alive;
        backend_epoch_ = epoch;
        page_generation_.fill(0);
        detail_request_ = 0;
        if (mode_ != Mode::Browse)
            mode_ = Mode::Browse;
        setMessage(alive ? "Reading the Presets. Check the last result if a command was "
                           "unconfirmed."
                         : "Audio engine disconnected. Pending outcome is unconfirmed.");
        UINavigator::instance().refreshSoftkeys();
    }
    PresetPageMessage page;
    if (alive_ && inter_mcu_get_preset_page(&page) && page.request_id == read_id_ &&
        page.request_id != seen_id_ && page.page == read_page_) {
        seen_id_ = page.request_id;
        const bool was_ready = ready();
        absorb(page);
        if (was_ready != ready())
            UINavigator::instance().refreshSoftkeys();
    }
    PresetStatusMessage status;
    if (pending_id_ && inter_mcu_get_preset_status(&status) && status.request_id == pending_id_ &&
        status.op == pending_op_)
        finished(status);
    if (pending_id_ && since(pending_at_) > kPendingMs) {
        pending_id_ = 0;
        setMessage("Command not confirmed. Review the Presets and Tracks before retrying.");
        UINavigator::instance().refreshSoftkeys();
    }
    if (alive_ && since(bindings_at_) >= kBindingsMs) {
        inter_mcu_request_track_binding(0xFF);
        bindings_at_ = lv_tick_get();
    }
    if (focus_pending_) {
        TrackBindingMessage binding;
        const uint8_t track = getCurrentTrack() < 16 ? getCurrentTrack() : 0;
        if (inter_mcu_get_track_binding(track, &binding)) {
            focus_pending_ = false;
            if (PresetBridge::HasPreset(binding))
                focus(binding.preset_slot);
        }
    }
    voice_names_.Service(alive_, lv_tick_get());
    serviceDetail();
    syncCursor();
    serviceBank();
    if (deferred_voice_ >= 0 && ready()) {
        const auto voice = static_cast<uint8_t>(deferred_voice_);
        deferred_voice_ = -1;
        sendNewFromVoice(voice);
        return;
    }
    readNext();
    render();
}

void UIPresetsPage::finished(const PresetStatusMessage& status) {
    pending_id_ = 0;
    const bool ok = status.error == PRESET_OK;
    page_generation_.fill(0);  // re-read: the Tracks playing each Preset moved
    detail_ = PresetEditSyncMessage{};
    inter_mcu_request_track_binding(0xFF);
    bindings_at_ = lv_tick_get();
    char text[sizeof(message_)];
    const char* refused = PresetCommands::ErrorText(status.error);
    switch (status.op) {
        case PRESET_NEW:
            std::snprintf(
                text, sizeof(text), "%s", ok ? "Created. Edit adds Voices to it." : refused);
            break;
        case PRESET_DUPLICATE:
            if (ok)
                std::snprintf(text, sizeof(text), "Copied to slot %u.", status.slot + 1u);
            else
                std::snprintf(text, sizeof(text), "%s", refused);
            break;
        case PRESET_RENAME:
            std::snprintf(text, sizeof(text), "%s", ok ? "Renamed." : refused);
            break;
        case PRESET_REMOVE:
            if (ok)
                notePresetSlot(status.slot, 0);
            std::snprintf(text, sizeof(text), "%s", ok ? "Removed." : refused);
            break;
        case PRESET_UNASSIGN:
            std::snprintf(
                text, sizeof(text), "%s", ok ? "Unassigned; the Preset stays here." : refused);
            break;
        default:
            std::snprintf(text, sizeof(text), "%s", ok ? "Assigned." : refused);
    }
    setMessage(text);
    if (ok && status.slot < kSlots && status.op != PRESET_REMOVE)
        focus(status.slot);
    UINavigator::instance().refreshSoftkeys();
}

void UIPresetsPage::render() {
    if (!root_)
        return;
    char text[64];
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        auto& c = cells_[i];
        const uint8_t slot = static_cast<uint8_t>(page_ * kPageSlots + i);
        const auto& entry = slots_[slot];
        const bool has = occupied(slot);
        std::snprintf(text, sizeof(text), "%u", slot + 1);
        labelSet(c.number, text);
        labelSet(c.name, !known(slot) ? "" : has ? entry.name : "empty");
        size_t n = 0;
        text[0] = 0;
        if (!known(slot))
            n += std::snprintf(text, sizeof(text), "...");
        else if (has) {
            n += std::snprintf(text,
                               sizeof(text),
                               "%s %uv",
                               entry.type == PRESET_TYPE_DRUM ? "DRUM" : "KEYS",
                               entry.refs);
            for (uint8_t t = 0; t < 16 && n < sizeof(text) - 5; ++t)
                if (entry.tracks & (1u << t))
                    n += std::snprintf(text + n, sizeof(text) - n, " T%u", t + 1u);
        }
        const bool on = mode_ == Mode::Export && has && marked(slot);
        // One write per tick: setting the counts then "MARKED" would repaint
        // a marked card every service().
        labelSet(c.state, on ? "MARKED" : text);
        styleSetBgColor(c.card, on ? UI_COLOR_ACCENT : UI_COLOR_CARD);
        styleSetTextColor(c.name, on ? UI_COLOR_ACCENT_FG : has ? UI_COLOR_FG : UI_COLOR_DIMMER);
        styleSetTextColor(c.number, on ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM);
        styleSetTextColor(c.state, on ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM);
        cardSetFocus(c.card, slot == focus_);
    }
    segmentedSetChecked(page_strip_, page_);
    renderInspector();
    labelSet(
        hint_,
        !alive_                        ? "Audio engine disconnected"
        : pending_id_                  ? "Waiting for the audio engine..."
        : mode_ == Mode::Assign        ? "Choose a Track: tap it or turn the encoder."
        : mode_ == Mode::ConfirmRemove ? "Remove names the Tracks that go silent."
        : mode_ == Mode::Export
            ? "Tap Presets to mark them, then Export marked; or save the whole set."
            : "Turn to move; the other encoder turns pages. Push opens. Tap a Preset or page.");
}

void UIPresetsPage::renderTracks() {
    const bool picking = mode_ == Mode::Assign;
    for (uint8_t row = 0; row < 4; ++row) {
        auto& seg = track_rows_[row];
        if (!seg.well)
            continue;
        setHidden(seg.well, !picking);
        segmentedSetChecked(seg, picking && track_ / 4 == row ? track_ % 4 : -1);
    }
}

void UIPresetsPage::renderInspector() {
    char text[sizeof(message_)];
    const auto& entry = slots_[focus_];
    if (!known(focus_))
        labelSet(preset_label_, "reading...");
    else
        labelSet(preset_label_, entry.id ? entry.name : "empty");
    if (occupied(focus_)) {
        std::snprintf(text,
                      sizeof(text),
                      "Slot %u  %s\n%u Voice%s",
                      focus_ + 1u,
                      entry.type == PRESET_TYPE_DRUM ? "Drum" : "Melodic",
                      entry.refs,
                      entry.refs == 1 ? "" : "s");
    } else
        std::snprintf(text, sizeof(text), "Slot %u", focus_ + 1u);
    labelSet(info_label_, text);

    const bool browsing = mode_ == Mode::Browse;
    setHidden(voices_caption_, !browsing);
    setHidden(voices_label_, !browsing);
    setHidden(tracks_caption_, !browsing);
    setHidden(tracks_label_, !browsing);
    setHidden(pool_caption_, !browsing);
    setHidden(count_label_, !browsing);
    if (browsing) {
        voicesText(text, sizeof(text));
        labelSet(voices_label_, text);
        char tracks[48]{};
        if (occupied(focus_) && entry.tracks) {
            appendTracks(tracks, sizeof(tracks), 0, entry.tracks);
            labelSet(tracks_label_, tracks + 1);  // past the leading space
        } else
            labelSet(tracks_label_, occupied(focus_) ? "No Track" : "");
        std::snprintf(text, sizeof(text), "%u / %u", count_, kSlots);
        labelSet(count_label_, generation_ ? text : "reading...");
    }
    renderTracks();
    static const char* const captions[] = {
        "LAST RESULT", "ASSIGN TO TRACK", "WILL REMOVE", "SAVE AS BANK"};
    labelSet(detail_caption_, captions[static_cast<int>(mode_)]);
    const int detail_y = browsing ? kBlockY + 332 : kBlockY;
    if (lv_obj_get_y(detail_caption_) != detail_y)
        lv_obj_set_y(detail_caption_, detail_y);
    const int label_y = browsing                ? detail_y + 24
                        : mode_ == Mode::Assign ? detail_y + 24 + 4 * kPickerRowH + UI_GUTTER
                                                : detail_y + 24;
    if (lv_obj_get_y(detail_label_) != label_y)
        lv_obj_set_y(detail_label_, label_y);
    detailText(text, sizeof(text));
    labelSet(detail_label_, text);
}

// One line per ref: its row, Voice name and Pool slot.
size_t UIPresetsPage::voicesText(char* out, size_t cap) {
    out[0] = 0;
    const auto& entry = slots_[focus_];
    if (!occupied(focus_))
        return 0;
    if (detail_.id != entry.id || detail_.slot != focus_)
        return static_cast<size_t>(std::snprintf(out, cap, "reading..."));
    if (!detail_.count)
        return static_cast<size_t>(std::snprintf(out, cap, "No Voices yet."));
    size_t n = 0;
    for (uint8_t i = 0; i < detail_.count && n < cap; ++i) {
        const uint8_t voice = detail_.refs[i].voice;
        const char* name = voice_names_.Name(voice);
        n += std::snprintf(out + n,
                           cap - n,
                           "%s%u  %s  (%u)",
                           i ? "\n" : "",
                           i + 1u,
                           name && name[0] ? name : (name ? "empty slot" : "..."),
                           voice + 1u);
    }
    return n;
}

// What the pending choice will do, naming the Tracks it changes.
size_t UIPresetsPage::detailText(char* out, size_t cap) const {
    const auto& entry = slots_[focus_];
    switch (mode_) {
        case Mode::Assign: {
            TrackBindingMessage binding;
            const bool bound =
                inter_mcu_get_track_binding(track_, &binding) && PresetBridge::HasPreset(binding);
            if (bound && binding.preset_id == entry.id)
                return static_cast<size_t>(
                    std::snprintf(out,
                                  cap,
                                  "T%u plays %s now. Unassign leaves it empty.",
                                  track_ + 1u,
                                  entry.name));
            if (bound)
                return static_cast<size_t>(
                    std::snprintf(out,
                                  cap,
                                  "T%u plays %.20s now (slot %u).\nIt will play %s.",
                                  track_ + 1u,
                                  binding.name,
                                  binding.preset_slot + 1u,
                                  entry.name));
            return static_cast<size_t>(std::snprintf(
                out, cap, "T%u is empty.\nIt will play %s.", track_ + 1u, entry.name));
        }
        case Mode::ConfirmRemove: {
            size_t n = static_cast<size_t>(
                std::snprintf(out,
                              cap,
                              "Remove %s from slot %u. Its Voices stay in the Voice Pool.",
                              entry.name,
                              focus_ + 1u));
            if (entry.tracks) {
                n += static_cast<size_t>(
                    std::snprintf(out + n, cap - n, "\nThese Tracks go silent:"));
                n = appendTracks(out, cap, n, entry.tracks);
            }
            return n;
        }
        case Mode::Export: {
            const unsigned n = markedCount();
            return static_cast<size_t>(std::snprintf(
                out,
                cap,
                "%u Preset%s marked.\nExport marked saves those Presets and the Voices they "
                "name. Whole set saves every Preset and every Voice, including Voices no Preset "
                "uses.",
                n,
                n == 1 ? "" : "s"));
        }
        default:
            return static_cast<size_t>(std::snprintf(out, cap, "%s", message_));
    }
}

void UIPresetsPage::focus(int slot) {
    focus_ = static_cast<uint8_t>((slot % kSlots + kSlots) % kSlots);
    cursor_pending_ = true;
    voice_fill_ = false;
    if (focus_ / kPageSlots != page_)
        showPage(static_cast<uint8_t>(focus_ / kPageSlots));
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPresetsPage::showPage(uint8_t page) {
    page_ = static_cast<uint8_t>(page % kPages);
    if (focus_ / kPageSlots != page_)
        focus_ = static_cast<uint8_t>(page_ * kPageSlots);
    requested_at_ = 0;  // read the new page now
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPresetsPage::setMode(Mode mode) {
    mode_ = mode;
    UINavigator::instance().setShift(false);
    if (mode == Mode::Export)
        std::memset(marks_, 0, sizeof(marks_));
    if (mode == Mode::Assign) {
        track_ = getCurrentTrack() < 16 ? getCurrentTrack() : 0;
        inter_mcu_request_track_binding(0xFF);
        bindings_at_ = lv_tick_get();
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPresetsPage::pickTrack(uint8_t track) {
    if (mode_ != Mode::Assign || track >= 16)
        return;
    track_ = track;
    render();
    UINavigator::instance().refreshSoftkeys();
}
bool UIPresetsPage::marked(uint8_t slot) const {
    return slot < kSlots && ((marks_[slot / 32] >> (slot % 32)) & 1u);
}
void UIPresetsPage::mark(uint8_t slot, bool on) {
    if (slot >= kSlots)
        return;
    const uint32_t bit = 1u << (slot % 32);
    marks_[slot / 32] = on ? marks_[slot / 32] | bit : marks_[slot / 32] & ~bit;
}
uint8_t UIPresetsPage::markedCount() const {
    uint8_t count = 0;
    for (uint8_t slot = 0; slot < kSlots; ++slot)
        count += marked(slot);
    return count;
}
// A tap on the page strip lands on the same cell of that page, as NAV_B does.
void UIPresetsPage::stripTapped(uint8_t page) {
    if (sheet_.open() || page >= kPages || (mode_ != Mode::Browse && mode_ != Mode::Export))
        return;
    focus(page * kPageSlots + focus_ % kPageSlots);
}
void UIPresetsPage::tapped(uint8_t slot) {
    if (mode_ == Mode::Export) {
        // Marking Presets for Export selected: a tap focuses the slot and toggles its mark.
        focus(slot);
        if (occupied(slot))
            mark(slot, !marked(slot));
        render();
        UINavigator::instance().refreshSoftkeys();
        return;
    }
    if (mode_ != Mode::Browse)
        return;  // the choice is pinned to the focused Preset
    focus(slot);
}

void UIPresetsPage::send(PresetOpMessage& request, const char* doing) {
    if (!request.request_id)
        request.request_id = nextId();
    if (inter_mcu_send_preset_op(request) != ESP_OK) {
        setMessage("Link busy, or the command was invalid. Try again.");
    } else {
        pending_id_ = request.request_id;
        pending_op_ = request.op;
        pending_at_ = lv_tick_get();
        setMessage(doing);
    }
    mode_ = Mode::Browse;
    render();
    UINavigator::instance().refreshSoftkeys();
}

// Assign puts the focused Preset on the picked Track; choosing the Preset the
// Track already plays unassigns it. The picker has already named what the
// Track plays now, so the confirmation to replace it is this key press.
void UIPresetsPage::sendAssign() {
    if (!ready() || !occupied(focus_))
        return;
    TrackBindingMessage binding;
    const bool have = inter_mcu_get_track_binding(track_, &binding);
    if (!have)
        return;
    const auto& entry = slots_[focus_];
    if (PresetBridge::HasPreset(binding) && binding.preset_id == entry.id) {
        PresetOpMessage request;
        if (!PresetBridge::UnassignTrack(nextId(), track_, binding, &request)) {
            setMessage("That Track's Preset is not known yet. Try again.");
            mode_ = Mode::Browse;
            render();
            UINavigator::instance().refreshSoftkeys();
            return;
        }
        send(request, "Unassigning...");
        return;
    }
    auto request = PresetCommands::Assign(nextId(), focus_, entry, track_, &binding);
    send(request, "Assigning...");
}

void UIPresetsPage::sendNamed(Sheet mode, const char* name) {
    if (mode == Sheet::SaveBank || mode == Sheet::ExportMarked) {
        sendSaveBank(name, mode == Sheet::ExportMarked);
        return;
    }
    if (!IsValidPresetName(name)) {
        setMessage("Use letters, numbers, spaces, hyphens or underscores.");
        render();
        return;
    }
    if (!ready())
        return;
    if (mode == Sheet::Rename) {
        if (!occupied(focus_))
            return;
        auto request = PresetCommands::Rename(nextId(), focus_, slots_[focus_], name);
        send(request, "Renaming...");
        return;
    }
    // The focused slot when it is empty, otherwise the first free one.
    auto request =
        PresetCommands::NewEmpty(nextId(), occupied(focus_) ? PRESET_FIRST_FREE : focus_, name);
    send(request, "Creating...");
}

// Save as Bank runs as a Bank job: read the open Bank's revision (a GET), send the
// save, then follow its completion through MSG_BANK_STATUS. `marked_only` sends the
// marked Presets (Export selected: those Presets and the Voices they name); otherwise
// the selection is empty, which is the whole set: every Preset and every Voice.
void UIPresetsPage::sendSaveBank(const char* name, bool marked_only) {
    if (!WaveX::BankFile::ValidName(name)) {
        setMessage("Use 1-23 letters/numbers, spaces, hyphens or underscores.");
        render();
        return;
    }
    if (!ready() || !count_ || (marked_only && !markedCount()))
        return;
    std::snprintf(export_name_, sizeof(export_name_), "%s", name);
    if (marked_only)
        std::memcpy(export_selection_, marks_, sizeof(export_selection_));
    else
        std::memset(export_selection_, 0, sizeof(export_selection_));
    BankOpMessage request;  // BANK_GET: the status carries the open Bank's revision
    request.request_id = bank_read_id_ = nextId();
    bank_at_ = lv_tick_get();
    if (inter_mcu_send_bank_op(request) != ESP_OK) {
        bank_read_id_ = 0;
        setMessage("Link busy. Try again.");
    } else
        setMessage(marked_only ? "Saving the marked Presets and their Voices as a new Bank..."
                               : "Saving every Preset and every Voice as a new Bank...");
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIPresetsPage::serviceBank() {
    if (!bank_read_id_ && !export_id_)
        return;
    BankStatusMessage bank;
    if (!inter_mcu_get_bank_status(&bank)) {
        if (since(bank_at_) > 3000) {
            bank_read_id_ = export_id_ = 0;
            setMessage("The Bank state was not confirmed. Check the Banks page.");
            UINavigator::instance().refreshSoftkeys();
        }
        return;
    }
    if (bank_read_id_ && bank.request_id == bank_read_id_) {
        bank_read_id_ = 0;
        BankExportMessage request;
        request.request_id = export_id_ = nextId();
        request.revision = bank.revision;
        detail::CopyWireString(request.name, sizeof(request.name), export_name_);
        std::memcpy(request.selection, export_selection_, sizeof(request.selection));
        bank_at_ = lv_tick_get();
        if (inter_mcu_send_bank_export(request) != ESP_OK) {
            export_id_ = 0;
            setMessage("Link busy. Try again.");
        }
        UINavigator::instance().refreshSoftkeys();
        return;
    }
    if (export_id_ && !bank.busy && bank.completed_request_id == export_id_ &&
        bank.completed_op == BANK_EXPORT) {
        export_id_ = 0;
        char text[sizeof(message_)];
        if (bank.error == BANK_OK) {
            if (mode_ == Mode::Export)
                mode_ = Mode::Browse;  // done; a failure stays here so the name can be retried
            const int n = std::snprintf(text,
                                        sizeof(text),
                                        "Saved %u Preset%s and %u Voice%s as a new Bank, now "
                                        "open on the Banks page.",
                                        bank.presets,
                                        bank.presets == 1 ? "" : "s",
                                        bank.voices,
                                        bank.voices == 1 ? "" : "s");
            if (bank.omitted && n > 0 && static_cast<size_t>(n) < sizeof(text))
                std::snprintf(text + n,
                              sizeof(text) - n,
                              " %u Voice%s the marked Presets do not use %s left out.",
                              bank.omitted,
                              bank.omitted == 1 ? "" : "s",
                              bank.omitted == 1 ? "was" : "were");
        } else
            std::snprintf(text,
                          sizeof(text),
                          "%s",
                          bank.error == BANK_EXISTS     ? "That Bank name already exists."
                          : bank.error == BANK_NO_SPACE ? "Not enough free space on the card."
                          : bank.error == BANK_BUSY
                              ? "Another storage operation is busy. Try again."
                              : "Save as Bank failed. Nothing was saved.");
        setMessage(text);
        UINavigator::instance().refreshSoftkeys();
    } else if (export_id_ && since(bank_at_) > 30000) {
        export_id_ = 0;
        setMessage("Save as Bank not confirmed. Check the Banks page.");
        UINavigator::instance().refreshSoftkeys();
    }
}

void UIPresetsPage::sendNewFromVoice(uint8_t voice_slot) {
    auto request = PresetCommands::NewFromVoice(
        nextId(), voice_slot, occupied(focus_) ? PRESET_FIRST_FREE : focus_);
    send(request, "Creating from the Voice...");
}

void UIPresetsPage::openSheet(Sheet mode) {
    if (sheet_.open() || !ready())
        return;
    sheet_mode_ = mode;
    UINavigator::instance().setShift(false);
    NameSheetConfig cfg;
    cfg.initial = mode == Sheet::Rename ? slots_[focus_].name : "";
    cfg.placeholder = mode == Sheet::New            ? "Name for a new, empty Preset"
                      : mode == Sheet::SaveBank     ? "New Bank name for the whole set"
                      : mode == Sheet::ExportMarked ? "New Bank name for the marked Presets"
                                                    : "Preset name";
    const bool file_name = mode == Sheet::SaveBank || mode == Sheet::ExportMarked;
    cfg.accepted = file_name ? kNameSheetFileChars : kPresetNameChars;
    cfg.max_len = 23;
    sheet_ = nameSheetOpen(
        root_,
        cfg,
        [this](const char* text) {
            char name[24];
            std::snprintf(name, sizeof(name), "%s", text);
            const Sheet mode = sheet_mode_;
            sheet_mode_ = Sheet::None;
            nameSheetClose(sheet_);
            sendNamed(mode, name);
        },
        [this] {
            sheet_mode_ = Sheet::None;
            nameSheetClose(sheet_);
            UINavigator::instance().refreshSoftkeys();
        });
    UINavigator::instance().refreshSoftkeys();
}

// Edit: the focused Preset becomes the cursor Preset (with its first Voice, once the
// Preset's refs are read) and Preset -> Edit opens on it.
bool UIPresetsPage::openEditor() {
    if (!ready() || !occupied(focus_))
        return false;
    const auto& entry = slots_[focus_];
    const auto& now = getCurrentPreset();
    if (!now.valid() || now.slot != focus_ || now.id != entry.id) {
        CursorObject preset;
        preset.slot = focus_;
        preset.id = entry.id;
        std::snprintf(preset.name, sizeof(preset.name), "%s", entry.name);
        setCurrentPreset(preset, CursorObject{});
        cursor_pending_ = true;  // fill in the first Voice when the refs arrive
    }
    return UINavigator::instance().openModeTab(UiMode::Preset, modetab::kPresetEdit);
}

bool UIPresetsPage::canEdit() const {
    return mode_ == Mode::Browse && !sheet_.open() && ready() && occupied(focus_);
}
bool UIPresetsPage::onEdit() {
    return canEdit() && openEditor();
}

void UIPresetsPage::tick(lv_timer_t* timer) {
    static_cast<UIPresetsPage*>(lv_timer_get_user_data(timer))->service();
}
void UIPresetsPage::cellClicked(lv_event_t* event) {
    auto& cell = *static_cast<Cell*>(lv_event_get_user_data(event));
    auto& self = *cell.owner;
    if (self.sheet_.open())
        return;
    self.tapped(static_cast<uint8_t>(self.page_ * kPageSlots + cell.index));
}
void UIPresetsPage::onInput(const InputEvent& event) {
    if (sheet_.open())
        return;
    if (event.steps()) {
        // NAV_A moves one slot (one Track in Assign); NAV_B moves a 16-slot page (a row of
        // four Tracks), landing on the same cell of the next page.
        const bool b = event.isNavBTurn();
        if (mode_ == Mode::Assign)
            pickTrack(static_cast<uint8_t>((track_ + event.steps() * (b ? 4 : 1) % 16 + 16) % 16));
        else if (mode_ == Mode::Browse || mode_ == Mode::Export)
            focus(focus_ + event.steps() * (b ? kPageSlots : 1));
    } else if (event.isPush()) {
        // Either push opens or runs the selection: Export marks the Preset, Assign runs the
        // main key, and Browse opens the Preset (EDIT) or, on an empty slot, offers the import.
        switch (mode_) {
            case Mode::Export:
                tapped(focus_);
                break;
            case Mode::Assign:
                press(getSoftkeys(), 5);
                break;
            case Mode::Browse:
                if (canEdit())
                    onEdit();
                else if (known(focus_) && !occupied(focus_))
                    press(getSoftkeys(), 5);  // Import...
                break;
            default:
                break;
        }
    }
}

std::array<Softkey, NUM_SOFTKEYS> UIPresetsPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    if (sheet_.open()) {
        keys[0] = {"Cancel", [this] { nameSheetCancel(sheet_); }};
        keys[5] = {
            "Confirm", [this] { nameSheetConfirm(sheet_); }, true, "", false, SoftkeyRole::Primary};
        return keys;
    }
    const auto cancel = [this] {
        mode_ = Mode::Browse;
        setMessage("Cancelled. Nothing changed.");
        render();
        UINavigator::instance().refreshSoftkeys();
    };
    const bool have = ready() && occupied(focus_);
    switch (mode_) {
        case Mode::Assign: {
            TrackBindingMessage binding;
            const bool known_binding = inter_mcu_get_track_binding(track_, &binding);
            const bool plays = known_binding && PresetBridge::HasPreset(binding);
            char label[24];
            if (plays && binding.preset_id == slots_[focus_].id)
                std::snprintf(label, sizeof(label), "Unassign T%u", track_ + 1u);
            else
                std::snprintf(label,
                              sizeof(label),
                              "%s T%u",
                              plays ? "Replace on" : "Assign to",
                              track_ + 1u);
            keys[0] = {"Cancel", cancel};
            keys[5] = {label,
                       [this] { sendAssign(); },
                       have && known_binding,
                       "Reading the Track's Preset",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        case Mode::Export: {
            const bool any = ready() && markedCount() != 0;
            keys[0] = {"Cancel", cancel};
            keys[1] = {marked(focus_) ? "Unmark" : "Mark",
                       [this] { tapped(focus_); },
                       have,
                       "Focus a Preset first"};
            keys[2] = {"Mark all", [this] {
                           for (uint8_t slot = 0; slot < kSlots; ++slot)
                               if (occupied(slot))
                                   mark(slot, true);
                           render();
                           UINavigator::instance().refreshSoftkeys();
                       }};
            keys[3] = {"Clear marks",
                       [this] {
                           std::memset(marks_, 0, sizeof(marks_));
                           render();
                           UINavigator::instance().refreshSoftkeys();
                       },
                       markedCount() != 0,
                       "Nothing marked"};
            keys[4] = {"Whole set...",
                       [this] { openSheet(Sheet::SaveBank); },
                       ready() && count_ > 0,
                       "No Presets to save"};
            keys[5] = {"Export marked...",
                       [this] { openSheet(Sheet::ExportMarked); },
                       any,
                       "Mark Presets first",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        case Mode::ConfirmRemove:
            keys[0] = {"Cancel", cancel};
            keys[5] = {"Remove",
                       [this] {
                           if (!ready() || !occupied(focus_))
                               return;
                           auto request = PresetCommands::Remove(nextId(), focus_, slots_[focus_]);
                           send(request, "Removing...");
                       },
                       have,
                       "Waiting for the audio engine",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        default:
            break;
    }
    // Browse. Slot 0 jumps to the Voices view, slot 5 is the main commit (Assign, or Import
    // on an empty slot); the encoders cross all eight pages, so there is no page key.
    const bool empty_known = known(focus_) && !occupied(focus_);
    keys[0] = {"Voices",
               [] { UINavigator::instance().openModeTab(UiMode::Voice, modetab::kVoiceVoices); }};
    keys[1] = {"Edit", [this] { openEditor(); }, have, "Focus a Preset first"};
    keys[2] = {"New...",
               [this] { openSheet(Sheet::New); },
               ready() && count_ < kSlots,
               count_ >= kSlots ? "All 128 slots are in use" : "Reading the Presets"};
    keys[3] = {"Duplicate",
               [this] {
                   if (!ready() || !occupied(focus_))
                       return;
                   auto request = PresetCommands::Duplicate(
                       nextId(), focus_, slots_[focus_], slots_[focus_].name);
                   send(request, "Duplicating...");
               },
               have && count_ < kSlots,
               count_ >= kSlots ? "All 128 slots are in use" : "Focus a Preset first"};
    keys[4] = {"Save as Bank...",
               [this] { setMode(Mode::Export); },
               ready() && count_ > 0,
               count_ ? "Reading the Presets" : "No Presets to save"};
    if (empty_known)  // an empty slot takes a Preset from a Bank
        keys[5] = {"Import...",
                   [this] {
                       if (ready())
                           UINavigator::instance().push(createBankImportPage(focus_));
                   },
                   ready(),
                   "Reading the Presets",
                   false,
                   SoftkeyRole::Primary};
    else
        keys[5] = {"Assign...",
                   [this] { setMode(Mode::Assign); },
                   have,
                   "Focus a Preset first",
                   false,
                   SoftkeyRole::Primary};
    return keys;
}

std::array<Softkey, NUM_SOFTKEYS> UIPresetsPage::getShiftedSoftkeys() {
    // Only Browse has a Shift row, and it holds the less frequent actions.
    if (sheet_.open() || mode_ != Mode::Browse)
        return {};
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool room = ready() && count_ < kSlots;
    keys[1] = {"New from Voice...",
               [this] {
                   if (!ready())
                       return;
                   UINavigator::instance().setShift(false);
                   // The picker closes before it calls back, so the Voice waits for
                   // this page's fresh view of the Pool.
                   UINavigator::instance().push(
                       createVoicePickerPage([this](uint8_t voice) { deferred_voice_ = voice; },
                                             "Pick the Voice the new Preset starts with"));
               },
               room,
               count_ >= kSlots ? "All 128 slots are in use" : "Reading the Presets"};
    keys[2] = {"Rename...",
               [this] { openSheet(Sheet::Rename); },
               ready() && occupied(focus_),
               "Focus a Preset first"};
    keys[3] = {"Remove...",
               [this] { setMode(Mode::ConfirmRemove); },
               ready() && occupied(focus_),
               "Focus a Preset first"};
    keys[4] = {"Import...",
               [this] {
                   if (ready())
                       UINavigator::instance().openModeTab(UiMode::Preset, modetab::kPresetBanks);
               },
               ready(),
               "Reading the Presets"};
    return keys;
}

size_t UIPresetsPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "presetready", ready());
    len = AppendKvInt(out, cap, len, "presetpage", page_ + 1);
    len = AppendKvInt(out, cap, len, "presetfocus", focus_ + 1);
    len = AppendKvInt(out, cap, len, "presetcount", count_);
    len = AppendKvInt(out, cap, len, "presetmode", static_cast<int>(mode_));
    len = AppendKvInt(out, cap, len, "presetmarked", markedCount());
    len = AppendKvInt(out, cap, len, "presettrack", track_ + 1);
    len = AppendKvInt(out, cap, len, "presetpending", pending_id_ != 0);
    len = AppendKvInt(out, cap, len, "presetbankbusy", export_id_ != 0 || bank_read_id_ != 0);
    len = AppendKvText(out, cap, len, "presetmsg", message_);
    return AppendKvText(out, cap, len, "presetname", occupied(focus_) ? slots_[focus_].name : "");
}

// FOCUS <n> focuses Preset slot n (1-128); TRACK <n> picks Assign's Track
// (1-16); MARK <n> marks or unmarks Preset n in the export mode; NAME <text> fills an
// open name sheet.
bool UIPresetsPage::consoleCommand(const char* args, char* reply, size_t cap) {
    if (!args || !root_)
        return false;
    if (std::strncmp(args, "FOCUS ", 6) == 0) {
        const int slot = std::atoi(args + 6) - 1;
        if (slot < 0 || slot >= kSlots)
            return false;
        tapped(static_cast<uint8_t>(slot));
        std::snprintf(reply, cap, "ok");
        return true;
    }
    if (std::strncmp(args, "MARK ", 5) == 0 && mode_ == Mode::Export) {
        const int slot = std::atoi(args + 5) - 1;
        if (slot < 0 || slot >= kSlots || !occupied(static_cast<uint8_t>(slot)))
            return false;
        tapped(static_cast<uint8_t>(slot));
        std::snprintf(reply, cap, "ok");
        return true;
    }
    if (std::strncmp(args, "TRACK ", 6) == 0 && mode_ == Mode::Assign) {
        const int track = std::atoi(args + 6) - 1;
        if (track < 0 || track >= 16)
            return false;
        pickTrack(static_cast<uint8_t>(track));
        std::snprintf(reply, cap, "ok");
        return true;
    }
    if (std::strncmp(args, "NAME ", 5) == 0 && sheet_.open()) {
        lv_textarea_set_text(sheet_.input, args + 5);
        std::snprintf(reply, cap, "ok");
        return true;
    }
    return false;
}

std::shared_ptr<UIPage> createPresetsPage(bool from_track) {
    return std::make_shared<UIPresetsPage>(from_track);
}
}  // namespace wavex_ui
