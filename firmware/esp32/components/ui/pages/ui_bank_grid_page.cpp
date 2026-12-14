#include "ui/ui_bank_grid_page.h"

#include <esp_random.h>

#include "../components/ui_controls.h"
#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/ui_bank_browser_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_presets_page.h"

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
constexpr uint32_t kPendingMs = 10000;
constexpr uint32_t kMemoryMs = 1000;
constexpr uint32_t kBindingsMs = 1000;
constexpr uint32_t kClearReadMs = 3000;  // Clear all: the counts and unsaved state must arrive
uint32_t nextId() {
    static uint32_t id = 0;
    if (!id)
        id = esp_random();
    if (++id == 0)
        ++id;
    return id;
}
// Tenths of a MiB, without floating-point printf.
unsigned tenthsMiB(uint64_t bytes) {
    return static_cast<unsigned>((bytes * 10 + 524288) / 1048576);
}
uint32_t since(uint32_t then) {
    return static_cast<uint32_t>(lv_tick_get() - then);
}
const char* errorText(uint8_t error) {
    switch (error) {
        case BANK_BUSY:
            return "Another storage operation is busy. Try again when it finishes.";
        case BANK_BAD_NAME:
            return "Use 1-23 letters/numbers, spaces, hyphens or underscores.";
        case BANK_NOT_FOUND:
            return "Bank not found.";
        case BANK_EXISTS:
            return "That name already exists. Choose a new name.";
        case BANK_BAD_FILE:
            return "Invalid Bank, or from an older WaveX version (recreate it). Nothing changed.";
        case BANK_NO_SPACE:
            return "Not enough free space on the card.";
        case BANK_NO_MEMORY:
            return "Not enough sample memory. Nothing changed.";
        case BANK_DEPENDENCY:
            return "A Voice or sample is missing or unsupported. Nothing changed.";
        case BANK_AUDIO_BUSY:
            return "Audio stop was not acknowledged. Nothing changed.";
        case BANK_NO_BANK:
            return "Open a Bank first.";
        case BANK_EMPTY_SLOT:
            return "An empty Preset slot was selected, or there is nothing to save.";
        case BANK_STALE:
            return "The Bank changed. Review the slots and try again.";
        case BANK_CONFIRM_REQUIRED:
            return "Replacing needs confirmation.";
        case BANK_POOL_FULL:
            return "Not enough free Voice slots for those Presets' Voices. Nothing changed.";
        case BANK_PRESET_FULL:
            return "Not enough free Preset slots. Nothing changed.";
        default:
            return "Card operation failed. Nothing was confirmed.";
    }
}
const char* clearErrorText(uint8_t error) {
    switch (error) {
        case PROJECT_OK:
            return "Cleared.";
        case PROJECT_BUSY:
            return "Another storage operation is busy. Nothing was cleared.";
        case PROJECT_UNSAVED:
            return "The sounds changed and are unsaved. Nothing was cleared.";
        case PROJECT_AUDIO_BUSY:
            return "Audio stop was not acknowledged. Nothing was cleared.";
        default:
            return "Could not clear the sounds. Check the Presets and Voices.";
    }
}
}  // namespace

const char* UIBankGridPage::contextLine() const {
    if (!importMode())
        return "Import Bank Presets into the Project";
    std::snprintf(
        context_line_, sizeof(context_line_), "Import into Preset slot %u", import_slot_ + 1u);
    return context_line_;
}

void UIBankGridPage::onEnter(lv_obj_t* parent) {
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
    capsLabelCreate(inspector_, "BANK", UI_PADDING_MEDIUM, y);
    bank_label_ = lv_label_create(inspector_);
    lv_obj_set_style_text_font(bank_label_, UI_FONT_TITLE, 0);
    lv_obj_set_style_text_color(bank_label_, UI_COLOR_FG, 0);
    lv_label_set_long_mode(bank_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(bank_label_, inner_w);
    lv_obj_set_pos(bank_label_, UI_PADDING_MEDIUM, y + 24);
    y += 76;
    capsLabelCreate(inspector_, "SELECTED", UI_PADDING_MEDIUM, y);
    selected_label_ = lv_label_create(inspector_);
    lv_obj_set_style_text_font(selected_label_, UI_FONT_MONO_VALUE, 0);
    lv_obj_set_style_text_color(selected_label_, UI_COLOR_FG, 0);
    lv_obj_set_pos(selected_label_, UI_PADDING_MEDIUM, y + 24);
    y += 76;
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
    detail_label_ = lv_label_create(inspector_);
    lv_obj_set_style_text_font(detail_label_, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(detail_label_, UI_COLOR_FG, 0);
    lv_label_set_long_mode(detail_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(detail_label_, inner_w);
    lv_obj_set_pos(detail_label_, UI_PADDING_MEDIUM, y + 24);
    hint_ = hintCreate(root_);

    moved_to_.fill(0xFF);
    setMessage(
        "Tap Presets to select, then Add selected. Shift: Voices, Replace all, Clear all, "
        "Save copy.");
    alive_ = inter_mcu_backend_link_alive();
    backend_epoch_ = inter_mcu_sample_session().epoch;
    if (alive_) {
        inter_mcu_request_track_binding(0xFF);
        inter_mcu_request_sample_mem_status();
        bindings_at_ = memory_at_ = lv_tick_get();
        sendRead(focus_);
    }
    timer_ = lv_timer_create(tick, 100, this);
    render();
}

void UIBankGridPage::onExit() {
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    nameSheetClose(sheet_);
    if (root_)
        lv_obj_delete(root_);
    root_ = inspector_ = bank_label_ = selected_label_ = memory_bar_ = memory_label_ = nullptr;
    detail_caption_ = detail_label_ = hint_ = nullptr;
    page_strip_ = Segmented{};
    for (auto& c: cells_)
        c.card = c.number = c.name = c.state = nullptr;
    confirm_ = Confirm::None;
    sheet_mode_ = Sheet::None;
    open_browsed_ = false;
    copy_samples_ = false;
    valid_ = false;
    clear_have_ = 0;
    clear_pending_ = 0;
    clear_after_export_ = false;
}

bool UIBankGridPage::ready() const {
    return alive_ && valid_ && since(received_at_) < kFreshMs && !status_.busy &&
           !status_.blocked && !pending_id_ && !clear_pending_;
}
bool UIBankGridPage::selected(uint8_t slot) const {
    return slot < kSlots && ((selection_[slot / 32] >> (slot % 32)) & 1u);
}
void UIBankGridPage::setSelected(uint8_t slot, bool on) {
    if (slot >= kSlots)
        return;
    const uint32_t bit = 1u << (slot % 32);
    selection_[slot / 32] = on ? selection_[slot / 32] | bit : selection_[slot / 32] & ~bit;
}
uint8_t UIBankGridPage::selectedCount() const {
    uint8_t count = 0;
    for (uint8_t slot = 0; slot < kSlots; ++slot)
        count += selected(slot);
    return count;
}
bool UIBankGridPage::pageSelected() const {
    bool any = false;
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        const uint8_t slot = static_cast<uint8_t>(page_ * kPageSlots + i);
        if (slots_[slot].known && slots_[slot].occupied) {
            if (!selected(slot))
                return false;
            any = true;
        }
    }
    return any;
}
void UIBankGridPage::setMessage(const char* text) {
    std::snprintf(message_, sizeof(message_), "%s", text);
}

void UIBankGridPage::sendRead(uint8_t slot) {
    BankOpMessage request;
    request.request_id = read_id_ = nextId();
    request.slot = read_slot_ = slot;
    requested_at_ = lv_tick_get();
    inter_mcu_send_bank_op(request);
}

// One outstanding read at a time: slots a preview needs, then unread cards on
// this page, then the focused card, which keeps the status fresh.
void UIBankGridPage::readNext() {
    if (!alive_ || since(requested_at_) < kReadMs)
        return;
    const bool answered = seen_id_ == read_id_;
    if (!answered && since(requested_at_) < kRefreshMs)
        return;
    if (confirm_ != Confirm::None && confirm_ != Confirm::ClearAll) {
        TrackBindingMessage binding;
        for (uint8_t t = 0; t < 16; ++t)
            if (inter_mcu_get_track_binding(t, &binding) && binding.preset_slot < kSlots &&
                !slots_[binding.preset_slot].known) {
                sendRead(binding.preset_slot);
                return;
            }
    }
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        const uint8_t slot = static_cast<uint8_t>(page_ * kPageSlots + i);
        if (!slots_[slot].known) {
            sendRead(slot);
            return;
        }
    }
    if (since(requested_at_) >= kRefreshMs)
        sendRead(focus_);
}

void UIBankGridPage::invalidateBank() {
    for (auto& slot: slots_)
        slot = SlotInfo{};
    std::memset(selection_, 0, sizeof(selection_));
    moved_to_.fill(0xFF);
    confirm_ = Confirm::None;
}

void UIBankGridPage::absorb(const BankStatusMessage& received) {
    const bool bank_changed = !valid_ || received.revision != bank_revision_ ||
                              received.loaded != status_.loaded ||
                              std::strncmp(received.name, bank_name_, sizeof(bank_name_)) != 0;
    if (bank_changed) {
        invalidateBank();
        bank_revision_ = received.revision;
        std::snprintf(bank_name_, sizeof(bank_name_), "%s", received.loaded ? received.name : "");
    }
    auto& slot = slots_[received.slot];
    slot.known = true;
    slot.occupied = received.loaded && received.occupied;
    std::snprintf(slot.name, sizeof(slot.name), "%s", slot.occupied ? received.preset : "");
    slot.type = slot.occupied ? received.preset_type : 0;
    slot.refs = slot.occupied ? received.preset_refs : 0;
    bank_presets_ = received.loaded ? received.presets : 0;
    bank_voices_ = received.loaded ? received.voices : 0;
    if (!slot.occupied)
        setSelected(received.slot, false);
    status_ = received;
    valid_ = true;
    received_at_ = lv_tick_get();
}

void UIBankGridPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    const uint32_t epoch = inter_mcu_sample_session().epoch;
    if (alive != alive_ || epoch != backend_epoch_) {
        alive_ = alive;
        backend_epoch_ = epoch;
        valid_ = false;
        confirm_ = Confirm::None;
        clear_have_ = 0;
        clear_after_export_ = false;
        if (!alive)
            clear_pending_ = 0;
        setMessage(alive ? "Reading the Bank. Check the last result if an operation was "
                           "unconfirmed."
                         : "Audio engine disconnected. Pending outcome is unconfirmed.");
        UINavigator::instance().refreshSoftkeys();
    }
    BankStatusMessage received;
    if (alive_ && inter_mcu_get_bank_status(&received) && received.request_id == read_id_ &&
        received.request_id != seen_id_ && received.slot == read_slot_ &&
        IsValidBankStatus(received)) {
        seen_id_ = received.request_id;
        const bool was_ready = ready();
        absorb(received);
        if (pending_id_ && received.completed_request_id == pending_id_ &&
            received.completed_op == pending_op_)
            finished(received);
        if (was_ready != ready())
            UINavigator::instance().refreshSoftkeys();
    }
    pollClearAll();
    if (clear_pending_) {
        ProjectStatusMessage project;
        if (alive_ && inter_mcu_get_project_status(&project) && IsValidProjectStatus(project) &&
            project.completed_request_id == clear_pending_)
            finishedClear(project);
        else if (since(clear_pending_at_) > kPendingMs) {
            clear_pending_ = 0;
            setMessage("Clear not confirmed. Check the Presets and Voices before retrying.");
            UINavigator::instance().refreshSoftkeys();
        }
    }
    BankImportResultMessage result;
    if (result_id_ && inter_mcu_get_bank_import_result(&result) &&
        result.request_id == result_id_) {
        result_id_ = 0;
        describeResult(result);
    }
    if (valid_ && since(received_at_) >= kFreshMs) {
        valid_ = false;
        UINavigator::instance().refreshSoftkeys();
    }
    if (pending_id_ && valid_ && !status_.busy && since(pending_at_) > kPendingMs) {
        pending_id_ = 0;
        setMessage("Operation not confirmed. Review the Bank and Project before retrying.");
        UINavigator::instance().refreshSoftkeys();
    }
    if (alive_ && since(memory_at_) >= kMemoryMs) {
        inter_mcu_request_sample_mem_status();
        memory_at_ = lv_tick_get();
    }
    if (alive_ && confirm_ != Confirm::None && since(bindings_at_) >= kBindingsMs) {
        inter_mcu_request_track_binding(0xFF);
        bindings_at_ = lv_tick_get();
    }
    inter_mcu_get_sample_mem_status(&memory_);
    memory_valid_ = memory_.small_total_bytes + memory_.large_total_bytes > 0;
    if (open_browsed_) {
        if (!alive_ || since(open_browsed_at_) >= kFreshMs)
            open_browsed_ = false;
        else if (ready()) {
            open_browsed_ = false;
            sendBankOp(BANK_OPEN, open_name_);
        }
    }
    readNext();
    render();
}

void UIBankGridPage::finished(const BankStatusMessage& received) {
    pending_id_ = 0;
    const uint8_t op = received.completed_op;
    if (op == BANK_IMPORT_ADD || op == BANK_IMPORT_REPLACE || op == BANK_IMPORT_ALL) {
        if (importMode() && received.error == BANK_STALE) {
            // The chosen Preset slot filled while the import was in flight.
            char text[sizeof(message_)];
            std::snprintf(text,
                          sizeof(text),
                          "Preset slot %u is no longer empty. Go back and choose another slot.",
                          import_slot_ + 1u);
            setMessage(text);
        } else {
            // The result follows the status; until then report the plain outcome.
            result_id_ = received.completed_request_id;
            setMessage(received.error == BANK_OK ? "Imported. Reading the result..."
                       : received.error == BANK_PARTIAL
                           ? "Some Voices failed. Reading the result..."
                           : errorText(received.error));
            if (received.error == BANK_OK)
                std::memset(selection_, 0, sizeof(selection_));
        }
    } else if (op == BANK_EXPORT && clear_after_export_) {
        // Save as Bank, then clear (Stage 8a): clear only once the file is written.
        clear_after_export_ = false;
        if (received.error == BANK_OK)
            sendClear(ClearAction::SaveThenClear);
        else {
            char text[sizeof(message_)];
            std::snprintf(text,
                          sizeof(text),
                          "The Bank was not saved, so nothing was cleared. %s",
                          errorText(received.error));
            setMessage(text);
        }
    } else if (op == BANK_EXPORT) {
        if (received.error == BANK_OK) {
            char text[sizeof(message_)];
            const int n = std::snprintf(text,
                                        sizeof(text),
                                        "Saved %u Preset%s and %u Voice%s as a new Bank, now open.",
                                        received.presets,
                                        received.presets == 1 ? "" : "s",
                                        received.voices,
                                        received.voices == 1 ? "" : "s");
            if (received.omitted && n > 0 && static_cast<size_t>(n) < sizeof(text))
                std::snprintf(text + n,
                              sizeof(text) - n,
                              " %u Voice%s not in the saved Presets %s left out.",
                              received.omitted,
                              received.omitted == 1 ? "" : "s",
                              received.omitted == 1 ? "was" : "were");
            setMessage(text);
        } else
            setMessage(errorText(received.error));
    } else if (op == BANK_SAVE_COPY)
        setMessage(received.error == BANK_OK ? "Copy saved, now open." : errorText(received.error));
    else if (op == BANK_OPEN || op == BANK_NEW)
        setMessage(received.error == BANK_OK ? "Bank opened." : errorText(received.error));
    else
        setMessage(errorText(received.error));
    UINavigator::instance().refreshSoftkeys();
}

void UIBankGridPage::describeResult(const BankImportResultMessage& result) {
    char text[sizeof(message_)];
    size_t n = 0;
    const auto put = [&](const char* format, auto... args) {
        if (n < sizeof(text)) {
            const int w = std::snprintf(text + n, sizeof(text) - n, format, args...);
            if (w > 0)
                n += static_cast<size_t>(w);
        }
    };
    unsigned placed = 0;
    uint8_t imported_bank_slot = 0xFF;
    for (uint8_t slot = 0; slot < kSlots; ++slot) {
        moved_to_[slot] =
            result.destination[slot] != BANK_IMPORT_NONE && result.destination[slot] != slot
                ? result.destination[slot]
                : 0xFF;
        if (result.destination[slot] != BANK_IMPORT_NONE) {
            ++placed;
            if (imported_bank_slot == 0xFF)
                imported_bank_slot = slot;
        }
    }
    if (importMode() && result.error == BANK_OK && imported_bank_slot != 0xFF) {
        put("Imported Bank Preset %u into Preset slot %u with %u Voice%s.",
            imported_bank_slot + 1u,
            import_slot_ + 1u,
            result.voices,
            result.voices == 1 ? "" : "s");
    } else if (importMode() && result.error == BANK_STALE) {
        put("Preset slot %u is no longer empty. Go back and choose another slot.",
            import_slot_ + 1u);
    } else if (result.error == BANK_OK || result.error == BANK_PARTIAL) {
        put("%u Preset%s %s, %u Voice%s copied.",
            placed,
            placed == 1 ? "" : "s",
            result.op == BANK_IMPORT_ADD ? "added" : "loaded",
            result.voices,
            result.voices == 1 ? "" : "s");
        if (result.moved) {
            put("%s", " Moved (Bank > Preset):");
            unsigned listed = 0;
            for (uint8_t slot = 0; slot < kSlots && listed < 6; ++slot)
                if (moved_to_[slot] != 0xFF) {
                    put(" %u>%u", slot + 1, moved_to_[slot] + 1);
                    ++listed;
                }
            if (result.moved > listed)
                put("%s", " ...");
        }
        if (result.error == BANK_PARTIAL)
            put("%s", " Some Presets or Voices failed and are missing.");
        if (result.voices_skipped)
            put(" %u Bank Voice%s no selected Preset uses %s not imported (Shift > Voices: All).",
                static_cast<unsigned>(result.voices_skipped),
                result.voices_skipped == 1 ? "" : "s",
                result.voices_skipped == 1 ? "was" : "were");
    } else if (result.error == BANK_POOL_FULL) {
        put("Needs %u Voice slot%s; %u free. Nothing changed.",
            result.voices_needed,
            result.voices_needed == 1 ? "" : "s",
            result.voices_free);
    } else if (result.error == BANK_PRESET_FULL) {
        put("Needs %u Preset slot%s; %u free. Nothing changed.",
            result.presets_needed,
            result.presets_needed == 1 ? "" : "s",
            result.presets_free);
    } else if (result.error == BANK_NO_MEMORY && result.needed_bytes) {
        const unsigned need = tenthsMiB(result.needed_bytes);
        const unsigned free = tenthsMiB(result.available_bytes);
        put("Needs %u.%u MB of sample memory; %u.%u MB free (%u new samples, %u free). "
            "Nothing changed.",
            need / 10,
            need % 10,
            free / 10,
            free % 10,
            static_cast<unsigned>(result.new_samples),
            static_cast<unsigned>(result.free_samples));
    } else
        put("%s", errorText(result.error));
    setMessage(text);
}

void UIBankGridPage::render() {
    if (!root_)
        return;
    char text[64];
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        auto& c = cells_[i];
        const uint8_t slot = static_cast<uint8_t>(page_ * kPageSlots + i);
        const auto& info = slots_[slot];
        std::snprintf(text, sizeof(text), "%u", slot + 1);
        labelSet(c.number, text);
        labelSet(c.name, !info.known ? "" : info.occupied ? info.name : "empty");
        if (moved_to_[slot] != 0xFF)
            std::snprintf(text, sizeof(text), "-> PRESET %u", moved_to_[slot] + 1);
        else if (selected(slot))
            std::snprintf(text, sizeof(text), "SELECTED");
        else if (info.known && info.occupied)
            std::snprintf(text,
                          sizeof(text),
                          "%s %uv",
                          info.type == PRESET_TYPE_DRUM ? "DRUM" : "KEYS",
                          info.refs);
        else
            std::snprintf(text, sizeof(text), "%s", info.known ? "" : "...");
        labelSet(c.state, text);
        const bool on = selected(slot);
        lv_obj_set_style_bg_color(c.card, on ? UI_COLOR_ACCENT : UI_COLOR_CARD, 0);
        const lv_color_t fg = on ? UI_COLOR_ACCENT_FG : UI_COLOR_FG;
        lv_obj_set_style_text_color(c.name, info.occupied ? fg : UI_COLOR_DIMMER, 0);
        lv_obj_set_style_text_color(c.number, on ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM, 0);
        lv_obj_set_style_text_color(c.state, on ? UI_COLOR_ACCENT_FG : UI_COLOR_DIM, 0);
        cardSetFocus(c.card, slot == focus_);
    }
    segmentedSetChecked(page_strip_, page_);
    renderInspector();
    labelSet(
        hint_,
        !alive_                     ? "Audio engine disconnected"
        : valid_ && status_.busy    ? "Bank operation in progress..."
        : valid_ && status_.blocked ? "Another storage operation is busy."
        : pending_id_
            ? "Waiting for the audio engine..."
            : "Turn to move; the other encoder turns pages. Push selects. Tap a Preset or page.");
}

void UIBankGridPage::renderInspector() {
    char text[sizeof(message_)];
    labelSet(bank_label_, !valid_ ? "reading..." : bank_name_[0] ? bank_name_ : "none open");
    std::snprintf(text, sizeof(text), "%u of %u", selectedCount(), bank_presets_);
    labelSet(selected_label_, text);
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
    if (confirm_ != Confirm::None) {
        labelSet(detail_caption_, "WILL CHANGE");
        previewText(text, sizeof(text));
        labelSet(detail_label_, text);
    } else {
        labelSet(detail_caption_, "LAST RESULT");
        labelSet(detail_label_, message_);
    }
}

// Tracks keep their Preset slot numbers: a replaced slot changes what its Tracks play.
size_t UIBankGridPage::previewText(char* out, size_t cap, bool with_header) const {
    if (confirm_ == Confirm::ClearAll) {
        uint16_t mask = 0;
        TrackBindingMessage binding;
        for (uint8_t t = 0; t < 16; ++t)
            if (inter_mcu_get_track_binding(t, &binding) && binding.preset_slot < kSlots)
                mask = static_cast<uint16_t>(mask | (1u << t));
        if (!clearAsked())
            return std::snprintf(out, cap, "Reading the sounds...");
        return FormatClearSummary(out, cap, clear_voices_, clear_presets_, mask, clear_unsaved_);
    }
    if (confirm_ == Confirm::SaveCopy)
        return std::snprintf(out,
                             cap,
                             "Copy the open Bank as \"%s\". WAVs: %s.\n%s",
                             copy_name_,
                             copy_samples_ ? "On" : "Off",
                             copy_samples_
                                 ? "Every Voice's WAVs are copied beside the new Bank, so it can "
                                   "move to another card."
                                 : "The copy still reads the samples where they are.");
    size_t n = std::snprintf(out,
                             cap,
                             "%s",
                             !with_header ? ""
                             : confirm_ == Confirm::ReplaceAll
                                 ? "Every Preset and Voice in the Project is replaced by this "
                                   "Bank. Unsaved edits are lost.\n"
                                 : "Selected Presets replace the Project Presets at the same "
                                   "numbers.\n");
    unsigned listed = 0;
    TrackBindingMessage binding;
    for (uint8_t t = 0; t < 16 && n < cap; ++t) {
        if (!inter_mcu_get_track_binding(t, &binding) || binding.preset_slot >= kSlots)
            continue;
        const uint8_t slot = binding.preset_slot;
        if (confirm_ == Confirm::Replace && !selected(slot))
            continue;
        const auto& info = slots_[slot];
        const char* incoming = !info.known ? "reading..." : info.occupied ? info.name : "(none)";
        const int w =
            std::snprintf(out + n, cap - n, "T%u  %.14s > %.14s\n", t + 1, binding.name, incoming);
        if (w > 0)
            n += static_cast<size_t>(w);
        ++listed;
    }
    if (!listed && n < cap)
        n += std::snprintf(out + n, cap - n, "No Track plays these Presets.");
    return n;
}

void UIBankGridPage::focus(int slot) {
    focus_ = static_cast<uint8_t>((slot % kSlots + kSlots) % kSlots);
    if (focus_ / kPageSlots != page_)
        showPage(static_cast<uint8_t>(focus_ / kPageSlots));
    render();
}
// A tap on the page strip lands on the same cell of that page, as NAV_B does.
void UIBankGridPage::stripTapped(uint8_t page) {
    if (sheet_.open() || page >= kPages || confirm_ != Confirm::None)
        return;
    focus(page * kPageSlots + focus_ % kPageSlots);
}
void UIBankGridPage::showPage(uint8_t page) {
    page_ = static_cast<uint8_t>(page % kPages);
    if (focus_ / kPageSlots != page_)
        focus_ = static_cast<uint8_t>(page_ * kPageSlots);
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIBankGridPage::toggle(uint8_t slot) {
    if (!ready() || confirm_ != Confirm::None || !slots_[slot].occupied)
        return;
    if (importMode()) {
        // Single selection: picking a different slot replaces the one held,
        // and picking the held slot again leaves none selected.
        const bool was = selected(slot);
        std::memset(selection_, 0, sizeof(selection_));
        setSelected(slot, !was);
    } else
        setSelected(slot, !selected(slot));
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIBankGridPage::togglePage() {
    const bool on = !pageSelected();
    for (uint8_t i = 0; i < kPageSlots; ++i) {
        const uint8_t slot = static_cast<uint8_t>(page_ * kPageSlots + i);
        if (slots_[slot].occupied)
            setSelected(slot, on);
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIBankGridPage::beginConfirm(Confirm kind) {
    if (!ready())
        return;
    confirm_ = kind;
    if (kind != Confirm::SaveCopy) {
        inter_mcu_request_track_binding(0xFF);
        bindings_at_ = lv_tick_get();
    }
    UINavigator::instance().setShift(false);
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIBankGridPage::sendImport(uint8_t op) {
    if (!ready())
        return;
    BankImportMessage request;
    request.request_id = nextId();
    request.revision = status_.revision;
    request.op = op;
    if (op != BANK_IMPORT_ADD)
        request.flags = BANK_CONFIRM_REPLACE;
    if (allVoices_ && op != BANK_IMPORT_ALL)
        request.flags = static_cast<uint8_t>(request.flags | BANK_IMPORT_ALL_VOICES);
    if (op != BANK_IMPORT_ALL)
        std::memcpy(request.selection, selection_, sizeof(selection_));
    if (importMode())
        request.destination = import_slot_;
    confirm_ = Confirm::None;
    if (inter_mcu_send_bank_import(request) != ESP_OK) {
        setMessage("Link busy. Try again.");
    } else {
        pending_id_ = read_id_ = request.request_id;
        pending_op_ = op;
        pending_at_ = requested_at_ = lv_tick_get();
        moved_to_.fill(0xFF);
        setMessage("Importing...");
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIBankGridPage::sendBankOp(uint8_t op, const char* name, uint8_t flags) {
    if (!ready() || !WaveX::BankFile::ValidName(name)) {
        setMessage(errorText(BANK_BAD_NAME));
        render();
        return;
    }
    BankOpMessage request;
    request.request_id = nextId();
    request.revision = status_.revision;
    request.op = op;
    request.flags = flags;
    detail::CopyWireString(request.name, sizeof(request.name), name);
    if (inter_mcu_send_bank_op(request) != ESP_OK)
        setMessage("Link busy. Try again.");
    else {
        pending_id_ = read_id_ = request.request_id;
        pending_op_ = op;
        pending_at_ = requested_at_ = lv_tick_get();
        read_slot_ = request.slot;
        setMessage(op == BANK_OPEN        ? "Opening Bank..."
                   : op == BANK_SAVE_COPY ? "Copying the Bank..."
                                          : "Creating Bank...");
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIBankGridPage::sendExport(const char* name, bool then_clear) {
    if (!ready() || !WaveX::BankFile::ValidName(name)) {
        setMessage(errorText(BANK_BAD_NAME));
        render();
        return;
    }
    BankExportMessage request;
    request.request_id = nextId();
    request.revision = status_.revision;
    detail::CopyWireString(request.name, sizeof(request.name), name);
    if (inter_mcu_send_bank_export(request) != ESP_OK)
        setMessage("Link busy. Try again.");
    else {
        pending_id_ = read_id_ = request.request_id;
        pending_op_ = BANK_EXPORT;
        pending_at_ = requested_at_ = lv_tick_get();
        clear_after_export_ = then_clear;
        setMessage(then_clear
                       ? "Saving the whole set as a new Bank, then clearing..."
                       : "Saving the whole set, every Preset and every Voice, as a new Bank...");
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIBankGridPage::openSheet(Sheet mode) {
    if (sheet_.open() || !ready())
        return;
    sheet_mode_ = mode;
    UINavigator::instance().setShift(false);
    NameSheetConfig cfg;
    cfg.initial = "";
    cfg.placeholder = mode == Sheet::SaveAs || mode == Sheet::SaveAsThenClear
                          ? "New Bank name for every Project Preset"
                      : mode == Sheet::SaveCopy ? "Name for the copy of this Bank"
                                                : "Name for a new, empty Bank";
    cfg.accepted = kNameSheetFileChars;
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
            if (mode == Sheet::SaveAs || mode == Sheet::SaveAsThenClear) {
                if (mode == Sheet::SaveAsThenClear) {
                    if (!WaveX::BankFile::ValidName(name)) {
                        setMessage(errorText(BANK_BAD_NAME));  // the question stays open
                        render();
                        UINavigator::instance().refreshSoftkeys();
                        return;
                    }
                    confirm_ = Confirm::None;
                }
                sendExport(name, mode == Sheet::SaveAsThenClear);
            } else if (mode == Sheet::SaveCopy) {
                if (!WaveX::BankFile::ValidName(name)) {
                    setMessage(errorText(BANK_BAD_NAME));
                    render();
                    UINavigator::instance().refreshSoftkeys();
                    return;
                }
                std::snprintf(copy_name_, sizeof(copy_name_), "%s", name);
                copy_samples_ = false;
                beginConfirm(Confirm::SaveCopy);
            } else
                sendBankOp(BANK_NEW, name);
        },
        [this] {
            // Cancelling the name leaves the Clear all question open.
            sheet_mode_ = Sheet::None;
            nameSheetClose(sheet_);
            UINavigator::instance().refreshSoftkeys();
        });
    UINavigator::instance().refreshSoftkeys();
}

// Clear all sounds (Stage 8a, decision 23). Three answers are read first: the Daisy's
// unsaved state (a Project status), and the Voice and Preset counts (page 0 of each Pool
// carries the whole Pool's count). The Track list comes from the Track bindings.
void UIBankGridPage::beginClearAll() {
    if (!ready())
        return;
    confirm_ = Confirm::ClearAll;
    clear_have_ = 0;
    clear_asked_at_ = lv_tick_get();
    ProjectOpMessage project;
    project.request_id = clear_project_id_ = nextId();
    inter_mcu_send_project_op(project);
    PoolPageReqMessage voices;
    voices.request_id = clear_voice_id_ = nextId();
    inter_mcu_request_pool_page(voices);
    PresetPageReqMessage presets;
    presets.request_id = clear_preset_id_ = nextId();
    inter_mcu_request_preset_page(presets);
    inter_mcu_request_track_binding(0xFF);
    bindings_at_ = lv_tick_get();
    UINavigator::instance().setShift(false);
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIBankGridPage::pollClearAll() {
    if (confirm_ != Confirm::ClearAll || clear_have_ == 7)
        return;
    ProjectStatusMessage project;
    if (!(clear_have_ & 1) && inter_mcu_get_project_status(&project) &&
        project.request_id == clear_project_id_ && IsValidProjectStatus(project)) {
        project_ = project;
        clear_have_ |= 1;
    }
    PoolPageMessage voices;
    if (!(clear_have_ & 2) && inter_mcu_get_pool_page(&voices) &&
        voices.request_id == clear_voice_id_) {
        clear_voices_ = voices.count;
        clear_have_ |= 2;
    }
    PresetPageMessage presets;
    if (!(clear_have_ & 4) && inter_mcu_get_preset_page(&presets) &&
        presets.request_id == clear_preset_id_) {
        clear_presets_ = presets.count;
        clear_have_ |= 4;
    }
    if (clear_have_ == 7) {
        clear_unsaved_ = ClearNeedsUnsavedChoice(project_);
        UINavigator::instance().refreshSoftkeys();
    } else if (since(clear_asked_at_) > kClearReadMs) {
        confirm_ = Confirm::None;
        clear_have_ = 0;
        setMessage("Could not read the sounds. Nothing was cleared. Try again.");
        UINavigator::instance().refreshSoftkeys();
    }
}
bool UIBankGridPage::clearUnsaved() const {
    return clear_unsaved_;
}
void UIBankGridPage::answerClear(ClearChoice choice) {
    if (!clearAsked())
        return;
    switch (ResolveClear(choice, clear_unsaved_)) {
        case ClearAction::Abort:
            confirm_ = Confirm::None;
            clear_have_ = 0;
            setMessage("Cancelled. The sounds are unchanged.");
            render();
            UINavigator::instance().refreshSoftkeys();
            return;
        case ClearAction::SaveThenClear:
            openSheet(Sheet::SaveAsThenClear);  // needs a name; the dialog stays open behind it
            return;
        default:
            sendClear(ResolveClear(choice, clear_unsaved_));
            return;
    }
}
void UIBankGridPage::sendClear(ClearAction action) {
    if (!alive_) {
        setMessage("Audio engine disconnected. Nothing was cleared.");
        return;
    }
    ProjectOpMessage request;
    request.request_id = nextId();
    request.op = PROJECT_CLEAR_SOUNDS;
    request.flags = ProjectFlagsFor(action);
    confirm_ = Confirm::None;
    clear_have_ = 0;
    if (inter_mcu_send_project_op(request) != ESP_OK)
        setMessage("Link busy. Try again.");
    else {
        clear_pending_ = request.request_id;
        clear_pending_at_ = lv_tick_get();
        setMessage("Clearing the sounds...");
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIBankGridPage::finishedClear(const ProjectStatusMessage& status) {
    clear_pending_ = 0;
    if (status.completed_op == PROJECT_CLEAR_SOUNDS && status.error == PROJECT_OK) {
        // Both Pools are empty: the cursor's Preset and Voice no longer exist, and the
        // Pool views re-read (page 0 of each; their own refresh does the rest).
        clearCurrentPreset();
        clearCurrentVoice();
        PoolPageReqMessage voices;
        voices.request_id = nextId();
        inter_mcu_request_pool_page(voices);
        PresetPageReqMessage presets;
        presets.request_id = nextId();
        inter_mcu_request_preset_page(presets);
        inter_mcu_request_track_binding(0xFF);
        char text[sizeof(message_)];
        std::snprintf(
            text,
            sizeof(text),
            "Cleared %u Voice%s and %u Preset%s. Every Track is silent. Samples stay loaded.",
            clear_voices_,
            clear_voices_ == 1 ? "" : "s",
            clear_presets_,
            clear_presets_ == 1 ? "" : "s");
        setMessage(text);
    } else if (status.error == PROJECT_UNSAVED) {
        // The sounds changed after the dialog read them: ask again with what is true now.
        setMessage(clearErrorText(status.error));
        beginClearAll();
        return;
    } else
        setMessage(clearErrorText(status.error));
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIBankGridPage::browse() {
    if (!ready())
        return;
    UINavigator::instance().push(createBankBrowserPage(
        [this](const char* name) {
            std::snprintf(open_name_, sizeof(open_name_), "%s", name);
            open_browsed_ = true;
            open_browsed_at_ = lv_tick_get();
        },
        browser_index_));
}

void UIBankGridPage::tick(lv_timer_t* timer) {
    static_cast<UIBankGridPage*>(lv_timer_get_user_data(timer))->service();
}
void UIBankGridPage::cellClicked(lv_event_t* event) {
    auto& cell = *static_cast<Cell*>(lv_event_get_user_data(event));
    auto& self = *cell.owner;
    if (self.sheet_.open())
        return;
    const uint8_t slot = static_cast<uint8_t>(self.page_ * kPageSlots + cell.index);
    self.focus_ = slot;
    self.toggle(slot);
    self.render();
}
void UIBankGridPage::onInput(const InputEvent& event) {
    if (sheet_.open())
        return;
    if (event.steps()) {
        // NAV_A moves one slot; NAV_B moves a 16-slot page, landing on the same cell.
        if (confirm_ == Confirm::None)
            focus(focus_ + event.steps() * (event.isNavBTurn() ? kPageSlots : 1));
    } else if (event.isPush())
        toggle(focus_);
}

std::array<Softkey, NUM_SOFTKEYS> UIBankGridPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    if (sheet_.open()) {
        keys[0] = {"Cancel", [this] { nameSheetCancel(sheet_); }};
        keys[5] = {
            "Confirm", [this] { nameSheetConfirm(sheet_); }, true, "", false, SoftkeyRole::Primary};
        return keys;
    }
    if (confirm_ == Confirm::ClearAll) {
        const bool asked = clearAsked();
        keys[0] = {"Cancel", [this] { answerClear(ClearChoice::Cancel); }};
        if (asked && clear_unsaved_)
            keys[2] = {"Save as Bank...",
                       [this] { answerClear(ClearChoice::SaveAsBank); },
                       ready(),
                       "Waiting for the audio engine"};
        const bool nothing = asked && !clear_voices_ && !clear_presets_;
        keys[5] = {"Clear",
                   [this] { answerClear(ClearChoice::Clear); },
                   asked && !nothing && ready(),
                   !asked    ? "Reading the sounds"
                   : nothing ? "There are no sounds"
                             : "Waiting for the audio engine",
                   false,
                   SoftkeyRole::Destructive};
        return keys;
    }
    if (confirm_ != Confirm::None) {
        keys[0] = {"Cancel", [this] {
                       confirm_ = Confirm::None;
                       setMessage("Cancelled. The Project and Bank are unchanged.");
                       render();
                       UINavigator::instance().refreshSoftkeys();
                   }};
        if (confirm_ == Confirm::SaveCopy) {
            keys[3] = {copy_samples_ ? "Exclude WAVs" : "Include WAVs", [this] {
                           copy_samples_ = !copy_samples_;
                           render();
                           UINavigator::instance().refreshSoftkeys();
                       }};
            keys[5] = {"Save copy",
                       [this] {
                           confirm_ = Confirm::None;
                           sendBankOp(BANK_SAVE_COPY,
                                      copy_name_,
                                      copy_samples_ ? BANK_WITH_SAMPLES : uint8_t{0});
                       },
                       ready(),
                       "Waiting for the audio engine",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        const uint8_t op = confirm_ == Confirm::ReplaceAll ? BANK_IMPORT_ALL : BANK_IMPORT_REPLACE;
        keys[5] = {confirm_ == Confirm::ReplaceAll ? "Replace all" : "Replace",
                   [this, op] { sendImport(op); },
                   ready(),
                   "Waiting for the audio engine",
                   false,
                   SoftkeyRole::Primary};
        return keys;
    }
    // Slot 0 is the view (which Bank is open); slot 5 is the main commit. The encoders
    // cross all eight pages, so there is no page key.
    keys[0] = {"Open...", [this] { browse(); }, ready(), "Reading the Bank"};
    if (importMode()) {
        // A single target slot: no page-wide select, Replace or export - see
        // createBankImportPage().
        char label[24];
        std::snprintf(label, sizeof(label), "Import to slot %u", import_slot_ + 1u);
        keys[5] = {label,
                   [this] { sendImport(BANK_IMPORT_ADD); },
                   ready() && selectedCount() == 1,
                   "Select one Preset first",
                   false,
                   SoftkeyRole::Primary};
        return keys;
    }
    const bool any = selectedCount() != 0;
    keys[1] = {"New...", [this] { openSheet(Sheet::New); }, ready(), "Reading the Bank"};
    keys[2] = {pageSelected() ? "Clear page" : "Select page",
               [this] { togglePage(); },
               ready() && status_.loaded,
               "Open a Bank first"};
    keys[3] = {"Replace...",
               [this] { beginConfirm(Confirm::Replace); },
               ready() && any,
               "Select Presets first"};
    keys[4] = {
        "Save as Bank...", [this] { openSheet(Sheet::SaveAs); }, ready(), "Reading the Bank"};
    keys[5] = {any || !allVoices_ ? "Add selected" : "Add Voices",
               [this] { sendImport(BANK_IMPORT_ADD); },
               ready() && (any || allVoices_),
               "Select Presets first",
               false,
               SoftkeyRole::Primary};
    return keys;
}

std::array<Softkey, NUM_SOFTKEYS> UIBankGridPage::getShiftedSoftkeys() {
    // Only the plain Browse state has a Shift row: rare or destructive actions.
    if (sheet_.open() || confirm_ != Confirm::None || importMode())
        return {};
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    keys[0] = {allVoices_ ? "Named Voices" : "All Voices", [this] {
                   allVoices_ = !allVoices_;
                   UINavigator::instance().setShift(false);
                   setMessage(allVoices_ ? "Add and Replace also bring the Bank Voices no selected "
                                           "Preset names."
                                         : "Add and Replace bring only the Voices the selected "
                                           "Presets name.");
                   render();
                   UINavigator::instance().refreshSoftkeys();
               }};
    keys[1] = {"Replace all...",
               [this] { beginConfirm(Confirm::ReplaceAll); },
               ready() && status_.loaded,
               "Open a Bank first"};
    keys[2] = {"Clear all...",
               [this] { beginClearAll(); },
               ready(),
               "Reading the Bank",
               false,
               SoftkeyRole::Destructive};
    keys[3] = {"Clear selection",
               [this] {
                   std::memset(selection_, 0, sizeof(selection_));
                   UINavigator::instance().setShift(false);
                   render();
                   UINavigator::instance().refreshSoftkeys();
               },
               selectedCount() != 0,
               "Nothing selected"};
    keys[4] = {"Save copy...",
               [this] { openSheet(Sheet::SaveCopy); },
               ready() && status_.loaded,
               "Open a Bank first"};
    return keys;
}

size_t UIBankGridPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "bankready", ready());
    len = AppendKvInt(out, cap, len, "bankpage", page_ + 1);
    len = AppendKvInt(out, cap, len, "bankfocus", focus_ + 1);
    len = AppendKvInt(out, cap, len, "bankselected", selectedCount());
    len = AppendKvInt(out, cap, len, "bankpresets", bank_presets_);
    len = AppendKvInt(out, cap, len, "bankvoices", bank_voices_);
    len = AppendKvInt(out, cap, len, "bankallvoices", allVoices_);
    len = AppendKvInt(out, cap, len, "bankconfirm", static_cast<int>(confirm_));
    len = AppendKvInt(out, cap, len, "bankpending", pending_id_ != 0 || clear_pending_ != 0);
    len = AppendKvInt(
        out, cap, len, "bankclear", confirm_ == Confirm::ClearAll ? 1 + clearAsked() : 0);
    len = AppendKvInt(out, cap, len, "bankclearunsaved", clear_unsaved_);
    len = AppendKvInt(out, cap, len, "bankbusy", valid_ && status_.busy);
    len = AppendKvInt(out, cap, len, "bankerror", status_.error);
    const auto& focused = slots_[focus_];
    len = AppendKvText(out, cap, len, "bankfocusname", focused.occupied ? focused.name : "");
    len = AppendKvText(out,
                       cap,
                       len,
                       "bankfocustype",
                       !focused.occupied                  ? "none"
                       : focused.type == PRESET_TYPE_DRUM ? "DRUM"
                                                          : "KEYS");
    if (confirm_ != Confirm::None) {
        char will[sizeof(message_)];
        previewText(will, sizeof(will), false);
        len = AppendKvText(out, cap, len, "bankwill", will);
    }
    len = AppendKvText(out, cap, len, "bankmsg", message_);
    return AppendKvText(out, cap, len, "bankname", bank_name_);
}

// SELECT <n> toggles Bank Preset slot n (1-128); NAME <text> fills an open name
// sheet; OPEN <name> opens a saved Bank by file name (the browser's typed-name
// path, for the bench).
bool UIBankGridPage::consoleCommand(const char* args, char* reply, size_t cap) {
    if (!args || !root_)
        return false;
    if (std::strncmp(args, "OPEN ", 5) == 0) {
        if (!ready() || !WaveX::BankFile::ValidName(args + 5))
            return false;
        sendBankOp(BANK_OPEN, args + 5);
        std::snprintf(reply, cap, "ok");
        return true;
    }
    if (std::strncmp(args, "SELECT ", 7) == 0) {
        const int slot = std::atoi(args + 7) - 1;
        if (slot < 0 || slot >= kSlots || !ready() || !slots_[slot].occupied)
            return false;
        focus(slot);
        toggle(static_cast<uint8_t>(slot));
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

std::shared_ptr<UIPage> createBankGridPage() {
    return std::make_shared<UIBankGridPage>();
}
std::shared_ptr<UIPage> createBankGridPage(bool from_presets) {
    return std::make_shared<UIBankGridPage>(from_presets);
}
std::shared_ptr<UIPage> createBankImportPage(uint8_t preset_slot) {
    return std::make_shared<UIBankGridPage>(true, preset_slot);
}
}  // namespace wavex_ui
