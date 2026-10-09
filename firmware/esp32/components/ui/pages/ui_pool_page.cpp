#include "ui/ui_pool_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/preset_bridge.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_navigator.h"

#include "wxcf/bank_file.hpp"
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
constexpr uint32_t kFreshMs = 1500;
constexpr uint32_t kReadMs = 50;
constexpr uint32_t kRefreshMs = 300;
constexpr uint32_t kPendingMs = 5000;
constexpr uint32_t kMemoryMs = 1000;
constexpr uint32_t kBindingsMs = 1000;
constexpr uint8_t kNone = 0xFF;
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

void UIPoolPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    const int grid_x = UI_PAGE_PAD, grid_y = UI_PAGE_PAD;
    const int grid_w = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE - kInspectorW;
    const int grid_h = UI_CONTENT_HEIGHT - UI_PAGE_PAD - UI_GUTTER - UI_HINT_HEIGHT;
    const int cell_w = (grid_w - 3 * UI_GUTTER) / 4;
    const int cell_h = (grid_h - 3 * UI_GUTTER) / 4;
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
    hint_ = hintCreate(root_);

    static const char* pages[] = {"1", "2", "3", "4", "5", "6", "7", "8"};
    UINavigator::instance().headerTabs().set(pages, kPages, page_, headerTab, this);
    page_generation_.fill(0);
    setMessage(
        "Tap a sound to focus it. Assign puts it on a Track, Import fills an empty slot; Shift: "
        "new, remove, export.");
    alive_ = inter_mcu_backend_link_alive();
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
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    nameSheetClose(sheet_);
    if (root_)
        lv_obj_delete(root_);
    root_ = inspector_ = sound_label_ = info_label_ = count_label_ = nullptr;
    memory_bar_ = memory_label_ = detail_caption_ = detail_label_ = hint_ = nullptr;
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
           since(received_at_) < kFreshMs && !pending_id_ && !export_id_;
}
bool UIPoolPage::selected(uint8_t slot) const {
    return slot < kSlots && ((selection_[slot / 32] >> (slot % 32)) & 1u);
}
void UIPoolPage::setSelected(uint8_t slot, bool on) {
    if (slot >= kSlots)
        return;
    const uint32_t bit = 1u << (slot % 32);
    selection_[slot / 32] = on ? selection_[slot / 32] | bit : selection_[slot / 32] & ~bit;
}
uint8_t UIPoolPage::selectedCount() const {
    uint8_t count = 0;
    for (uint8_t slot = 0; slot < kSlots; ++slot)
        count += selected(slot);
    return count;
}
bool UIPoolPage::pageSelected() const {
    bool any = false;
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        const uint8_t slot = static_cast<uint8_t>(page_ * kPageSlots + i);
        if (occupied(slot)) {
            if (!selected(slot))
                return false;
            any = true;
        }
    }
    return any;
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
        const uint8_t slot = static_cast<uint8_t>(received.page * kPageSlots + i);
        slots_[slot] = received.entries[i];
        if (!received.entries[i].id)
            setSelected(slot, false);
    }
    page_generation_[received.page] = received.generation;
    count_ = received.count;
    received_at_ = lv_tick_get();
}

void UIPoolPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != alive_) {
        alive_ = alive;
        page_generation_.fill(0);
        if (mode_ != Mode::Browse && mode_ != Mode::Export && mode_ != Mode::Pick)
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
    serviceExport();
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
    render();
}

// Export runs as a Bank job: read the open Bank's revision, then follow the
// job's completion through MSG_BANK_STATUS.
void UIPoolPage::serviceExport() {
    BankStatusMessage bank;
    if (!inter_mcu_get_bank_status(&bank))
        return;
    if (bank_read_id_ && bank.request_id == bank_read_id_) {
        bank_read_id_ = 0;
        bank_revision_ = bank.revision;
        bank_revision_valid_ = true;
        bank_read_at_ = lv_tick_get();
        UINavigator::instance().refreshSoftkeys();
    }
    if (export_id_ && !bank.busy && bank.completed_request_id == export_id_ &&
        bank.completed_op == BANK_EXPORT) {
        export_id_ = 0;
        bank_revision_valid_ = false;
        if (bank.error == BANK_OK) {
            std::memset(selection_, 0, sizeof(selection_));
            mode_ = Mode::Browse;
            setMessage("Saved the selected sounds as a new Bank, now open on the Banks page.");
        } else
            setMessage(bank.error == BANK_EXISTS     ? "That Bank name already exists."
                       : bank.error == BANK_NO_SPACE ? "Not enough free space on the card."
                       : bank.error == BANK_BUSY ? "Another storage operation is busy. Try again."
                                                 : "Export failed. Nothing was saved.");
        UINavigator::instance().refreshSoftkeys();
    } else if (export_id_ && since(pending_at_) > 30000) {
        export_id_ = 0;
        setMessage("Export not confirmed. Check the Banks page.");
        UINavigator::instance().refreshSoftkeys();
    }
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
        else if (mode_ == Mode::Export && selected(slot))
            n += std::snprintf(text, sizeof(text), "SELECTED");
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
        const bool on =
            (mode_ == Mode::Export && selected(slot)) || (mode_ == Mode::Place && slot == source_);
        lv_obj_set_style_bg_color(c.card, on ? UI_COLOR_ACCENT : UI_COLOR_CARD, 0);
        const lv_color_t fg = on ? UI_COLOR_ACCENT_FG : UI_COLOR_FG;
        lv_obj_set_style_text_color(c.name, has ? fg : UI_COLOR_DIMMER, 0);
        lv_obj_set_style_text_color(c.number, on ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM, 0);
        lv_obj_set_style_text_color(c.state, on ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM, 0);
        cardSetFocus(c.card, slot == focus_);
    }
    renderInspector();
    labelSet(hint_,
             !alive_                 ? "Audio engine disconnected"
             : pending_id_           ? "Waiting for the audio engine..."
             : export_id_            ? "Saving the Bank..."
             : mode_ == Mode::Place  ? "Choose where it goes: encoder or tap, then Copy or Move."
             : mode_ == Mode::Assign ? "Choose a Track: tap it or turn the encoder."
             : mode_ == Mode::Export ? "Tap sounds to export, then Export."
             : mode_ == Mode::Pick   ? "Encoder moves, tap focuses. Header chips change page."
                                     : "Encoder moves, tap focuses. Header chips change page.");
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
                                           "EXPORT",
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
                // Presets that name the sound lose it (their other layers stay); a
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
                                 "Importing into slot %u. Choose a WXV/SFZ file, or one slot "
                                 "of a Bank.",
                                 focus_ + 1u);
        case Mode::Export:
            return std::snprintf(out,
                                 cap,
                                 "%u sound%s selected. Each keeps its slot number in "
                                 "the new Bank.%s",
                                 selectedCount(),
                                 selectedCount() == 1 ? "" : "s",
                                 bank_revision_valid_ ? "" : "\nReading the open Bank...");
        default:
            return std::snprintf(out, cap, "%s", message_);
    }
}

void UIPoolPage::focus(int slot) {
    focus_ = static_cast<uint8_t>((slot % kSlots + kSlots) % kSlots);
    if (focus_ / kPageSlots != page_)
        showPage(static_cast<uint8_t>(focus_ / kPageSlots));
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIPoolPage::showPage(uint8_t page) {
    page_ = static_cast<uint8_t>(page % kPages);
    if (focus_ / kPageSlots != page_)
        focus_ = static_cast<uint8_t>(page_ * kPageSlots);
    UINavigator::instance().headerTabs().setActive(page_);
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
    else if (mode == Mode::Export) {
        BankOpMessage request;  // read the open Bank's revision for the export
        request.request_id = bank_read_id_ = nextId();
        bank_revision_valid_ = false;
        inter_mcu_send_bank_op(request);
    }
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
void UIPoolPage::tapped(uint8_t slot) {
    if (mode_ == Mode::Export) {
        if (ready() && occupied(slot))
            setSelected(slot, !selected(slot));
        focus_ = slot;
        render();
        UINavigator::instance().refreshSoftkeys();
        return;
    }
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
    request.slot = focus_;
    request.id = entry.id;
    request.revision = entry.revision;
    request.flags = POOL_CONFIRM;
    send(request, "Removing...");
}

void UIPoolPage::sendNamed(Sheet mode, const char* name) {
    if (mode == Sheet::Export) {
        if (!bank_revision_valid_ || !WaveX::BankFile::ValidName(name)) {
            setMessage("Use 1-23 letters/numbers, spaces, hyphens or underscores.");
            render();
            return;
        }
        BankExportMessage request;
        request.request_id = export_id_ = nextId();
        request.revision = bank_revision_;
        std::memcpy(request.selection, selection_, sizeof(selection_));
        detail::CopyWireString(request.name, sizeof(request.name), name);
        if (inter_mcu_send_bank_export(request) != ESP_OK) {
            export_id_ = 0;
            setMessage("Link busy. Try again.");
        } else {
            pending_at_ = lv_tick_get();
            setMessage("Saving the selected sounds as a new Bank...");
        }
        render();
        UINavigator::instance().refreshSoftkeys();
        return;
    }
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
    if (sheet_.open() || (mode != Sheet::Export && !ready()))
        return;
    sheet_mode_ = mode;
    UINavigator::instance().setShift(false);
    NameSheetConfig cfg;
    cfg.initial = mode == Sheet::Rename ? slots_[focus_].name : "";
    cfg.placeholder = mode == Sheet::Export    ? "New Bank name for the selected sounds"
                      : mode == Sheet::NewKit  ? "Name for a new, empty Kit"
                      : mode == Sheet::NewKeys ? "Name for a new, empty Keys sound"
                                               : "Sound name";
    cfg.accepted = mode == Sheet::Export ? kNameSheetFileChars : kVoiceNameChars;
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
void UIPoolPage::headerTab(void* user, uint32_t index) {
    auto& self = *static_cast<UIPoolPage*>(user);
    if (self.mode_ == Mode::Browse || self.mode_ == Mode::Place || self.mode_ == Mode::Export ||
        self.mode_ == Mode::Pick)
        self.showPage(static_cast<uint8_t>(index));
    else
        UINavigator::instance().headerTabs().setActive(self.page_);
}

void UIPoolPage::onInput(const InputEvent& event) {
    if (sheet_.open())
        return;
    if (event.steps()) {
        if (mode_ == Mode::Assign)
            pickTrack(static_cast<uint8_t>((track_ + event.steps() % 16 + 16) % 16));
        else if (mode_ == Mode::Browse || mode_ == Mode::Place || mode_ == Mode::Export ||
                 mode_ == Mode::Pick)
            focus(focus_ + event.steps());
    } else if ((event.type == InputType::ButtonPress || event.type == InputType::EncoderClick) &&
               mode_ == Mode::Export)
        tapped(focus_);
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
            keys[1] = {"Prev Track",
                       [this] { pickTrack(static_cast<uint8_t>((track_ + 15) % 16)); }};
            keys[2] = {"Next Track",
                       [this] { pickTrack(static_cast<uint8_t>((track_ + 1) % 16)); }};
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
            keys[0] = {"Cancel", [] { UINavigator::instance().pop(); }};
            keys[5] = {"Choose",
                       [this] {
                           if (!ready() || !occupied(focus_))
                               return;
                           // Leave first: the page that asked is re-entered by the
                           // pop and then receives the slot.
                           const auto chosen = pick_;
                           const uint8_t slot = focus_;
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
            keys[3] = {"From file...", [this] {
                           const uint8_t slot = focus_;
                           mode_ = Mode::Browse;
                           UINavigator::instance().push(createVoiceImportPage(slot));
                       }};
            keys[4] = {"From Bank...",
                       [this] {
                           const uint8_t slot = focus_;
                           mode_ = Mode::Browse;
                           UINavigator::instance().push(createBankImportPage(slot));
                       },
                       true,
                       "",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        case Mode::Export:
            keys[0] = {"Cancel", cancel};
            keys[2] = {pageSelected() ? "Clear page" : "Select page",
                       [this] {
                           const bool on = !pageSelected();
                           for (uint8_t i = 0; i < kPageSlots; ++i) {
                               const uint8_t slot = static_cast<uint8_t>(page_ * kPageSlots + i);
                               if (occupied(slot))
                                   setSelected(slot, on);
                           }
                           render();
                           UINavigator::instance().refreshSoftkeys();
                       },
                       ready()};
            keys[5] = {"Export...",
                       [this] { openSheet(Sheet::Export); },
                       ready() && selectedCount() && bank_revision_valid_,
                       !selectedCount() ? "Select sounds first" : "Reading the open Bank",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        default:
            break;
    }
    keys[0] = {"Back", [] { UINavigator::instance().pop(); }};
    const bool empty_known = known(focus_) && !occupied(focus_);
    if (empty_known)
        keys[1] = {"Import...",
                   [this] { setMode(Mode::Import); },
                   ready(),
                   "Reading the Pool",
                   false,
                   SoftkeyRole::Primary};
    else
        keys[1] = {"Assign...",
                   [this] { setMode(Mode::Assign); },
                   have,
                   "Focus a sound first",
                   false,
                   SoftkeyRole::Primary};
    keys[2] = {"Duplicate",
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
    keys[3] = {"Copy/Move...", [this] { setMode(Mode::Place); }, have, "Focus a sound first"};
    keys[4] = {"Rename...", [this] { openSheet(Sheet::Rename); }, have, "Focus a sound first"};
    keys[5] = {"Banks", [] { UINavigator::instance().push(createBankGridPage(true)); }};
    return keys;
}

std::array<Softkey, NUM_SOFTKEYS> UIPoolPage::getShiftedSoftkeys() {
    if (sheet_.open() || mode_ != Mode::Browse)
        return getSoftkeys();
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool room = ready() && count_ < kSlots;
    keys[0] = {"Back", [] { UINavigator::instance().pop(); }};
    keys[1] = {
        "New Keys...", [this] { openSheet(Sheet::NewKeys); }, room, "All 128 slots are in use"};
    keys[2] = {
        "New Kit...", [this] { openSheet(Sheet::NewKit); }, room, "All 128 slots are in use"};
    keys[3] = {"Export...",
               [this] { setMode(Mode::Export); },
               ready() && count_ > 0,
               "No sounds to export"};
    keys[4] = {"Remove...",
               [this] { setMode(Mode::ConfirmRemove); },
               ready() && occupied(focus_),
               "Focus a sound first"};
    return keys;
}

size_t UIPoolPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "poolready", ready());
    len = AppendKvInt(out, cap, len, "poolpage", page_ + 1);
    len = AppendKvInt(out, cap, len, "poolfocus", focus_ + 1);
    len = AppendKvInt(out, cap, len, "poolcount", count_);
    len = AppendKvInt(out, cap, len, "poolmode", static_cast<int>(mode_));
    len = AppendKvInt(out, cap, len, "pooltrack", track_ + 1);
    len = AppendKvInt(out, cap, len, "poolselected", selectedCount());
    len = AppendKvInt(out, cap, len, "poolpending", pending_id_ != 0 || export_id_ != 0);
    return AppendKvText(out, cap, len, "poolname", occupied(focus_) ? slots_[focus_].name : "");
}

// FOCUS <n> focuses (Export: toggles) Pool slot n (1-128); TRACK <n> picks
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

std::shared_ptr<UIPage> createPoolPage() {
    return std::make_shared<UIPoolPage>();
}
std::shared_ptr<UIPage> createVoicePickerPage(UIPoolPage::PickCallback chosen, const char* prompt) {
    return std::make_shared<UIPoolPage>(std::move(chosen), prompt);
}
}  // namespace wavex_ui
