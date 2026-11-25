#include "ui/ui_preset_edit_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/preset_commands.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pool_page.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {
using M = PresetEditModel;
// The list of refs, the focused ref's eight fields, the Preset's four, then the
// encoder strip. Heights add up to UI_CONTENT_HEIGHT.
constexpr int kRowH = 32;
constexpr int kRowGap = 2;
constexpr int kListY = 8;
constexpr int kTileH = 110;
constexpr int kTileGap = 8;
constexpr int kRefTilesY = kListY + 8 * kRowH + 7 * kRowGap + 8;
constexpr int kGlobalTilesY = kRefTilesY + kTileH + kTileGap;
constexpr int kHintY = kGlobalTilesY + kTileH + 6;
constexpr uint32_t kReadMs = 500;
constexpr uint32_t kPendingMs = 5000;
constexpr uint32_t kErrorMs = 6000;
// Columns of a ref row (x, width).
constexpr int kColIndex = 14, kColVoice = 52, kColKeys = 500, kColVel = 690, kColVol = 860,
              kColPan = 990, kColTune = 1100;
const char* const kLabels[M::kFields] = {"KEY LO",
                                         "KEY HI",
                                         "VEL LO",
                                         "VEL HI",
                                         "VOLUME",
                                         "PAN",
                                         "TUNE",
                                         "FINE",
                                         "MASTER",
                                         "TRANSPOSE",
                                         "EFFECT SEND",
                                         "TYPE"};
const char* const kUnits[M::kFields] = {nullptr,
                                        nullptr,
                                        nullptr,
                                        nullptr,
                                        "%",
                                        nullptr,
                                        "st",
                                        "ct",
                                        "%",
                                        "st",
                                        "% no FX yet",
                                        nullptr};
const char* const kBadges[4] = {"E1", "E2", "E3", "E4"};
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
void noteName(uint8_t note, char* out, size_t cap) {
    static const char* const names[] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    std::snprintf(out, cap, "%s%d", names[note % 12], note / 12 - 1);
}
void panText(int pan, char* out, size_t cap) {
    if (!pan)
        std::snprintf(out, cap, "C");
    else
        std::snprintf(out, cap, "%c %d", pan < 0 ? 'L' : 'R', pan < 0 ? -pan : pan);
}
bool percentField(uint8_t field) {
    return field == M::Volume || field == M::Pan || field == M::Master || field == M::Send;
}
// A field's value as the tile shows it.
void fieldText(uint8_t field, int value, char* out, size_t cap) {
    switch (field) {
        case M::Pan:
            panText(value, out, cap);
            break;
        case M::Coarse:
        case M::Fine:
        case M::Transpose:
            std::snprintf(out, cap, "%+d", value);
            break;
        case M::Type:
            std::snprintf(out, cap, "%s", value ? "Drum" : "Melodic");
            break;
        default:
            std::snprintf(out, cap, "%d", value);
    }
}
}  // namespace

UIPresetEditPage::UIPresetEditPage(uint8_t slot, uint32_t id) : id_(id), slot_(slot) {
    model_.Reset(slot);
    std::snprintf(context_, sizeof(context_), "Slot %u", slot + 1u);
}

void UIPresetEditPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    const int list_w = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD;
    for (uint8_t i = 0; i < kRows; ++i) {
        auto& r = rows_[i];
        r.owner = this;
        r.index = i;
        r.card = cardCreate(root_, UI_PAGE_PAD, kListY + i * (kRowH + kRowGap), list_w, kRowH);
        lv_obj_add_flag(r.card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r.card, rowClicked, LV_EVENT_CLICKED, &r);
        const auto label = [&](lv_obj_t*& out, int x, int w, const lv_font_t* font) {
            out = lv_label_create(r.card);
            lv_obj_set_style_text_font(out, font, 0);
            lv_obj_set_style_text_color(out, UI_COLOR_FG, 0);
            lv_label_set_long_mode(out, LV_LABEL_LONG_DOT);
            lv_obj_set_width(out, w);
            lv_obj_set_pos(out, x, (kRowH - lv_font_get_line_height(font)) / 2 - 2);
            lv_label_set_text(out, "");
        };
        label(r.number, kColIndex, 30, UI_FONT_MONO_SMALL);
        label(r.voice, kColVoice, kColKeys - kColVoice - 10, UI_FONT_BODY);
        label(r.keys, kColKeys, 180, UI_FONT_MONO_SMALL);
        label(r.velocity, kColVel, 160, UI_FONT_MONO_SMALL);
        label(r.volume, kColVol, 120, UI_FONT_MONO_SMALL);
        label(r.pan, kColPan, 100, UI_FONT_MONO_SMALL);
        label(r.tune, kColTune, 140, UI_FONT_MONO_SMALL);
    }

    const int ref_w = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - 7 * kTileGap) / 8;
    const int global_w = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - 3 * kTileGap) / 4;
    for (uint8_t f = 0; f < kTiles; ++f) {
        const bool global = f >= M::kRefFields;
        const int column = global ? f - M::kRefFields : f;
        const int w = global ? global_w : ref_w;
        tiles_[f] = valueTileCreate(root_,
                                    UI_PAGE_PAD + column * (w + kTileGap),
                                    global ? kGlobalTilesY : kRefTilesY,
                                    w,
                                    kTileH,
                                    kLabels[f],
                                    kUnits[f]);
        // A 150 px ref tile has no room for a badge beside its label; the encoder
        // strip below names E1-E4 for the focused group. The wide Preset tiles
        // carry theirs.
        if (global)
            valueTileSetBadge(tiles_[f], kBadges[f % 4]);
        valueTileSetOnAdjust(tiles_[f], [this, f](int steps) {
            focusField(f);
            adjust(f, steps);
        });
        lv_obj_add_event_cb(
            tiles_[f].card,
            [](lv_event_t* e) {
                auto* self = static_cast<UIPresetEditPage*>(lv_event_get_user_data(e));
                const auto* target = lv_event_get_target_obj(e);
                for (uint8_t i = 0; i < kTiles; ++i)
                    if (self->tiles_[i].card == target)
                        self->focusField(i);
            },
            LV_EVENT_CLICKED,
            this);
    }

    hint_ = lv_label_create(root_);
    lv_obj_set_style_text_font(hint_, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(hint_, UI_COLOR_DIMMER, 0);
    lv_label_set_long_mode(hint_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint_, UI_CONTENT_WIDTH - 2 * (UI_PAGE_PAD + 8));
    lv_obj_set_pos(hint_, UI_PAGE_PAD + 8, kHintY);
    lv_label_set_text(hint_, "");
    strip_.Create(root_, UI_CONTENT_HEIGHT - kEncoderStripHeight);

    voice_names_.Reset();
    model_.Reset(slot_);
    alive_ = inter_mcu_backend_link_alive();
    backend_epoch_ = inter_mcu_sample_session().epoch;
    gone_ = false;
    refused_ = 0;
    setMessage("");
    read();
    timer_ = lv_timer_create(tick, 50, this);
    render();
}

void UIPresetEditPage::onExit() {
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    if (root_)
        lv_obj_delete(root_);
    root_ = hint_ = nullptr;
    strip_.Reset();
    for (auto& r: rows_)
        r = Row{};
    for (auto& t: tiles_)
        t = ValueTile{};
}

bool UIPresetEditPage::canLeave() {
    if (!alive_ || !model_.Dirty())
        return true;
    setMessage("Updating the Preset...");
    return false;
}

HeaderStatus UIPresetEditPage::headerStatus() const {
    HeaderStatus status;
    if (refused_) {
        status.text = "REFUSED";
        status.tone = HeaderTone::Err;
    } else if (alive_ && model_.Dirty()) {
        status.text = "UPDATING";
        status.tone = HeaderTone::Warn;
    }
    return status;
}

void UIPresetEditPage::setMessage(const char* text) {
    std::snprintf(message_, sizeof(message_), "%s", text);
}

void UIPresetEditPage::showError(uint8_t error) {
    refused_ = error;
    refused_at_ = lv_tick_get();
    setMessage(PresetCommands::ErrorText(error));
    UINavigator::instance().refreshContext();
    UINavigator::instance().refreshSoftkeys();
}

void UIPresetEditPage::read() {
    if (!alive_)
        return;
    PresetEditOpMessage op;
    if (model_.Get(nextId(), op) && inter_mcu_send_preset_edit(op) != ESP_OK)
        model_.SendFailed();
    read_at_ = lv_tick_get();
}

void UIPresetEditPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    const uint32_t epoch = inter_mcu_sample_session().epoch;
    if (alive != alive_ || epoch != backend_epoch_) {
        alive_ = alive;
        backend_epoch_ = epoch;
        model_.Reset(slot_);
        pending_at_ = 0;
        if (alive_)
            read();
        UINavigator::instance().refreshSoftkeys();
    }
    voice_names_.Service(alive_, lv_tick_get());
    if (select_pending_)
        select_pending_ = !selectCursorVoice(row_);
    const uint8_t was_count = model_.Count();
    const bool was_ready = model_.Ready();
    PresetEditSyncMessage sync;
    if (alive_ && inter_mcu_get_preset_edit_sync(&sync) && model_.Accept(sync)) {
        pending_at_ = 0;
        if (model_.Present() && model_.State().id != id_) {
            // The slot now holds another Preset; this page opened a different one.
            gone_ = true;
            model_.Reset(slot_);
            setMessage("That Preset was replaced. Go back and open it again.");
        } else if (!model_.Present() && model_.Valid()) {
            gone_ = true;
            setMessage("That Preset is gone. Go back.");
        }
        if (model_.Error() && !refused_)
            showError(model_.Error());
        if (grow_focus_ && !model_.Error() && model_.Count() > was_count) {
            row_ = static_cast<uint8_t>(model_.Count() - 1);
            grow_focus_ = false;
        }
        if (model_.Count() == 0)
            row_ = 0;
        else if (row_ >= model_.Count())
            row_ = static_cast<uint8_t>(model_.Count() - 1);
        UINavigator::instance().refreshSoftkeys();
    }
    if (refused_ && since(refused_at_) > kErrorMs) {
        refused_ = 0;
        model_.ClearError();
        setMessage("");
        UINavigator::instance().refreshContext();
    }
    if (alive_ && !gone_) {
        if (model_.Pending() && !pending_at_)
            pending_at_ = lv_tick_get();
        if (model_.Pending() && since(pending_at_) > kPendingMs) {
            // The reply may be lost after a successful edit. Read again; never
            // retry a mutation blindly or claim it failed.
            model_.Reset(slot_);
            pending_at_ = 0;
            setMessage("Edit not confirmed. Values shown follow the audio engine.");
            read();
        }
        PresetEditOpMessage op;
        if (model_.Next(nextId(), op)) {
            if (inter_mcu_send_preset_edit(op) != ESP_OK)
                model_.SendFailed();
            else
                pending_at_ = lv_tick_get();
        }
        serviceDeferred();
        if (!model_.Pending() && !model_.Dirty() && since(read_at_) >= kReadMs)
            read();
    }
    if (was_ready != model_.Ready())
        UINavigator::instance().refreshSoftkeys();
    render();
}

// A Voice chosen in the picker waits for a fresh Preset (the page re-reads it
// on re-entry), then goes out as one structural edit.
void UIPresetEditPage::serviceDeferred() {
    if (deferred_voice_ < 0 || !model_.Ready())
        return;
    const auto voice = static_cast<uint8_t>(deferred_voice_);
    deferred_voice_ = -1;
    PresetEditOpMessage op;
    const bool built = deferred_replace_ ? model_.ReplaceVoice(nextId(), replace_row_, voice, op)
                                         : model_.AddRef(nextId(), voice, op);
    if (!built) {
        setMessage(deferred_replace_ ? "That ref is gone." : "The Preset already has 8 Voices.");
        return;
    }
    grow_focus_ = !deferred_replace_;
    if (inter_mcu_send_preset_edit(op) != ESP_OK) {
        model_.SendFailed();
        setMessage("Link busy. Try again.");
    } else
        pending_at_ = lv_tick_get();
}

void UIPresetEditPage::removeRef() {
    PresetEditOpMessage op;
    if (!model_.RemoveRef(nextId(), row_, op))
        return;
    if (inter_mcu_send_preset_edit(op) != ESP_OK) {
        model_.SendFailed();
        setMessage("Link busy. Try again.");
    } else
        pending_at_ = lv_tick_get();
    UINavigator::instance().refreshSoftkeys();
}

void UIPresetEditPage::pickVoice(bool replace) {
    if (!model_.Ready())
        return;
    PresetEditOpMessage target;
    target.slot = model_.Slot();
    target.id = model_.State().id;
    target.revision = model_.State().revision;
    target.index = replace ? row_ : model_.Count();
    UINavigator::instance().setShift(false);
    UINavigator::instance().push(createVoicePreviewPickerPage(target));
}

// Makes the focused ref's Voice the cursor Voice (the Preset is left alone). The
// Voice's id comes from the Voice Pool names, so this can be a few ticks late.
bool UIPresetEditPage::selectCursorVoice(uint8_t row) {
    if (!model_.Present() || row >= model_.Count())
        return false;
    const uint8_t slot = model_.Ref(row).voice;
    const char* name = voice_names_.Name(slot);  // queues the Pool page
    const uint32_t id = voice_names_.Id(slot);
    if (!name || !id)
        return false;
    CursorObject voice;
    voice.slot = slot;
    voice.id = id;
    std::snprintf(voice.name, sizeof(voice.name), "%s", name);
    setCurrentVoice(voice);
    return true;
}

// The Voice editor works on the cursor Voice: no Track is needed, so a Preset no
// Track plays can be edited too.
void UIPresetEditPage::editVoice() {
    if (!alive_ || !model_.Ready() || row_ >= model_.Count() || !selectCursorVoice(row_))
        return;
    UINavigator::instance().setShift(false);
    UINavigator::instance().openModeTab(UiMode::Voice, modetab::kVoiceOsc);
}

void UIPresetEditPage::focusRow(int row) {
    if (!model_.Count())
        return;
    row_ = static_cast<uint8_t>(std::clamp(row, 0, static_cast<int>(model_.Count()) - 1));
    select_pending_ = !selectCursorVoice(row_);
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIPresetEditPage::focusField(int field) {
    field_ = static_cast<uint8_t>((field % kTiles + kTiles) % kTiles);
    render();
    UINavigator::instance().refreshSoftkeys();
}

void UIPresetEditPage::adjust(uint8_t field, int steps) {
    if (!alive_ || gone_ || field >= kTiles || !steps)
        return;
    if (field < M::kRefFields && row_ >= model_.Count()) {
        setMessage("Add a Voice first: Add Voice...");
        return;
    }
    bool changed;
    if (field == M::Type)
        changed = model_.Set(row_, field, steps > 0 ? 1 : 0);
    else
        changed = model_.Adjust(row_, field, steps);
    if (changed)
        pending_at_ = lv_tick_get();
    render();
}

void UIPresetEditPage::rowClicked(lv_event_t* event) {
    auto& row = *static_cast<Row*>(lv_event_get_user_data(event));
    auto& self = *row.owner;
    if (row.index < self.model_.Count())
        self.focusRow(row.index);
    else if (row.index == self.model_.Count() && self.model_.Ready())
        self.pickVoice(false);
}

void UIPresetEditPage::tick(lv_timer_t* timer) {
    static_cast<UIPresetEditPage*>(lv_timer_get_user_data(timer))->service();
}

void UIPresetEditPage::onInput(const InputEvent& event) {
    if (event.steps()) {
        adjust(field_, event.steps());
    } else if (event.type == InputType::ButtonPress || event.type == InputType::EncoderClick) {
        focusField(field_ + 1);
    }
}

EncoderBindings UIPresetEditPage::encoderBindings() {
    EncoderBindings bindings;
    const uint8_t group = field_ / 4;
    for (uint8_t i = 0; i < 4; ++i) {
        const uint8_t field = static_cast<uint8_t>(group * 4 + i);
        auto& b = bindings[i];
        b.label = kLabels[field];
        b.owner = this;
        b.parameter = field;
        b.coarse_step = percentField(field) ? 2 : 1;
        b.enabled = alive_ && !gone_ && model_.Present() && !model_.Restructuring() &&
                    (field >= M::kRefFields || row_ < model_.Count());
        if (b.enabled)
            fieldText(field, model_.Value(row_, field), b.value.data(), b.value.size());
        b.onSteps = [](void* owner, uint8_t parameter, int steps) {
            static_cast<UIPresetEditPage*>(owner)->adjust(parameter, steps);
        };
    }
    return bindings;
}

void UIPresetEditPage::renderContext() {
    char context[sizeof(context_)];
    if (model_.Present())
        std::snprintf(context,
                      sizeof(context),
                      "Slot %u / %.23s / %s",
                      slot_ + 1u,
                      model_.Name(),
                      model_.Value(0, M::Type) ? "Drum" : "Melodic");
    else
        std::snprintf(context, sizeof(context), "Slot %u", slot_ + 1u);
    if (std::strcmp(context, context_) != 0) {
        std::snprintf(context_, sizeof(context_), "%s", context);
        UINavigator::instance().refreshContext();
    }
}

void UIPresetEditPage::renderRows() {
    char text[48], low[16], high[16];
    for (uint8_t i = 0; i < kRows; ++i) {
        auto& r = rows_[i];
        if (!r.card)
            continue;
        const bool has = model_.Present() && i < model_.Count();
        const bool add_row = model_.Present() && i == model_.Count() && i < kRows;
        if (has) {
            const auto& ref = model_.Ref(i);
            std::snprintf(text, sizeof(text), "%u", i + 1u);
            labelSet(r.number, text);
            const char* name = voice_names_.Name(ref.voice);
            std::snprintf(text,
                          sizeof(text),
                          "%s  (slot %u)",
                          name && name[0] ? name : (name ? "empty slot" : "..."),
                          ref.voice + 1u);
            labelSet(r.voice, text);
            noteName(ref.key_lo, low, sizeof(low));
            noteName(ref.key_hi, high, sizeof(high));
            std::snprintf(text, sizeof(text), "%s - %s", low, high);
            labelSet(r.keys, text);
            std::snprintf(text, sizeof(text), "v %u-%u", ref.vel_lo, ref.vel_hi);
            labelSet(r.velocity, text);
            std::snprintf(text, sizeof(text), "%d%%", model_.Value(i, M::Volume));
            labelSet(r.volume, text);
            panText(model_.Value(i, M::Pan), low, sizeof(low));
            labelSet(r.pan, low);
            std::snprintf(text,
                          sizeof(text),
                          "%+dst %+dct",
                          model_.Value(i, M::Coarse),
                          model_.Value(i, M::Fine));
            labelSet(r.tune, text);
        } else {
            labelSet(r.number, add_row ? "+" : "");
            labelSet(r.voice, add_row ? "Add a Voice (tap, or Add Voice...)" : "");
            labelSet(r.keys, "");
            labelSet(r.velocity, "");
            labelSet(r.volume, "");
            labelSet(r.pan, "");
            labelSet(r.tune, "");
        }
        const lv_color_t color = has ? UI_COLOR_FG : UI_COLOR_DIMMER;
        lv_obj_set_style_text_color(r.voice, color, 0);
        lv_obj_set_style_text_color(r.number, has ? UI_COLOR_DIM : UI_COLOR_DIMMER, 0);
        cardSetFocus(r.card, has && i == row_);
    }
}

void UIPresetEditPage::renderTiles() {
    char text[32];
    for (uint8_t f = 0; f < kTiles; ++f) {
        auto& tile = tiles_[f];
        if (!tile.card)
            continue;
        const bool live = model_.Present() && (f >= M::kRefFields || row_ < model_.Count());
        int lo, hi;
        M::Range(f, &lo, &hi);
        if (!live) {
            valueTileSetValue(tile, "--", f == M::Type);
            valueTileSetFill(tile, 0);
        } else {
            const int value = model_.Value(row_, f);
            fieldText(f, value, text, sizeof(text));
            valueTileSetValue(tile, text, f == M::Type);
            valueTileSetFill(
                tile, hi > lo ? static_cast<float>(value - lo) / static_cast<float>(hi - lo) : 0.f);
        }
        valueTileSetFocus(tile, f == field_);
    }
}

void UIPresetEditPage::render() {
    if (!root_)
        return;
    renderContext();
    renderRows();
    renderTiles();
    const char* hint;
    if (!alive_)
        hint = "Audio engine disconnected";
    else if (refused_ || gone_)
        hint = message_;
    else if (!model_.Valid())
        hint = "Reading the Preset...";
    else if (!model_.Present())
        hint = "That Preset is gone. Go back.";
    else if (model_.Dirty())
        hint = "Updating the Preset...";
    else if (message_[0])
        hint = message_;
    else if (!model_.Count())
        hint = "No Voices yet. Add Voice... stacks the first one.";
    else
        hint =
            "Encoder edits the focused value; E1-E4 edit its group. Ref > selects a Voice; Edit "
            "Voice opens its Voice editor.";
    labelSet(hint_, hint);
    lv_obj_set_style_text_color(hint_, refused_ ? UI_COLOR_ERR : UI_COLOR_DIMMER, 0);
    strip_.Update(encoderBindings());
}

std::array<Softkey, NUM_SOFTKEYS> UIPresetEditPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool ready = alive_ && !gone_ && model_.Ready();
    const bool has_row = row_ < model_.Count();
    const bool known = has_row && voice_names_.Id(model_.Ref(row_).voice) != 0;
    keys[1] = {
        "< Ref", [this] { focusRow(row_ - 1); }, model_.Count() > 1 && row_ > 0, "First ref"};
    keys[2] = {"Ref >",
               [this] { focusRow(row_ + 1); },
               model_.Count() > 1 && row_ + 1 < model_.Count(),
               "Last ref"};
    keys[3] = {"Add Voice...",
               [this] { pickVoice(false); },
               ready && model_.Count() < kRows,
               model_.Count() >= kRows ? "A Preset holds 8 Voices" : "Waiting for the Preset"};
    keys[4] = {"Remove ref", [this] { removeRef(); }, ready && has_row, "Focus a ref first"};
    keys[5] = {"Edit Voice",
               [this] { editVoice(); },
               ready && known,
               !has_row ? "Focus a ref first" : "Waiting for the Voice",
               false,
               SoftkeyRole::Primary};
    return keys;
}

std::array<Softkey, NUM_SOFTKEYS> UIPresetEditPage::getShiftedSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool ready = alive_ && !gone_ && model_.Present();
    keys[1] = {"< Field", [this] { focusField(field_ - 1); }};
    keys[2] = {"Field >", [this] { focusField(field_ + 1); }};
    keys[3] = {"Value -", [this] { adjust(field_, -1); }, ready, "Waiting for the Preset"};
    keys[4] = {"Value +", [this] { adjust(field_, +1); }, ready, "Waiting for the Preset"};
    keys[5] = {"Change Voice...",
               [this] { pickVoice(true); },
               alive_ && !gone_ && model_.Ready() && row_ < model_.Count(),
               "Focus a ref first"};
    return keys;
}

size_t UIPresetEditPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "editready", alive_ && model_.Ready());
    len = AppendKvInt(out, cap, len, "editslot", slot_ + 1);
    len = AppendKvInt(out, cap, len, "editcount", model_.Present() ? model_.Count() : 0);
    len = AppendKvInt(out, cap, len, "editrow", row_ + 1);
    len = AppendKvInt(out, cap, len, "editfield", field_);
    len = AppendKvInt(out, cap, len, "editdirty", model_.Dirty());
    len = AppendKvInt(out, cap, len, "editerror", refused_);
    len = AppendKvInt(out, cap, len, "edittype", model_.Value(0, M::Type));
    len = AppendKvInt(out, cap, len, "editmaster", model_.Value(0, M::Master));
    len = AppendKvInt(out, cap, len, "edittranspose", model_.Value(0, M::Transpose));
    len = AppendKvInt(out, cap, len, "editsend", model_.Value(0, M::Send));
    len = AppendKvInt(out, cap, len, "editkeylo", model_.Value(row_, M::KeyLo));
    len = AppendKvInt(out, cap, len, "editkeyhi", model_.Value(row_, M::KeyHi));
    return AppendKvInt(out, cap, len, "editvol", model_.Value(row_, M::Volume));
}

// ROW <n> focuses ref n (1-8); FIELD <n> focuses tile n (0-11); ADJUST <field>
// <steps> edits a field; ADD <voice slot 1-128> and REMOVE change the stack.
bool UIPresetEditPage::consoleCommand(const char* args, char* reply, size_t cap) {
    if (!args || !root_)
        return false;
    int a = 0, b = 0;
    char extra;
    if (std::sscanf(args, "ROW %d %c", &a, &extra) == 1 && a >= 1 && a <= kRows) {
        focusRow(a - 1);
    } else if (std::sscanf(args, "FIELD %d %c", &a, &extra) == 1 && a >= 0 && a < kTiles) {
        focusField(a);
    } else if (std::sscanf(args, "ADJUST %d %d %c", &a, &b, &extra) == 2 && a >= 0 && a < kTiles) {
        adjust(static_cast<uint8_t>(a), b);
    } else if (std::sscanf(args, "ADD %d %c", &a, &extra) == 1 && a >= 1 && a <= 128) {
        deferred_voice_ = static_cast<int16_t>(a - 1);
        deferred_replace_ = false;
    } else if (std::strcmp(args, "REMOVE") == 0) {
        removeRef();
    } else
        return false;
    std::snprintf(reply, cap, "ok");
    return true;
}

std::shared_ptr<UIPage> createPresetEditPage(uint8_t slot, uint32_t id) {
    return std::make_shared<UIPresetEditPage>(slot, id);
}

namespace {
// Preset -> Edit: the editor on the cursor Preset (ui/current_cursor.h), rebuilt when the
// cursor moves to another one. EDIT on the Presets list and on the Play tabs sets the
// cursor and opens this tab; with no Preset selected it says so.
class PresetEditTab : public UIPage {
   public:
    const char* name() const override { return "Preset"; }
    void onEnter(lv_obj_t* parent) override {
        lv_obj_clean(parent);
        root_ = lv_obj_create(parent);
        lv_obj_remove_style_all(root_);
        lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
        bind();
    }
    void onExit() override {
        release();
        if (root_) {
            lv_obj_del(root_);
            root_ = nullptr;
        }
        empty_ = nullptr;
    }
    bool canLeave() override { return !inner_ || inner_->canLeave(); }
    void onTrackChanged() override {
        // The cursor follows the Track: if it now names another Preset, edit that one.
        const CursorObject& now = getCurrentPreset();
        if (root_ && !now.sameObject(bound_) && canLeave()) {
            release();
            bind();
            UINavigator::instance().refreshSoftkeys();
            UINavigator::instance().refreshContext();
        } else if (inner_) {
            inner_->onTrackChanged();
        }
    }
    const char* contextLine() const override {
        return inner_ ? inner_->contextLine() : "No Preset selected";
    }
    HeaderStatus headerStatus() const override {
        return inner_ ? inner_->headerStatus() : HeaderStatus{};
    }
    void onInput(const InputEvent& event) override {
        if (inner_)
            inner_->onInput(event);
    }
    EncoderBindings encoderBindings() override {
        return inner_ ? inner_->encoderBindings() : EncoderBindings{};
    }
    void servicePanelControls() override {
        if (inner_)
            inner_->servicePanelControls();
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        return inner_ ? inner_->getSoftkeys() : std::array<Softkey, NUM_SOFTKEYS>{};
    }
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override {
        return inner_ ? inner_->getShiftedSoftkeys() : std::array<Softkey, NUM_SOFTKEYS>{};
    }
    size_t consoleState(char* out, size_t cap, size_t len) override {
        return inner_ ? inner_->consoleState(out, cap, len) : len;
    }
    bool consoleCommand(const char* args, char* reply, size_t cap) override {
        return inner_ && inner_->consoleCommand(args, reply, cap);
    }

   private:
    void bind() {
        bound_ = getCurrentPreset();
        if (bound_.valid()) {
            inner_ = std::make_shared<UIPresetEditPage>(bound_.slot, bound_.id);
            inner_->onEnter(root_);
            return;
        }
        empty_ = lv_label_create(root_);
        lv_obj_set_style_text_font(empty_, UI_FONT_BODY, 0);
        lv_obj_set_style_text_color(empty_, UI_COLOR_DIM, 0);
        lv_obj_set_pos(empty_, UI_PAGE_PAD + 8, UI_PAGE_PAD + 8);
        lv_label_set_text(empty_,
                          "No Preset selected. Pick one on Preset > Presets, or select a Track.");
    }
    void release() {
        if (inner_)
            inner_->onExit();
        inner_.reset();
        if (root_)
            lv_obj_clean(root_);
        empty_ = nullptr;
    }
    std::shared_ptr<UIPresetEditPage> inner_;
    CursorObject bound_;
    lv_obj_t* empty_ = nullptr;
};
}  // namespace

std::shared_ptr<UIPage> createPresetEditTab() {
    return std::make_shared<PresetEditTab>();
}
}  // namespace wavex_ui
