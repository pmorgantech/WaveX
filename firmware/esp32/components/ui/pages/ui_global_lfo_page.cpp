#include "ui/ui_global_lfo_page.h"

#include <esp_random.h>

#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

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
// Field numbering (0..3) is unchanged from before this relayout: WAVE, RATE,
// SYNC, RESTART. encoderBindings(), adjust() and the ADJUST console verb all
// key off these same indices, so the HIL suite's field numbers still apply.
constexpr const char* titles[] = {"WAVE", "RATE", "SYNC TO TEMPO", "RESTART"};
constexpr const char* waves[] = {"Sine", "Triangle", "Saw", "Square", "S&H"};
constexpr const char* restarts[] = {"Free", "Transport", "Any note"};
constexpr int kLabelToControl = 34;
constexpr uint16_t kShapePoints = 64;
constexpr int16_t kShapeAmplitude = 1000;
constexpr float kPi = 3.14159265358979323846f;

// A local, deterministic one-cycle preview of the selected wave shape - a
// shape preview, not live phase data from the backend (there is no protocol
// field for the running phase). S&H uses a fixed pseudo-random hold pattern,
// not a live random source, so repeated renders are stable.
void computeShape(uint8_t wave, int32_t* out) {
    constexpr float kHold[8] = {.3f, -.7f, .9f, -.2f, .5f, -.9f, .1f, -.4f};
    for (uint16_t i = 0; i < kShapePoints; ++i) {
        const float phase = static_cast<float>(i) / static_cast<float>(kShapePoints);
        float v;
        switch (wave) {
            case 0:  // Sine
                v = std::sin(2.f * kPi * phase);
                break;
            case 1:  // Triangle
                v = phase < .25f   ? 4.f * phase
                    : phase < .75f ? 2.f - 4.f * phase
                                   : 4.f * phase - 4.f;
                break;
            case 2:  // Saw
                v = 2.f * phase - 1.f;
                break;
            case 3:  // Square
                v = phase < .5f ? 1.f : -1.f;
                break;
            default:  // Sample & hold
                v = kHold[(i * 8) / kShapePoints];
                break;
        }
        out[i] = static_cast<int32_t>(v * static_cast<float>(kShapeAmplitude));
    }
}
}  // namespace
void UIGlobalLfoPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // 1.5fr / 1fr two-column layout: WAVE, SYNC+RESTART, RATE stacked left;
    // SHAPE fills the right column.
    const int availW = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE;
    const int leftW = availW * 3 / 5;
    const int rightW = availW - leftW;
    const int rightX = UI_PAGE_PAD + leftW + UI_GUTTER_WIDE;
    const int availH = UI_CONTENT_HEIGHT - 2 * UI_PAGE_PAD - 2 * UI_GUTTER_WIDE;
    const int waveH = 160, syncRestartH = 160;
    const int rateH = availH - waveH - syncRestartH;

    int y = UI_PAGE_PAD;
    card_wave_ = cardCreate(root_, UI_PAGE_PAD, y, leftW, waveH);
    capsLabelCreate(card_wave_, "WAVE", UI_PADDING_LARGE, UI_PADDING_LARGE);
    badge_wave_ = badgeCreate(card_wave_, "E1", UI_PADDING_LARGE, UI_PADDING_LARGE);
    seg_wave_ = segmentedCreate(card_wave_,
                                UI_PADDING_LARGE,
                                UI_PADDING_LARGE + kLabelToControl,
                                leftW - 2 * UI_PADDING_LARGE,
                                waveH - UI_PADDING_LARGE - (UI_PADDING_LARGE + kLabelToControl),
                                waves,
                                5);
    segmentedSetOnSelect(seg_wave_,
                         [this](int idx) { adjust(0, idx - static_cast<int>(desired_.wave)); });
    y += waveH + UI_GUTTER_WIDE;

    // 40/60 split, not even halves: RESTART's three labels ("Free",
    // "Transport", "Any note") need more room than SYNC TO TEMPO's toggle -
    // an even split let "Transport" and "Any note" collide (HV panel
    // capture).
    const int rowW = leftW - UI_GUTTER_WIDE;
    const int syncW = rowW * 2 / 5;
    const int restartW = rowW - syncW;
    card_sync_ = cardCreate(root_, UI_PAGE_PAD, y, syncW, syncRestartH);
    capsLabelCreate(card_sync_, "SYNC TO TEMPO", UI_PADDING_LARGE, UI_PADDING_LARGE);
    badge_sync_ = badgeCreate(card_sync_, "E3", UI_PADDING_LARGE, UI_PADDING_LARGE);
    toggle_sync_ =
        toggleCreate(card_sync_, UI_PADDING_LARGE, UI_PADDING_LARGE + kLabelToControl + 10);
    sync_readout_ = lv_label_create(card_sync_);
    lv_obj_set_style_text_font(sync_readout_, UI_FONT_MONO_LARGE, 0);
    lv_obj_set_style_text_color(sync_readout_, UI_COLOR_FG, 0);
    lv_label_set_text(sync_readout_, "");
    lv_obj_align_to(sync_readout_, toggle_sync_.sw, LV_ALIGN_OUT_RIGHT_MID, UI_PADDING_MEDIUM, 0);
    // A toggle press reuses adjust()'s existing field-2 math: turning on
    // steps sync_div from Off (0) to the first division, turning off steps
    // it back down to exactly 0 - the same clamp adjust() already applies to
    // encoder turns and the ADJUST console verb.
    toggleSetOnChange(toggle_sync_, [this](bool on) {
        adjust(2, on ? 1 : -static_cast<int>(desired_.sync_div));
    });

    card_restart_ =
        cardCreate(root_, UI_PAGE_PAD + syncW + UI_GUTTER_WIDE, y, restartW, syncRestartH);
    capsLabelCreate(card_restart_, "RESTART", UI_PADDING_LARGE, UI_PADDING_LARGE);
    badge_restart_ = badgeCreate(card_restart_, "E4", UI_PADDING_LARGE, UI_PADDING_LARGE);
    seg_restart_ =
        segmentedCreate(card_restart_,
                        UI_PADDING_LARGE,
                        UI_PADDING_LARGE + kLabelToControl,
                        restartW - 2 * UI_PADDING_LARGE,
                        syncRestartH - UI_PADDING_LARGE - (UI_PADDING_LARGE + kLabelToControl),
                        restarts,
                        3);
    segmentedSetOnSelect(seg_restart_,
                         [this](int idx) { adjust(3, idx - static_cast<int>(desired_.restart)); });
    y += syncRestartH + UI_GUTTER_WIDE;

    // RATE: unit is folded into the value text (see report) so the tile can
    // be built once and keep bounded-repaint dedupe through labelSet-style
    // compares in render().
    rate_tile_ = valueTileCreate(root_, UI_PAGE_PAD, y, leftW, rateH, "RATE", nullptr);
    valueTileSetBadge(rate_tile_, "E2");
    valueTileSetOnAdjust(rate_tile_, [this](int delta) { adjust(1, delta); });

    lv_obj_t* shapeCard = cardCreate(root_, rightX, UI_PAGE_PAD, rightW, availH);
    capsLabelCreate(shapeCard, "SHAPE", UI_PADDING_LARGE, UI_PADDING_LARGE);
    chart_ = lv_chart_create(shapeCard);
    lv_obj_set_pos(chart_, UI_PADDING_LARGE, UI_PADDING_LARGE + kLabelToControl);
    lv_obj_set_size(chart_, rightW - 2 * UI_PADDING_LARGE, 220);
    lv_obj_set_style_bg_color(chart_, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_bg_opa(chart_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chart_, 0, 0);
    lv_obj_set_style_radius(chart_, UI_RADIUS_CARD, 0);
    lv_obj_set_style_line_color(chart_, UI_COLOR_ACCENT, LV_PART_ITEMS);
    lv_obj_set_style_line_width(chart_, 2, LV_PART_ITEMS);
    lv_obj_set_style_size(chart_, 0, 0, LV_PART_INDICATOR);  // no point markers
    lv_chart_set_type(chart_, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart_, kShapePoints);
    lv_chart_set_div_line_count(chart_, 0, 0);
    lv_chart_set_axis_range(chart_, LV_CHART_AXIS_PRIMARY_Y, -kShapeAmplitude, kShapeAmplitude);
    lv_obj_remove_flag(chart_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(chart_, LV_OBJ_FLAG_SCROLLABLE);
    shape_series_ = lv_chart_add_series(chart_, UI_COLOR_ACCENT, LV_CHART_AXIS_PRIMARY_Y);

    // One label, not two fixed-y ones: the first sentence can wrap to two
    // lines at this card width, and a second label positioned under it at a
    // fixed y then overprints it (HV panel capture). A blank line between
    // the two sentences keeps them visually separate however either wraps.
    const int lineY = UI_PADDING_LARGE + kLabelToControl + 220 + UI_GUTTER;
    lv_obj_t* lines = lv_label_create(shapeCard);
    lv_obj_set_style_text_font(lines, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(lines, UI_COLOR_DIM, 0);
    lv_obj_set_pos(lines, UI_PADDING_LARGE, lineY);
    lv_obj_set_width(lines, rightW - 2 * UI_PADDING_LARGE);
    lv_label_set_long_mode(lines, LV_LABEL_LONG_WRAP);
    lv_label_set_text(lines,
                      "One global LFO shared by all Tracks. Route Global LFO in the modulation "
                      "matrix.\n\nSaved with Project. Instrument Apply/Revert and "
                      "Save do not change them.");

    hint_ = hintCreate(root_);

    valid_ = false;
    pending_ = expected_ = 0;
    read_at_ = 0;
    drawn_ready_ = false;
    drawn_wave_ = 0xFF;
    timer_ = lv_timer_create(
        [](lv_timer_t* timer) {
            static_cast<UIGlobalLfoPage*>(lv_timer_get_user_data(timer))->service();
        },
        67,
        this);
    service();
}
void UIGlobalLfoPage::onExit() {
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    if (root_)
        lv_obj_delete(root_);
    root_ = hint_ = sync_readout_ = chart_ = nullptr;
    card_wave_ = card_sync_ = card_restart_ = nullptr;
    badge_wave_ = badge_sync_ = badge_restart_ = nullptr;
    seg_wave_ = Segmented{};
    seg_restart_ = Segmented{};
    toggle_sync_ = Toggle{};
    rate_tile_ = ValueTile{};
    shape_series_ = nullptr;
    drawn_wave_ = 0xFF;
}
bool UIGlobalLfoPage::ready() const {
    return alive_ && valid_ && !pending_ && lv_tick_get() - received_at_ < 1500;
}
void UIGlobalLfoPage::read() {
    GlobalLfoOpMessage m;
    m.request_id = nextId();
    if (inter_mcu_send_global_lfo(m) == ESP_OK)
        expected_ = m.request_id;
    read_at_ = lv_tick_get();
}
void UIGlobalLfoPage::send(uint8_t op) {
    if (!ready())
        return;
    GlobalLfoOpMessage m;
    m.request_id = nextId();
    m.revision = state_.revision;
    m.op = op;
    m.value = desired_;
    if (inter_mcu_send_global_lfo(m) == ESP_OK) {
        pending_ = expected_ = m.request_id;
        sent_at_ = read_at_ = lv_tick_get();
    }
    drawn_ready_ = ready();
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIGlobalLfoPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != alive_) {
        alive_ = alive;
        valid_ = false;
        pending_ = 0;
        if (alive_)
            read();
    }
    GlobalLfoSyncMessage m;
    if (alive_ && inter_mcu_get_global_lfo(&m) && m.request_id == expected_ && m.revision &&
        m.error <= 2 && IsValidGlobalLfoSettings(m.value)) {
        state_ = m;
        valid_ = true;
        received_at_ = lv_tick_get();
        if (!pending_ || m.completed_request_id == pending_) {
            pending_ = 0;
            desired_ = m.value;
        }
    }
    if (pending_ && lv_tick_get() - sent_at_ >= 5000) {
        pending_ = 0;
        valid_ = false;
        read();
    }
    if (alive_ && lv_tick_get() - read_at_ >= 300)
        read();
    render();
    if (drawn_ready_ != ready()) {
        drawn_ready_ = ready();
        UINavigator::instance().refreshSoftkeys();
    }
}
void UIGlobalLfoPage::renderShape() {
    if (!chart_ || desired_.wave == drawn_wave_)
        return;
    drawn_wave_ = desired_.wave;
    int32_t points[kShapePoints];
    computeShape(drawn_wave_, points);
    lv_chart_set_series_values(chart_, shape_series_, points, kShapePoints);
}
void UIGlobalLfoPage::render() {
    const bool r = ready();
    cardSetFocus(card_wave_, r);
    badgeSetActive(badge_wave_, r);
    cardSetFocus(card_sync_, r);
    badgeSetActive(badge_sync_, r);
    cardSetFocus(card_restart_, r);
    badgeSetActive(badge_restart_, r);
    valueTileSetFocus(rate_tile_, r);
    segmentedSetEnabled(seg_wave_, r);
    toggleSetEnabled(toggle_sync_, r);
    segmentedSetEnabled(seg_restart_, r);

    char value_text[24];
    if (valid_) {
        segmentedSetChecked(seg_wave_, desired_.wave);
        const bool synced = desired_.sync_div != 0;
        toggleSet(toggle_sync_, synced);
        labelSet(sync_readout_, synced ? "On" : "Off");
        segmentedSetChecked(seg_restart_, desired_.restart);

        float fraction;
        if (synced) {
            std::snprintf(value_text,
                          sizeof(value_text),
                          "%s note",
                          WaveX::LfoControl::DivisionLabel(desired_.sync_div));
            fraction = static_cast<float>(desired_.sync_div) /
                       static_cast<float>(WaveX::LfoControl::kDivisionCount - 1);
        } else {
            std::snprintf(value_text, sizeof(value_text), "%.2f Hz", double(desired_.rate_hz));
            fraction = (desired_.rate_hz - WaveX::LfoControl::kMinRateHz) /
                       (WaveX::LfoControl::kMaxRateHz - WaveX::LfoControl::kMinRateHz);
        }
        valueTileSetValue(rate_tile_, value_text);
        valueTileSetFill(rate_tile_, fraction);
        renderShape();
    } else {
        segmentedSetChecked(seg_wave_, -1);
        toggleSet(toggle_sync_, false);
        labelSet(sync_readout_, "--");
        segmentedSetChecked(seg_restart_, -1);
        valueTileSetValue(rate_tile_, "...");
        valueTileSetFill(rate_tile_, 0.f);
    }

    const char* message = !alive_             ? "Disconnected"
                          : !valid_           ? "Reading global LFO..."
                          : pending_          ? "Updating..."
                          : state_.error == 2 ? "Project busy; retry after it finishes"
                          : state_.error      ? "Settings changed; current values restored"
                                              : "";
    labelSet(hint_, message);
}
void UIGlobalLfoPage::adjust(uint8_t field, int delta) {
    if (!ready() || !delta)
        return;
    switch (field) {
        case 0:
            desired_.wave = static_cast<uint8_t>(std::clamp(int(desired_.wave) + delta, 0, 4));
            break;
        case 1:
            desired_.rate_hz =
                std::clamp(desired_.rate_hz + static_cast<float>(delta) * .01f, .01f, 100.f);
            break;
        case 2:
            desired_.sync_div = static_cast<uint8_t>(std::clamp(
                int(desired_.sync_div) + delta, 0, int(WaveX::LfoControl::kDivisionCount) - 1));
            break;
        case 3:
            desired_.restart =
                static_cast<uint8_t>(std::clamp(int(desired_.restart) + delta, 0, 2));
            break;
        default:
            return;
    }
    send(GLOBAL_LFO_SET);
}
EncoderBindings UIGlobalLfoPage::encoderBindings() {
    EncoderBindings result{};
    for (uint8_t i = 0; i < 4; ++i) {
        auto& b = result[i];
        b.label = titles[i];
        b.owner = const_cast<UIGlobalLfoPage*>(this);
        b.parameter = i;
        b.enabled = ready();
        b.coarse_step = i == 1 ? 10 : 1;
        b.onSteps = [](void* self, uint8_t field, int delta) {
            static_cast<UIGlobalLfoPage*>(self)->adjust(field, delta);
        };
    }
    return result;
}
std::array<Softkey, NUM_SOFTKEYS> UIGlobalLfoPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    keys[0] = {"Back", [] { UINavigator::instance().pop(); }};
    keys[5] = {"Reset phase",
               [this] { send(GLOBAL_LFO_RESET); },
               ready(),
               "Waiting for current settings",
               false,
               SoftkeyRole::Primary};
    return keys;
}
size_t UIGlobalLfoPage::consoleState(char* out, size_t cap, size_t len) {
    len = WaveX::Debug::AppendKvInt(out, cap, len, "globalready", ready());
    len = WaveX::Debug::AppendKvInt(out, cap, len, "globalwave", state_.value.wave);
    len = WaveX::Debug::AppendKvInt(
        out, cap, len, "globalrate", int(state_.value.rate_hz * 100 + .5f));
    len = WaveX::Debug::AppendKvInt(out, cap, len, "globalsync", state_.value.sync_div);
    return WaveX::Debug::AppendKvInt(out, cap, len, "globalrestart", state_.value.restart);
}
bool UIGlobalLfoPage::consoleCommand(const char* args, char* reply, size_t cap) {
    unsigned field;
    int delta;
    char extra;
    if (!args || std::sscanf(args, "ADJUST %u %d %c", &field, &delta, &extra) != 2 || field > 3 ||
        !ready())
        return false;
    adjust(static_cast<uint8_t>(field), delta);
    std::snprintf(reply, cap, "ok");
    return true;
}
std::shared_ptr<UIPage> createGlobalLfoPage() {
    return std::make_shared<UIGlobalLfoPage>();
}
}  // namespace wavex_ui
