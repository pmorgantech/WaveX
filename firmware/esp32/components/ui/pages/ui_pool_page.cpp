#include "ui/ui_pool_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/preset_bridge.h"
#include "ui/ui_navigator.h"
#include "ui/ui_presets_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace wavex_ui {
// Only the browser's factory is used here; ui/ui_sample_browser.h pulls in
// FreeRTOS types that are not buildable on the widget-test host.
std::shared_ptr<UIPage> createVoiceImportPage(uint8_t pool_slot);
using namespace WaveX::Protocol;
namespace {
constexpr int kInspectorW = 360;
constexpr int kPageStripH = 48;
constexpr uint32_t kFreshMs = 1500;
constexpr uint32_t kReadMs = 50;
constexpr uint32_t kRefreshMs = 300;
constexpr uint32_t kPendingMs = 5000;
constexpr uint32_t kMemoryMs = 1000;
constexpr uint32_t kBindingsMs = 1000;
constexpr uint8_t kNone = 0xFF;
// Runs a softkey the way a press would, so an encoder push and the key cannot drift apart.
void press(const std::array<Softkey, NUM_SOFTKEYS>& keys, size_t slot) {
    if (keys[slot].enabled && keys[slot].onPress)
        keys[slot].onPress();
}
const char* const kVoiceNameChars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_";
uint32_t nextId() {
    static uint32_t id = 0;
    if (!id)
        id = esp_random();
    if (++id == 0)
        ++id;
    return id;
}
unsigned tenthsMiB(uint64_t bytes) {
    return static_cast<unsigned>((bytes * 10 + 524288) / 1048576);
}
uint32_t since(uint32_t then) {
    return static_cast<uint32_t>(lv_tick_get() - then);
}
const char* errorText(uint8_t error) {
    switch (error) {
        case POOL_BUSY:
            return "Another Bank, Project or card operation is busy. Try again when it finishes.";
        case POOL_STALE:
            return "The sounds changed. Review them and try again.";
        case POOL_EMPTY_SLOT:
            return "That slot is empty now.";
        case POOL_FULL:
            return "All 128 slots are in use. Remove a sound first.";
        case POOL_CONFIRM_REQUIRED:
            return "That needs confirmation.";
        case POOL_AUDIO_BUSY:
            return "Audio stop was not acknowledged. Nothing changed.";
        case POOL_NO_MEMORY:
            return "Sample memory is unavailable on this boot.";
        default:
            return "The audio engine refused the command.";
    }
}
const char* presetErrorText(uint8_t error) {
    switch (error) {
        case PRESET_BUSY:
            return "Another Bank, Project or card operation is busy. Try again when it finishes.";
        case PRESET_STALE:
            return "The Track or sound changed. Review them and try again.";
        case PRESET_EMPTY_SLOT:
            return "That Preset is gone.";
        case PRESET_FULL:
            return "All 128 Preset slots are in use.";
        case PRESET_CONFIRM_REQUIRED:
            return "That needs confirmation.";
        case PRESET_AUDIO_BUSY:
            return "Audio stop was not acknowledged. Nothing changed.";
        case PRESET_NO_MEMORY:
            return "Preset memory is unavailable on this boot.";
        case PRESET_TOO_MANY_KEYS:
            return "That sound has too many zones to play on a Track.";
        case PRESET_BAD_REF:
            return "That sound is not available.";
        default:
            return "The audio engine refused the command.";
    }
}
// Copies keep the source name when it is a valid Voice name; imported
// names may contain other characters, which become underscores.
void copyName(const char* source, char (&out)[24]) {
    size_t n = 0;
    for (; source[n] && n < sizeof(out) - 1; ++n) {
        const char c = source[n];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
        out[n] = ok ? c : '_';
    }
    out[n] = 0;
    while (n && out[n - 1] == ' ')
        out[--n] = 0;
    if (!IsValidVoiceName(out))
        std::snprintf(out, sizeof(out), "%s", "Copy");
}
}  // namespace

UIPoolPage::UIPoolPage(PickCallback pick, const char* prompt) : pick_(std::move(pick)) {
    std::snprintf(prompt_, sizeof(prompt_), "%s", prompt ? prompt : "");
    mode_ = Mode::Pick;
}

UIPoolPage::UIPoolPage(const PresetEditOpMessage& target)
    : UIPoolPage([](uint8_t) {}, "Play a Voice, then Use or Cancel") {
    preview_mode_ = true;
    preview_target_.preset = target.slot;
    preview_target_.preset_id = target.id;
    preview_target_.preset_revision = target.revision;
    preview_target_.index = target.index;
    preview_target_.track = getCurrentTrack();
    const auto session = inter_mcu_sample_session();
    preview_target_.boot_id = session.boot;
    preview_epoch_ = session.epoch;
}
bool UIPoolPage::canLeave() {
    return !preview_pending_ || preview_op_ != VOICE_PREVIEW_USE;
}
void UIPoolPage::onTrackChanged() {
    if (preview_mode_) {
        cancelPreview();
        preview_target_.boot_id = 0;
        setMessage("Track changed. Reopen the Voice picker to preview.");
    }
}
void UIPoolPage::onEnter(lv_obj_t* parent) {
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
    int y = UI_PADDING_MEDIUM;
    capsLabelCreate(inspector_, "SOUND", UI_PADDING_MEDIUM, y);
    sound_label_ = lv_label_create(inspector_);
    lv_obj_set_style_text_font(sound_label_, UI_FONT_TITLE, 0);
    lv_obj_set_style_text_color(sound_label_, UI_COLOR_FG, 0);
    lv_label_set_long_mode(sound_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(sound_label_, inner_w);
    lv_obj_set_pos(sound_label_, UI_PADDING_MEDIUM, y + 24);
    info_label_ = lv_label_create(inspector_);
    lv_obj_set_style_text_font(info_label_, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(info_label_, UI_COLOR_DIM, 0);
    lv_label_set_long_mode(info_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(info_label_, inner_w);
    lv_obj_set_pos(info_label_, UI_PADDING_MEDIUM, y + 62);
    y += 120;
    capsLabelCreate(inspector_, "POOL", UI_PADDING_MEDIUM, y);
    count_label_ = lv_label_create(inspector_);
    lv_obj_set_style_text_font(count_label_, UI_FONT_MONO_VALUE, 0);
    lv_obj_set_style_text_color(count_label_, UI_COLOR_FG, 0);
    lv_obj_set_pos(count_label_, UI_PADDING_MEDIUM, y + 24);
    y += 70;
    capsLabelCreate(inspector_, "SAMPLE MEMORY", UI_PADDING_MEDIUM, y);
    memory_bar_ = lv_bar_create(inspector_);
    lv_bar_set_range(memory_bar_, 0, 1000);
    lv_obj_set_size(memory_bar_, inner_w, 12);
    lv_obj_set_pos(memory_bar_, UI_PADDING_MEDIUM, y + 28);
    lv_obj_set_style_bg_color(memory_bar_, UI_COLOR_CARD_ALT, LV_PART_MAIN);
    lv_obj_set_style_bg_color(memory_bar_, UI_COLOR_METER, LV_PART_INDICATOR);
    lv_obj_remove_flag(memory_bar_, LV_OBJ_FLAG_CLICKABLE);
    memory_label_ = lv_label_create(inspector_);
    lv_obj_set_style_text_font(memory_label_, UI_FONT_MONO_SMALL, 0);
    lv_obj_set_style_text_color(memory_label_, UI_COLOR_DIM, 0);
    lv_obj_set_pos(memory_label_, UI_PADDING_MEDIUM, y + 48);
    y += 86;
    detail_caption_ = capsLabelCreate(inspector_, "LAST RESULT", UI_PADDING_MEDIUM, y);
    // Assign's Track picker: four rows of four, sharing the detail area.
    for (uint8_t row = 0; row < 4; ++row) {
        char labels[4][4];
        const char* map[4];
        for (uint8_t i = 0; i < 4; ++i) {
            std::snprintf(labels[i], sizeof(labels[i]), "T%u", row * 4 + i + 1);
            map[i] = labels[i];
        }
        track_rows_[row] =
            segmentedCreate(inspector_, UI_PADDING_MEDIUM, y + 24 + row * 46, inner_w, 40, map, 4);
        segmentedSetOnSelect(track_rows_[row],
                             [this, row](int i) { pickTrack(static_cast<uint8_t>(row * 4 + i)); });
    }
    detail_label_ = lv_label_create(inspector_);
    lv_obj_set_style_text_font(detail_label_, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(detail_label_, UI_COLOR_FG, 0);
    lv_label_set_long_mode(detail_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(detail_label_, inner_w);
    lv_obj_set_pos(detail_label_, UI_PADDING_MEDIUM, y + 24);
    if (preview_mode_) {
        const char* names[] = {"C4", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        const int key_w = (inner_w - 3 * UI_PADDING_SMALL) / 4;
        for (uint8_t i = 0; i < preview_keys_.size(); ++i) {
            auto* button = lv_button_create(inspector_);
            ui_theme_apply_button_style(button, false);
            lv_obj_set_size(button, key_w, 48);
            lv_obj_set_pos(button,
                           UI_PADDING_MEDIUM + (i % 4) * (key_w + UI_PADDING_SMALL),
                           y + 28 + (i / 4) * 58);
            auto* label = lv_label_create(button);
            lv_label_set_text(label, names[i]);
            lv_obj_center(label);
            preview_keys_[i] = {this, i, label};
            lv_obj_add_event_cb(button, previewKeyEvent, LV_EVENT_ALL, &preview_keys_[i]);
        }
    }
    hint_ = hintCreate(root_);

    if (mode_ != Mode::Pick) {
        // Open on the cursor Voice's slot; entering never moves the cursor itself.
        const auto& voice = getCurrentVoice();
        if (voice.valid() && voice.slot < kSlots) {
            focus_ = voice.slot;
            page_ = static_cast<uint8_t>(voice.slot / kPageSlots);
        }
    }
    page_generation_.fill(0);
    setMessage(
        "Tap a sound to focus it. Assign puts it on a Track, Import fills an empty slot; Shift: "
        "copy, move, remove.");
    alive_ = inter_mcu_backend_link_alive();
    backend_epoch_ = inter_mcu_sample_session().epoch;
    if (alive_) {
        inter_mcu_request_track_binding(0xFF);
        inter_mcu_request_sample_mem_status();
        bindings_at_ = memory_at_ = lv_tick_get();
        sendRead(page_);
    }
    timer_ = lv_timer_create(tick, 100, this);
    render();
}

void UIPoolPage::onExit() {
    cancelPreview();
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    nameSheetClose(sheet_);
    if (root_)
        lv_obj_delete(root_);
    root_ = inspector_ = sound_label_ = info_label_ = count_label_ = nullptr;
    memory_bar_ = memory_label_ = detail_caption_ = detail_label_ = hint_ = nullptr;
    page_strip_ = Segmented{};
    for (auto& row: track_rows_)
        row = Segmented{};
    for (auto& c: cells_)
        c.card = c.number = c.name = c.state = nullptr;
    mode_ = pick_ ? Mode::Pick : Mode::Browse;
    sheet_mode_ = Sheet::None;
}

bool UIPoolPage::known(uint8_t slot) const {
    return slot < kSlots && page_generation_[slot / kPageSlots] != 0;
}
bool UIPoolPage::ready() const {
    return alive_ && page_generation_[page_] == generation_ && generation_ &&
           since(received_at_) < kFreshMs && !pending_id_;
}
void UIPoolPage::setMessage(const char* text) {
    std::snprintf(message_, sizeof(message_), "%s", text);
}

// The sound Track `track` plays, by the binding's slot number and that slot's
// cached identity. *known_out is false while the slot's page is unread.
uint32_t UIPoolPage::trackSound(uint8_t track, bool* known_out) const {
    TrackBindingMessage binding;
    *known_out = true;
    if (!inter_mcu_get_track_binding(track, &binding) || binding.state != TRACK_BINDING_PATCH ||
        binding.pool_slot >= kSlots)
        return 0;
    *known_out =
        known(binding.pool_slot) && page_generation_[binding.pool_slot / kPageSlots] == generation_;
    return slots_[binding.pool_slot].id;
}

void UIPoolPage::sendRead(uint8_t page) {
    PoolPageReqMessage request;
    request.request_id = read_id_ = nextId();
    request.page = read_page_ = page;
    requested_at_ = lv_tick_get();
    inter_mcu_request_pool_page(request);
}

// One outstanding read: the page a Track picker needs, then this page while
// stale, then this page again to keep the generation fresh.
void UIPoolPage::readNext() {
    if (!alive_ || since(requested_at_) < kReadMs)
        return;
    const bool answered = seen_id_ == read_id_;
    if (!answered && since(requested_at_) < kRefreshMs)
        return;
    if (mode_ == Mode::Assign) {
        TrackBindingMessage binding;
        if (inter_mcu_get_track_binding(track_, &binding) && binding.pool_slot < kSlots) {
            const uint8_t page = static_cast<uint8_t>(binding.pool_slot / kPageSlots);
            if (page_generation_[page] != generation_ || !generation_) {
                sendRead(page);
                return;
            }
        }
    }
    if (page_generation_[page_] != generation_ || !generation_ ||
        since(requested_at_) >= kRefreshMs)
        sendRead(page_);
}

void UIPoolPage::absorb(const PoolPageMessage& received) {
    if (received.generation != generation_) {
        generation_ = received.generation;  // every other cached page is now stale
        UINavigator::instance().refreshSoftkeys();
    }
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        slots_[received.page * kPageSlots + i] = received.entries[i];
        noteVoiceSlot(static_cast<uint8_t>(received.page * kPageSlots + i), received.entries[i].id);
    }
    page_generation_[received.page] = received.generation;
    count_ = received.count;
    received_at_ = lv_tick_get();
}

void UIPoolPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    const uint32_t epoch = inter_mcu_sample_session().epoch;
    if (alive != alive_ || epoch != backend_epoch_) {
        alive_ = alive;
        backend_epoch_ = epoch;
        page_generation_.fill(0);
        if (mode_ != Mode::Browse && mode_ != Mode::Pick)
            mode_ = Mode::Browse;
        setMessage(alive ? "Reading the sounds. Check the last result if a command was "
                           "unconfirmed."
                         : "Audio engine disconnected. Pending outcome is unconfirmed.");
        UINavigator::instance().refreshSoftkeys();
    }
    PoolPageMessage page;
    if (alive_ && inter_mcu_get_pool_page(&page) && page.request_id == read_id_ &&
        page.request_id != seen_id_ && page.page == read_page_) {
        seen_id_ = page.request_id;
        const bool was_ready = ready();
        absorb(page);
        if (was_ready != ready())
            UINavigator::instance().refreshSoftkeys();
    }
    PoolStatusMessage status;
    if (pending_id_ && !pending_preset_ && inter_mcu_get_pool_status(&status) &&
        status.request_id == pending_id_ && status.op == pending_op_)
        finished(status);
    PresetStatusMessage preset_status;
    if (pending_id_ && pending_preset_ && inter_mcu_get_preset_status(&preset_status) &&
        preset_status.request_id == pending_id_ && preset_status.op == pending_op_)
        finishedPreset(preset_status);
    if (pending_id_ && since(pending_at_) > kPendingMs) {
        pending_id_ = 0;
        setMessage("Command not confirmed. Review the sounds and Tracks before retrying.");
        UINavigator::instance().refreshSoftkeys();
    }
    if (alive_ && since(memory_at_) >= kMemoryMs) {
        inter_mcu_request_sample_mem_status();
        memory_at_ = lv_tick_get();
    }
    if (alive_ && since(bindings_at_) >= kBindingsMs) {
        inter_mcu_request_track_binding(0xFF);
        bindings_at_ = lv_tick_get();
    }
    inter_mcu_get_sample_mem_status(&memory_);
    memory_valid_ = memory_.small_total_bytes + memory_.large_total_bytes > 0;
    readNext();
    syncCursor();
    if (servicePreview())
        return;
    render();
}

// Selecting a slot with a Voice makes it the cursor Voice (Browse only: Pick mode
// browses without moving the cursor, the Preset editor applies the confirmed choice).
// The entry's id is only known once its page is read, so the move waits for it.
void UIPoolPage::syncCursor() {
    if (!cursor_pending_ || mode_ != Mode::Browse || !known(focus_))
        return;
    cursor_pending_ = false;
    if (!occupied(focus_))
        return;
    CursorObject voice;
    voice.slot = focus_;
    voice.id = slots_[focus_].id;
    std::snprintf(voice.name, sizeof(voice.name), "%s", slots_[focus_].name);
    setCurrentVoice(voice);
}

void UIPoolPage::finishedPreset(const PresetStatusMessage& status) {
    pending_id_ = 0;
    pending_preset_ = false;
    const bool ok = status.error == PRESET_OK;
    page_generation_.fill(0);  // re-read: the Tracks playing each sound moved
    inter_mcu_request_track_binding(0xFF);
    bindings_at_ = lv_tick_get();
    char text[sizeof(message_)];
    if (status.op == PRESET_UNASSIGN)
        std::snprintf(text,
                      sizeof(text),
                      "%s",
                      ok ? "Unassigned; the sound stays here." : presetErrorText(status.error));
    else
        std::snprintf(text, sizeof(text), "%s", ok ? "Assigned." : presetErrorText(status.error));
    setMessage(text);
    UINavigator::instance().refreshSoftkeys();
}

void UIPoolPage::finished(const PoolStatusMessage& status) {
    pending_id_ = 0;
    pending_preset_ = false;
    const bool ok = status.error == POOL_OK;
    page_generation_.fill(0);  // re-read; the generation moved
    const bool removing_cursor = removing_cursor_;
    removing_cursor_ = false;
    char text[sizeof(message_)];
    switch (status.op) {
        case POOL_DUPLICATE:
            if (ok)
                std::snprintf(text, sizeof(text), "Copied to slot %u.", status.slot + 1u);
            else
                std::snprintf(text, sizeof(text), "%s", errorText(status.error));
            break;
        case POOL_MOVE:
            if (ok)
                std::snprintf(text,
                              sizeof(text),
                              "Moved to slot %u. Tracks keep their sounds.",
                              status.slot + 1u);
            else
                std::snprintf(text, sizeof(text), "%s", errorText(status.error));
            break;
        case POOL_REMOVE:
            if (ok && removing_cursor)
                clearCurrentVoice();
            std::snprintf(text, sizeof(text), "%s", ok ? "Removed." : errorText(status.error));
            break;
        default:
            std::snprintf(text, sizeof(text), "%s", ok ? "Done." : errorText(status.error));
    }
    setMessage(text);
    if (ok && status.slot < kSlots)
        focus(status.slot);
    UINavigator::instance().refreshSoftkeys();
}

void UIPoolPage::render() {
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
        else if (mode_ == Mode::Place && slot == source_)
            n += std::snprintf(text, sizeof(text), "SOURCE");
        else if (has) {
            n += std::snprintf(
                text, sizeof(text), "%s", entry.mode == POOL_MODE_KIT ? "KIT" : "KEYS");
            for (uint8_t t = 0; t < 16 && n < sizeof(text) - 5; ++t)
                if (entry.tracks & (1u << t))
                    n += std::snprintf(text + n, sizeof(text) - n, " T%u", t + 1u);
        }
        labelSet(c.state, text);
        const bool on = mode_ == Mode::Place && slot == source_;
        styleSetBgColor(c.card, on ? UI_COLOR_ACCENT : UI_COLOR_CARD);
        const lv_color_t fg = on ? UI_COLOR_ACCENT_FG : UI_COLOR_FG;
        styleSetTextColor(c.name, has ? fg : UI_COLOR_DIMMER);
        styleSetTextColor(c.number, on ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM);
        styleSetTextColor(c.state, on ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM);
        cardSetFocus(c.card, slot == focus_);
    }
    segmentedSetChecked(page_strip_, page_);
    renderInspector();
    if (preview_mode_) {
        lv_obj_add_flag(detail_label_, LV_OBJ_FLAG_HIDDEN);
        labelSet(detail_caption_, "PLAY KEYS / MIDI");
        const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        for (uint8_t i = 0; i < preview_keys_.size(); ++i) {
            char note[12];
            std::snprintf(note, sizeof(note), "%s%d", names[i], preview_note_base_ / 12 - 1);
            labelSet(preview_keys_[i].label, note);
        }
    }
    labelSet(hint_,
             preview_mode_           ? message_
             : !alive_               ? "Audio engine disconnected"
             : pending_id_           ? "Waiting for the audio engine..."
             : mode_ == Mode::Place  ? "Choose where it goes: encoder or tap, then Copy or Move."
             : mode_ == Mode::Assign ? "Choose a Track: tap it or turn the encoder."
             : mode_ == Mode::Pick
                 ? "Turn to move; the other encoder turns pages. Push opens. Tap a sound or page."
                 : "Turn to move; the other encoder turns pages. Push opens. Tap a sound or page.");
}

void UIPoolPage::renderTracks() {
    const bool picking = mode_ == Mode::Assign;
    for (uint8_t row = 0; row < 4; ++row) {
        auto& seg = track_rows_[row];
        if (!seg.well)
            continue;
        if (picking)
            lv_obj_remove_flag(seg.well, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(seg.well, LV_OBJ_FLAG_HIDDEN);
        segmentedSetChecked(seg, picking && track_ / 4 == row ? track_ % 4 : -1);
    }
    lv_obj_set_y(detail_label_,
                 lv_obj_get_y(detail_caption_) + 24 + (picking ? 4 * 46 + UI_GUTTER : 0));
}

void UIPoolPage::renderInspector() {
    char text[sizeof(message_)];
    const auto& entry = slots_[focus_];
    if (!known(focus_))
        labelSet(sound_label_, "reading...");
    else
        labelSet(sound_label_, entry.id ? entry.name : "empty");
    if (occupied(focus_)) {
        size_t n = std::snprintf(text,
                                 sizeof(text),
                                 "Slot %u  %s  %u zone%s",
                                 focus_ + 1u,
                                 entry.mode == POOL_MODE_KIT ? "Kit" : "Keys",
                                 entry.zones,
                                 entry.zones == 1 ? "" : "s");
        n += std::snprintf(
            text + n, sizeof(text) - n, "%s", entry.tracks ? "\nPlayed by" : "\nNo Track");
        for (uint8_t t = 0; t < 16 && n < sizeof(text); ++t)
            if (entry.tracks & (1u << t))
                n += std::snprintf(text + n, sizeof(text) - n, " T%u", t + 1u);
    } else
        std::snprintf(text, sizeof(text), "Slot %u", focus_ + 1u);
    labelSet(info_label_, text);
    std::snprintf(text, sizeof(text), "%u / %u", count_, kSlots);
    labelSet(count_label_, generation_ ? text : "reading...");
    if (memory_valid_) {
        const uint64_t total =
            static_cast<uint64_t>(memory_.small_total_bytes) + memory_.large_total_bytes;
        const uint64_t free =
            static_cast<uint64_t>(memory_.small_free_bytes) + memory_.large_free_bytes;
        const uint64_t in_use = free < total ? total - free : 0;
        const int used = total ? static_cast<int>(in_use * 1000 / total) : 0;
        if (lv_bar_get_value(memory_bar_) != used)
            lv_bar_set_value(memory_bar_, used, LV_ANIM_OFF);
        const unsigned u = tenthsMiB(in_use), t = tenthsMiB(total);
        std::snprintf(text, sizeof(text), "%u.%u / %u.%u MB used", u / 10, u % 10, t / 10, t % 10);
        labelSet(memory_label_, text);
    } else
        labelSet(memory_label_, "reading...");
    renderTracks();
    static const char* const captions[] = {"LAST RESULT",
                                           "ASSIGN TO TRACK",
                                           "COPY OR MOVE",
                                           "WILL REMOVE",
                                           "WILL REPLACE",
                                           "IMPORT",
                                           "CHOOSE A VOICE"};
    labelSet(detail_caption_, captions[static_cast<int>(mode_)]);
    detailText(text, sizeof(text));
    labelSet(detail_label_, text);
}

// What the pending choice will do, naming the Tracks it changes (rule §1.3).
size_t UIPoolPage::detailText(char* out, size_t cap) const {
    const auto& entry = slots_[focus_];
    const auto tracks = [&](uint16_t mask, size_t n) {
        for (uint8_t t = 0; t < 16 && n < cap; ++t)
            if (mask & (1u << t))
                n += std::snprintf(out + n, cap - n, " T%u", t + 1u);
        return n;
    };
    switch (mode_) {
        case Mode::Assign: {
            TrackBindingMessage binding;
            const bool bound = inter_mcu_get_track_binding(track_, &binding) &&
                               binding.state != TRACK_BINDING_EMPTY;
            if (bound && binding.pool_slot == focus_)
                return std::snprintf(out,
                                     cap,
                                     "T%u plays %s now. Unassign leaves it empty.",
                                     track_ + 1u,
                                     entry.name);
            if (bound)
                return std::snprintf(out,
                                     cap,
                                     "T%u plays %.20s now (slot %u).\nIt will play %s.",
                                     track_ + 1u,
                                     binding.name,
                                     binding.pool_slot + 1u,
                                     entry.name);
            return std::snprintf(
                out, cap, "T%u is empty.\nIt will play %s.", track_ + 1u, entry.name);
        }
        case Mode::Place: {
            const auto& source = slots_[source_];
            size_t n = std::snprintf(out, cap, "%s from slot %u.\n", source.name, source_ + 1u);
            if (focus_ == source_)
                return n + std::snprintf(out + n, cap - n, "Choose another slot.");
            if (!entry.id)
                return n + std::snprintf(out + n, cap - n, "Slot %u is empty.", focus_ + 1u);
            return n + std::snprintf(out + n,
                                     cap - n,
                                     "Slot %u holds %s: Move swaps them, Copy replaces it.",
                                     focus_ + 1u,
                                     entry.name);
        }
        case Mode::ConfirmRemove: {
            size_t n = std::snprintf(out,
                                     cap,
                                     "Remove %s from slot %u. Unsaved edits are lost.",
                                     entry.name,
                                     focus_ + 1u);
            if (entry.tracks) {
                // Presets that name the sound lose that ref (their other refs stay); a
                // Track whose Preset has nothing else to play falls silent.
                n += std::snprintf(
                    out + n, cap - n, "\nTheir Presets lose this sound; may fall silent:");
                n = tracks(entry.tracks, n);
            }
            return n;
        }
        case Mode::ConfirmCopy: {
            size_t n = std::snprintf(out,
                                     cap,
                                     "%s in slot %u is replaced by a copy of %s.",
                                     entry.name,
                                     focus_ + 1u,
                                     slots_[source_].name);
            if (entry.tracks) {
                n += std::snprintf(out + n, cap - n, "\nWill play the copy:");
                n = tracks(entry.tracks, n);
            }
            return n;
        }
        case Mode::Pick:
            return std::snprintf(out,
                                 cap,
                                 "%s\n%s",
                                 prompt_,
                                 occupied(focus_) ? entry.name : "Focus a Voice, then Choose.");
        case Mode::Import:
            return std::snprintf(out,
                                 cap,
                                 "Importing into slot %u. Choose a WXV/SFZ file. Banks hold "
                                 "Presets: import those from the Presets page.",
                                 focus_ + 1u);
        default:
            return std::snprintf(out, cap, "%s", message_);
    }
}

void UIPoolPage::focus(int slot) {
    if (!canLeave())
        return;
    if (preview_mode_ && static_cast<uint8_t>((slot % kSlots + kSlots) % kSlots) != focus_)
        cancelPreview();
    focus_ = static_cast<uint8_t>((slot % kSlots + kSlots) % kSlots);
    cursor_pending_ = mode_ == Mode::Browse;
    if (focus_ / kPageSlots != page_)
        showPage(static_cast<uint8_t>(focus_ / kPageSlots));
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPoolPage::showPage(uint8_t page) {
    page_ = static_cast<uint8_t>(page % kPages);
    if (focus_ / kPageSlots != page_)
        focus_ = static_cast<uint8_t>(page_ * kPageSlots);
    requested_at_ = 0;  // read the new page now
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPoolPage::setMode(Mode mode) {
    const Mode was = mode_;
    mode_ = mode;
    UINavigator::instance().setShift(false);
    if (mode == Mode::Assign) {
        track_ = getCurrentTrack() < 16 ? getCurrentTrack() : 0;
        inter_mcu_request_track_binding(0xFF);
        bindings_at_ = lv_tick_get();
    } else if (mode == Mode::Place && was != Mode::ConfirmCopy)
        source_ = focus_;  // backing out of Replace keeps the source
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPoolPage::pickTrack(uint8_t track) {
    if (mode_ != Mode::Assign || track >= 16)
        return;
    track_ = track;
    render();
    UINavigator::instance().refreshSoftkeys();
}
// A tap on the page strip lands on the same cell of that page, as NAV_B does.
void UIPoolPage::stripTapped(uint8_t page) {
    if (sheet_.open() || page >= kPages || mode_ == Mode::Assign || mode_ == Mode::ConfirmRemove ||
        mode_ == Mode::ConfirmCopy || mode_ == Mode::Import)
        return;
    focus(page * kPageSlots + focus_ % kPageSlots);
}
void UIPoolPage::tapped(uint8_t slot) {
    if (mode_ == Mode::Assign || mode_ == Mode::ConfirmRemove || mode_ == Mode::ConfirmCopy ||
        mode_ == Mode::Import)
        return;  // the choice is pinned to the focused sound
    focus(slot);
}

void UIPoolPage::send(PoolOpMessage& request, const char* doing) {
    request.request_id = nextId();
    if (inter_mcu_send_pool_op(request) != ESP_OK) {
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

// A Track plays a Preset, not a Voice: Assign makes a one-ref Preset named after
// the sound and binds it (Stage 6a bridge, ui/preset_bridge.h); Unassign leaves
// the Track empty. The picker has already named what the Track plays now.
void UIPoolPage::sendAssign() {
    if (!ready() || !occupied(focus_))
        return;
    bool current_known = false;
    const uint32_t current = trackSound(track_, &current_known);
    if (!current_known)
        return;
    TrackBindingMessage binding;
    const bool have_binding = inter_mcu_get_track_binding(track_, &binding);
    const auto& entry = slots_[focus_];
    if (current == entry.id) {
        PresetOpMessage request;
        if (!have_binding || !PresetBridge::UnassignTrack(nextId(), track_, binding, &request)) {
            setMessage("That Track's Preset is not known yet. Try again.");
            mode_ = Mode::Browse;
            render();
            UINavigator::instance().refreshSoftkeys();
            return;
        }
        sendPreset(request, "Unassigning...");
        return;
    }
    auto request =
        PresetBridge::AssignVoice(nextId(), focus_, track_, have_binding ? &binding : nullptr);
    sendPreset(request, "Assigning...");
}

void UIPoolPage::sendPreset(PresetOpMessage& request, const char* doing) {
    if (!request.request_id)
        request.request_id = nextId();
    if (inter_mcu_send_preset_op(request) != ESP_OK) {
        setMessage("Link busy, or the command was invalid. Try again.");
    } else {
        pending_id_ = request.request_id;
        pending_op_ = request.op;
        pending_preset_ = true;
        pending_at_ = lv_tick_get();
        setMessage(doing);
    }
    mode_ = Mode::Browse;
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIPoolPage::sendCopy(bool confirmed) {
    if (!ready() || !occupied(source_) || focus_ == source_)
        return;
    const auto& target = slots_[focus_];
    if (target.id && !confirmed) {
        setMode(Mode::ConfirmCopy);
        return;
    }
    const auto& source = slots_[source_];
    PoolOpMessage request;
    request.op = POOL_DUPLICATE;
    request.slot = source_;
    request.id = source.id;
    request.revision = source.revision;
    request.dest = focus_;
    request.dest_id = target.id;
    if (target.id)
        request.flags = POOL_CONFIRM;
    copyName(source.name, request.name);
    send(request, "Copying...");
}

void UIPoolPage::sendMove() {
    if (!ready() || !occupied(source_) || focus_ == source_)
        return;
    const auto& source = slots_[source_];
    PoolOpMessage request;
    request.op = POOL_MOVE;
    request.slot = source_;
    request.id = source.id;
    request.revision = source.revision;
    request.dest = focus_;
    request.dest_id = slots_[focus_].id;
    send(request, slots_[focus_].id ? "Swapping..." : "Moving...");
}

void UIPoolPage::sendRemove() {
    if (!ready() || !occupied(focus_))
        return;
    const auto& entry = slots_[focus_];
    PoolOpMessage request;
    request.op = POOL_REMOVE;
    removing_cursor_ = getCurrentVoice().valid() && getCurrentVoice().slot == focus_ &&
                       getCurrentVoice().id == entry.id;
    request.slot = focus_;
    request.id = entry.id;
    request.revision = entry.revision;
    request.flags = POOL_CONFIRM;
    send(request, "Removing...");
}

void UIPoolPage::sendNamed(Sheet mode, const char* name) {
    if (!IsValidVoiceName(name)) {
        setMessage("Use letters, numbers, spaces, hyphens or underscores.");
        render();
        return;
    }
    PoolOpMessage request;
    if (mode == Sheet::Rename) {
        if (!ready() || !occupied(focus_))
            return;
        request.op = POOL_RENAME;
        request.slot = focus_;
        request.id = slots_[focus_].id;
        request.revision = slots_[focus_].revision;
    } else {
        if (!ready())
            return;
        request.op = POOL_NEW;
        request.mode = mode == Sheet::NewKit ? POOL_MODE_KIT : POOL_MODE_KEYS;
        // The focused slot when it is empty, otherwise the first free one.
        request.dest = occupied(focus_) ? POOL_FIRST_FREE : focus_;
    }
    detail::CopyWireString(request.name, sizeof(request.name), name);
    send(request, mode == Sheet::Rename ? "Renaming..." : "Creating...");
}

void UIPoolPage::openSheet(Sheet mode) {
    if (sheet_.open() || !ready())
        return;
    sheet_mode_ = mode;
    UINavigator::instance().setShift(false);
    NameSheetConfig cfg;
    cfg.initial = mode == Sheet::Rename ? slots_[focus_].name : "";
    cfg.placeholder = mode == Sheet::NewKit    ? "Name for a new, empty Kit"
                      : mode == Sheet::NewKeys ? "Name for a new, empty Keys sound"
                                               : "Sound name";
    cfg.accepted = kVoiceNameChars;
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

void UIPoolPage::tick(lv_timer_t* timer) {
    static_cast<UIPoolPage*>(lv_timer_get_user_data(timer))->service();
}
void UIPoolPage::cellClicked(lv_event_t* event) {
    auto& cell = *static_cast<Cell*>(lv_event_get_user_data(event));
    auto& self = *cell.owner;
    if (self.sheet_.open())
        return;
    self.tapped(static_cast<uint8_t>(self.page_ * kPageSlots + cell.index));
}
void UIPoolPage::onInput(const InputEvent& event) {
    if (preview_mode_ && padIndex(event.key()) >= 0) {
        previewKey(static_cast<uint8_t>(padIndex(event.key())), event.isKeyPress());
        return;
    }
    if (sheet_.open())
        return;
    if (event.steps()) {
        // NAV_A moves one slot (one Track in Assign); NAV_B moves a 16-slot page (a row of
        // four Tracks), landing on the same cell of the next page.
        const bool b = event.isNavBTurn();
        if (mode_ == Mode::Assign)
            pickTrack(static_cast<uint8_t>((track_ + event.steps() * (b ? 4 : 1) % 16 + 16) % 16));
        else if (mode_ == Mode::Browse || mode_ == Mode::Place || mode_ == Mode::Pick)
            focus(focus_ + event.steps() * (b ? kPageSlots : 1));
    } else if (event.isPush()) {
        // Either push opens or runs the selection. Browse opens the sound (EDIT) or, on an
        // empty slot, offers the import; Place and the two confirmations wait for their keys.
        const auto keys = getSoftkeys();
        switch (mode_) {
            case Mode::Browse:
                if (canEdit())
                    onEdit();
                else if (known(focus_) && !occupied(focus_))
                    press(keys, 5);  // Import...
                break;
            case Mode::Assign:
                press(keys, 5);
                break;
            case Mode::Import:
                press(keys, 3);
                break;
            case Mode::Pick:
                press(keys, preview_mode_ ? 1 : 5);  // Preview (not Use), or Choose
                break;
            default:
                break;
        }
    }
}

// EDIT: the focused Voice becomes the cursor Voice and Voice -> Osc opens on it.
bool UIPoolPage::canEdit() const {
    return mode_ == Mode::Browse && !sheet_.open() && ready() && occupied(focus_);
}
bool UIPoolPage::onEdit() {
    if (!canEdit())
        return false;
    cursor_pending_ = true;
    syncCursor();
    return UINavigator::instance().openModeTab(UiMode::Voice, modetab::kVoiceOsc);
}

std::array<Softkey, NUM_SOFTKEYS> UIPoolPage::getSoftkeys() {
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
            bool current_known = false;
            const uint32_t current = trackSound(track_, &current_known);
            char label[24];
            if (current && current == slots_[focus_].id)
                std::snprintf(label, sizeof(label), "Unassign T%u", track_ + 1u);
            else
                std::snprintf(label,
                              sizeof(label),
                              "%s T%u",
                              current ? "Replace on" : "Assign to",
                              track_ + 1u);
            keys[0] = {"Cancel", cancel};
            keys[5] = {label,
                       [this] { sendAssign(); },
                       have && current_known,
                       "Reading the Track's sound",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        case Mode::Place: {
            const bool other = focus_ != source_;
            keys[0] = {"Cancel", cancel};
            keys[3] = {
                "Copy here", [this] { sendCopy(false); }, ready() && other, "Choose another slot"};
            keys[4] = {"Move here",
                       [this] { sendMove(); },
                       ready() && other,
                       "Choose another slot",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        case Mode::ConfirmRemove:
            keys[0] = {"Cancel", cancel};
            keys[5] = {"Remove",
                       [this] { sendRemove(); },
                       have,
                       "Waiting for the audio engine",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        case Mode::ConfirmCopy:
            keys[0] = {"Cancel", [this] { setMode(Mode::Place); }};
            keys[5] = {"Replace",
                       [this] { sendCopy(true); },
                       ready(),
                       "Waiting for the audio engine",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        case Mode::Pick: {
            if (preview_mode_) {
                keys[0] = {
                    "Cancel", [] { UINavigator::instance().pop(); }, canLeave(), "Waiting for Use"};
                keys[1] = {"Preview",
                           [this] {
                               cancelPreview();
                               preview_slot_ = 255;
                           },
                           have && !preview_pending_,
                           "Focus a resident Voice"};
                keys[2] = {
                    "Audition",
                    [this] { sendPreview(VOICE_PREVIEW_AUDITION); },
                    preview_ready_ && (!preview_pending_ || preview_op_ == VOICE_PREVIEW_KEEP),
                    "Wait for preview"};
                keys[3] = {"Octave +",
                           [this] {
                               releasePreviewKeys();
                               preview_note_base_ =
                                   static_cast<uint8_t>((preview_note_base_ + 12) % 120);
                               render();
                           },
                           canLeave(),
                           "Waiting for Use"};
                keys[5] = {"Use",
                           [this] {
                               releasePreviewKeys();
                               sendPreview(VOICE_PREVIEW_USE);
                           },
                           preview_ready_ &&
                               (!preview_pending_ || preview_op_ == VOICE_PREVIEW_KEEP) && have,
                           "Wait for preview",
                           false,
                           SoftkeyRole::Primary};
                return keys;
            }
            keys[0] = {"Cancel", [] { UINavigator::instance().pop(); }};
            keys[5] = {"Choose",
                       [this] {
                           if (!ready() || !occupied(focus_))
                               return;
                           // Leave first: the page that asked is re-entered by the
                           // pop and then receives the slot.
                           const auto chosen = pick_;
                           const uint8_t slot = focus_;
                           if (cursor_on_choose_) {
                               CursorObject voice;
                               voice.slot = slot;
                               voice.id = slots_[slot].id;
                               std::snprintf(
                                   voice.name, sizeof(voice.name), "%s", slots_[slot].name);
                               setCurrentVoice(voice);
                           }
                           UINavigator::instance().pop();
                           if (chosen)
                               chosen(slot);
                       },
                       have,
                       "Focus a Voice first",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        case Mode::Import: {
            keys[0] = {"Cancel", cancel};
            keys[3] = {"From file...",
                       [this] {
                           const uint8_t slot = focus_;
                           mode_ = Mode::Browse;
                           UINavigator::instance().push(createVoiceImportPage(slot));
                       },
                       true,
                       "",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        default:
            break;
    }
    // Browse. Slot 5 is the page's main commit (Assign, or Import on an empty slot); the
    // encoders cross all eight pages, so there is no page key.
    const bool empty_known = known(focus_) && !occupied(focus_);
    const bool room = ready() && count_ < kSlots;
    keys[1] = {
        "New Keys...", [this] { openSheet(Sheet::NewKeys); }, room, "All 128 slots are in use"};
    keys[2] = {
        "New Kit...", [this] { openSheet(Sheet::NewKit); }, room, "All 128 slots are in use"};
    keys[3] = {"Duplicate",
               [this] {
                   const auto& entry = slots_[focus_];
                   PoolOpMessage request;
                   request.op = POOL_DUPLICATE;
                   request.slot = focus_;
                   request.id = entry.id;
                   request.revision = entry.revision;
                   request.dest = POOL_FIRST_FREE;
                   copyName(entry.name, request.name);
                   send(request, "Duplicating...");
               },
               have && count_ < kSlots,
               count_ >= kSlots ? "All 128 slots are in use" : "Focus a sound first"};
    keys[4] = {"Rename...", [this] { openSheet(Sheet::Rename); }, have, "Focus a sound first"};
    if (empty_known)
        keys[5] = {"Import...",
                   [this] { setMode(Mode::Import); },
                   ready(),
                   "Reading the Pool",
                   false,
                   SoftkeyRole::Primary};
    else
        keys[5] = {"Assign...",
                   [this] { setMode(Mode::Assign); },
                   have,
                   "Focus a sound first",
                   false,
                   SoftkeyRole::Primary};
    return keys;
}

std::array<Softkey, NUM_SOFTKEYS> UIPoolPage::getShiftedSoftkeys() {
    // Only Browse has a Shift row, and it holds the rare or destructive actions.
    if (sheet_.open() || mode_ != Mode::Browse)
        return {};
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    keys[1] = {"Copy/Move...",
               [this] { setMode(Mode::Place); },
               ready() && occupied(focus_),
               "Focus a sound first"};
    keys[4] = {"Remove...",
               [this] { setMode(Mode::ConfirmRemove); },
               ready() && occupied(focus_),
               "Focus a sound first"};
    return keys;
}

size_t UIPoolPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "preview", preview_ready_);
    len = AppendKvInt(out, cap, len, "previewpending", preview_pending_ != 0);
    len = AppendKvInt(out, cap, len, "previewheld", preview_held_);
    len = AppendKvInt(out, cap, len, "poolready", ready());
    len = AppendKvInt(out, cap, len, "poolpage", page_ + 1);
    len = AppendKvInt(out, cap, len, "poolfocus", focus_ + 1);
    len = AppendKvInt(out, cap, len, "poolcount", count_);
    len = AppendKvInt(out, cap, len, "poolmode", static_cast<int>(mode_));
    len = AppendKvInt(out, cap, len, "pooltrack", track_ + 1);
    len = AppendKvInt(out, cap, len, "poolpending", pending_id_ != 0);
    return AppendKvText(out, cap, len, "poolname", occupied(focus_) ? slots_[focus_].name : "");
}

// FOCUS <n> focuses Pool slot n (1-128); TRACK <n> picks
// Assign's Track (1-16); NAME <text> fills an open name sheet.
bool UIPoolPage::consoleCommand(const char* args, char* reply, size_t cap) {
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

void UIPoolPage::previewKeyEvent(lv_event_t* event) {
    auto& key = *static_cast<PreviewKey*>(lv_event_get_user_data(event));
    const auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED)
        key.owner->previewKey(key.key, true);
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
        key.owner->previewKey(key.key, false);
}
void UIPoolPage::previewKey(uint8_t key, bool down) {
    if (key >= 16)
        return;
    const uint16_t bit = static_cast<uint16_t>(1u << key);
    if (!down && (preview_held_ & bit)) {
        inter_mcu_send_note_off_track(static_cast<uint8_t>(preview_note_base_ + key),
                                      preview_target_.track);
        preview_held_ &=
            static_cast<uint16_t>(~bit);  // application owner retains rejected releases
    } else if (down && !(preview_held_ & bit) && preview_ready_ && canLeave() &&
               inter_mcu_send_note_on_track(static_cast<uint8_t>(preview_note_base_ + key),
                                            100,
                                            preview_target_.track) == ESP_OK) {
        preview_held_ |= bit;
    }
}
void UIPoolPage::releasePreviewKeys() {
    for (uint8_t key = 0; key < 16; ++key)
        previewKey(key, false);
}
void UIPoolPage::cancelPreview() {
    if (!preview_mode_)
        return;
    releasePreviewKeys();
    if (preview_target_.session) {
        VoicePreviewOpMessage m;
        m.boot_id = preview_target_.boot_id;
        m.session = preview_target_.session;
        m.request_id = nextId();
        m.op = VOICE_PREVIEW_CANCEL;
        inter_mcu_send_voice_preview(m);  // rejected sends are covered by the backend lease
    }
    preview_target_.session = 0;
    preview_pending_ = 0;
    preview_ready_ = false;
}
bool UIPoolPage::sendPreview(uint8_t op) {
    if (!preview_mode_ || !preview_target_.boot_id ||
        (preview_pending_ && preview_op_ != VOICE_PREVIEW_KEEP))
        return false;
    VoicePreviewOpMessage m;
    if (op == VOICE_PREVIEW_SELECT) {
        if (!ready() || !occupied(focus_))
            return false;
        const bool kit = slots_[focus_].mode == POOL_MODE_KIT;
        if (kit != preview_kit_) {
            preview_kit_ = kit;
            preview_note_base_ = kit ? VOICE_PAD_FIRST_NOTE : 60;
        }
        preview_target_.session = nextId();
        m = preview_target_;
        m.voice = focus_;
        m.voice_id = slots_[focus_].id;
        m.voice_revision = slots_[focus_].revision;
        preview_slot_ = focus_;
        preview_voice_id_ = m.voice_id;
        preview_revision_ = m.voice_revision;
    } else {
        m.boot_id = preview_target_.boot_id;
        m.session = preview_target_.session;
    }
    m.op = op;
    m.request_id = nextId();
    if (inter_mcu_send_voice_preview(m) != ESP_OK) {
        setMessage("Link busy. Press Preview to try again.");
        return false;
    }
    preview_pending_ = m.request_id;
    preview_op_ = op;
    preview_sent_ = lv_tick_get();
    if (op == VOICE_PREVIEW_SELECT)
        setMessage("Preparing preview. The Preset is unchanged.");
    UINavigator::instance().refreshSoftkeys();
    return true;
}
bool UIPoolPage::servicePreview() {
    if (!preview_mode_)
        return false;
    const auto session = inter_mcu_sample_session();
    if (!alive_ || session.boot != preview_target_.boot_id || session.epoch != preview_epoch_) {
        cancelPreview();
        preview_target_.boot_id = 0;
        setMessage("Preview ended. Reopen the picker after reconnecting.");
        return false;
    }
    VoicePreviewStatusMessage reply;
    if (preview_pending_ && inter_mcu_get_voice_preview(&reply) &&
        reply.boot_id == preview_target_.boot_id && reply.session == preview_target_.session &&
        reply.request_id == preview_pending_ && reply.op == preview_op_) {
        preview_pending_ = 0;
        preview_ready_ = reply.active && !reply.error && !reply.preset_error;
        if (reply.error || reply.preset_error) {
            setMessage(reply.preset_error
                           ? presetErrorText(reply.preset_error)
                           : "Preview refused or changed. Reopen the picker to retry.");
        } else if (reply.op == VOICE_PREVIEW_USE) {
            preview_target_.session = 0;
            UINavigator::instance().pop();
            return true;
        } else {
            setMessage(
                "Play keys, pads or MIDI. Audition plays a short note; Use changes the Preset.");
        }
        UINavigator::instance().refreshSoftkeys();
    }
    if (preview_pending_ && since(preview_sent_) >= 1200) {
        const bool use = preview_op_ == VOICE_PREVIEW_USE;
        cancelPreview();
        setMessage(use ? "Use result unconfirmed. Return and inspect the Preset."
                       : "Preview not confirmed. Press Preview to try again.");
        UINavigator::instance().refreshSoftkeys();
    }
    if (!preview_pending_ && ready() && occupied(focus_) &&
        (preview_slot_ != focus_ || preview_voice_id_ != slots_[focus_].id ||
         preview_revision_ != slots_[focus_].revision)) {
        cancelPreview();
        sendPreview(VOICE_PREVIEW_SELECT);
    } else if (!preview_pending_ && preview_ready_ && since(preview_sent_) >= 400) {
        sendPreview(VOICE_PREVIEW_KEEP);
    }
    return false;
}
std::shared_ptr<UIPage> createVoicePreviewPickerPage(const PresetEditOpMessage& target) {
    return std::make_shared<UIPoolPage>(target);
}

std::shared_ptr<UIPage> createPoolPage() {
    return std::make_shared<UIPoolPage>();
}
std::shared_ptr<UIPage> createVoicePickerPage(UIPoolPage::PickCallback chosen, const char* prompt) {
    return std::make_shared<UIPoolPage>(std::move(chosen), prompt);
}
std::shared_ptr<UIPage> createCursorVoicePickerPage(const char* prompt) {
    auto page = std::make_shared<UIPoolPage>([](uint8_t) {}, prompt);
    page->setCursorOnChoose(true);
    return page;
}
}  // namespace wavex_ui
