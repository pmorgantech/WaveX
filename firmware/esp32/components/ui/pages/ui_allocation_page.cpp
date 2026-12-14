#include "ui/ui_allocation_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wavex_ui {
using namespace WaveX::Protocol;
namespace A = WaveX::Allocation;
namespace {
uint32_t nextId() {
    static uint32_t id = esp_random();
    if (++id == 0)
        ++id;
    return id;
}
// Card order/field numbering (0..3) matches the mock's 2x2 reading order and
// the pre-existing adjust()/onInput()/consoleCommand() field indices.
constexpr const char* kCardNames[] = {"SETTINGS FROM", "PLAY MODE", "NOTE LIMIT", "STEAL FROM"};
constexpr const char* kBadgeNames[] = {"E1", "E2", "E3", "E4"};
constexpr const char* kSettingsLabels[] = {"Voice", "Track override"};
constexpr const char* kModeLabels[] = {"Poly", "Mono"};
constexpr const char* kStealLabels[] = {"Own only", "Own first", "Any"};
// Layout: kLabelToControl mirrors ValueTile's own label->value offset (34px)
// so the well starts at the same visual rhythm as the rest of the v2 chrome.
constexpr int kLabelToControl = 34;
// The mock's option buttons are 76px tall; UI_CONTROL_HEIGHT (56) undershoots
// the ">= 64px where the mock has them" touch-target rule, so this page uses
// a taller local control height instead (see report: shared-file follow-up).
constexpr int kControlHeight = UI_CONTROL_HEIGHT_LARGE;
}  // namespace
// Sound scope addresses the cursor Voice; Track scope the current Track.
void UIAllocationPage::resetModel() {
    voice_ = scope_ == ALLOC_SOUND ? getCurrentVoice() : CursorObject{};
    model_.Reset(scope_, getCurrentTrack(), voice_.slot, voice_.id);
}
bool UIAllocationPage::noVoice() const {
    return scope_ == ALLOC_SOUND && !voice_.valid();
}
void UIAllocationPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // Four cards filling the content area in a 2x2 grid, with UI_HINT_HEIGHT
    // reserved at the bottom for the connection/reading/error hint line.
    const int gridH = UI_CONTENT_HEIGHT - UI_HINT_HEIGHT;
    const int cardW = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE) / 2;
    const int cardH = (gridH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE) / 2;
    const int controlW = cardW - 2 * UI_PADDING_LARGE;
    const int descY = UI_PADDING_LARGE + kLabelToControl + kControlHeight + UI_GUTTER;

    for (uint8_t i = 0; i < 4; ++i) {
        const int col = i % 2, row = i / 2;
        const int x = UI_PAGE_PAD + col * (cardW + UI_GUTTER_WIDE);
        const int y = UI_PAGE_PAD + row * (cardH + UI_GUTTER_WIDE);
        card_[i] = cardCreate(root_, x, y, cardW, cardH);
        capsLabelCreate(card_[i], kCardNames[i], UI_PADDING_LARGE, UI_PADDING_LARGE);
        badge_[i] = badgeCreate(card_[i], kBadgeNames[i], UI_PADDING_LARGE, UI_PADDING_LARGE);
        desc_[i] = lv_label_create(card_[i]);
        lv_obj_set_style_text_font(desc_[i], UI_FONT_SMALL, 0);
        lv_obj_set_style_text_color(desc_[i], UI_COLOR_DIM, 0);
        lv_obj_set_pos(desc_[i], UI_PADDING_LARGE, descY);
        lv_obj_set_width(desc_[i], cardW - 2 * UI_PADDING_LARGE);
        lv_label_set_long_mode(desc_[i], LV_LABEL_LONG_WRAP);
        lv_label_set_text(desc_[i], "");
    }

    seg_settings_ = segmentedCreate(card_[0],
                                    UI_PADDING_LARGE,
                                    UI_PADDING_LARGE + kLabelToControl,
                                    controlW,
                                    kControlHeight,
                                    kSettingsLabels,
                                    2);
    seg_mode_ = segmentedCreate(card_[1],
                                UI_PADDING_LARGE,
                                UI_PADDING_LARGE + kLabelToControl,
                                controlW,
                                kControlHeight,
                                kModeLabels,
                                2);
    // Note limit is 0..8 (Auto, 1..8 - nine values), too many for a
    // segmented well (kSegmentMax = 6), so it uses the Cycle control instead,
    // per ui_controls.h's own "six to sixteen values" guidance.
    cycle_limit_ = cycleCreate(card_[2],
                               UI_PADDING_LARGE,
                               UI_PADDING_LARGE + kLabelToControl,
                               controlW,
                               kControlHeight,
                               9);
    seg_steal_ = segmentedCreate(card_[3],
                                 UI_PADDING_LARGE,
                                 UI_PADDING_LARGE + kLabelToControl,
                                 controlW,
                                 kControlHeight,
                                 kStealLabels,
                                 3);

    // A press reuses the existing adjust()/send(ALLOC_SET) path: compute the
    // delta from the pressed option to the current confirmed value. adjust()
    // itself guards on readiness/scope, so these lambdas stay thin.
    segmentedSetOnSelect(seg_settings_, [this](int idx) { adjust(0, idx == 0 ? -1 : 1); });
    segmentedSetOnSelect(
        seg_mode_, [this](int idx) { adjust(1, idx - static_cast<int>(model_.Effective().mode)); });
    cycleSetOnAdvance(cycle_limit_, [this] { adjust(2, 1); });
    segmentedSetOnSelect(seg_steal_, [this](int idx) {
        adjust(3, idx - static_cast<int>(model_.Effective().steal));
    });

    hint_ = hintCreate(root_);

    timer_ = lv_timer_create(tick, 100, this);
    onTrackChanged();
}
void UIAllocationPage::onExit() {
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    if (root_)
        lv_obj_delete(root_);
    root_ = hint_ = nullptr;
    for (auto& c: card_)
        c = nullptr;
    for (auto& b: badge_)
        b = nullptr;
    for (auto& d: desc_)
        d = nullptr;
    seg_settings_ = Segmented{};
    seg_mode_ = Segmented{};
    seg_steal_ = Segmented{};
    cycle_limit_ = Cycle{};
    resetModel();
}
void UIAllocationPage::onTrackChanged() {
    resetModel();
    off_track_ = false;
    pending_at_ = 0;
    timed_out_ = false;
    keys_ = UINT32_MAX;
    header_state_ = 0xFF;
    alive_ = inter_mcu_backend_link_alive();
    read();
    render();
}
void UIAllocationPage::read() {
    if (!alive_ || noVoice())
        return;
    AllocationOpMessage request;
    request.request_id = nextId();
    request.track = scope_ == ALLOC_SOUND ? 0 : getCurrentTrack();
    request.voice = voice_.slot == kCursorNoSlot ? 0 : voice_.slot;
    request.voice_id = voice_.id;
    request.scope = scope_;
    if (inter_mcu_send_allocation(request) == ESP_OK)
        model_.Expect(request.request_id);
    read_at_ = lv_tick_get();
}
void UIAllocationPage::service() {
    if (scope_ == ALLOC_SOUND && !getCurrentVoice().sameObject(voice_))
        onTrackChanged();  // the cursor moved: address the new Voice
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != alive_) {
        alive_ = alive;
        resetModel();
        pending_at_ = 0;
        if (alive)
            read();
    }
    AllocationSyncMessage state;
    if (alive_ && inter_mcu_get_allocation(&state))
        model_.Accept(state);
    const auto now = lv_tick_get();
    if (!model_.Pending())
        pending_at_ = 0;
    if (model_.Pending() && static_cast<uint32_t>(now - pending_at_) > 5000) {
        resetModel();
        pending_at_ = 0;
        timed_out_ = true;
        read();
    }
    if (alive_ && static_cast<uint32_t>(now - read_at_) >= 300)
        read();
    render();
}
bool UIAllocationPage::send(uint8_t op, A::Policy policy, bool inherit) {
    AllocationOpMessage request;
    if (!alive_ || !model_.Begin(nextId(), op, policy, inherit, request))
        return false;
    if (inter_mcu_send_allocation(request) != ESP_OK) {
        model_.SendFailed();
        timed_out_ = true;
        render();
        return false;
    }
    pending_at_ = lv_tick_get();
    timed_out_ = false;
    render();
    return true;
}
void UIAllocationPage::adjust(uint8_t field, int delta) {
    if (!delta || !alive_ || !model_.Ready())
        return;
    auto policy = model_.Effective();
    bool inherit = scope_ == ALLOC_TRACK && model_.State().inherited;
    if (field == 0) {
        if (scope_ != ALLOC_TRACK)
            return;
        inherit = delta < 0;
        if (inherit == static_cast<bool>(model_.State().inherited))
            return;
    } else {
        inherit = false;
        if (field == 1)
            policy.mode =
                static_cast<A::PlayMode>(std::clamp(static_cast<int>(policy.mode) + delta, 0, 1));
        else if (field == 2)
            policy.limit =
                static_cast<uint8_t>(std::clamp(static_cast<int>(policy.limit) + delta, 0, 8));
        else if (field == 3)
            policy.steal =
                static_cast<A::StealFrom>(std::clamp(static_cast<int>(policy.steal) + delta, 0, 2));
        else
            return;
    }
    send(ALLOC_SET, policy, inherit);
}
namespace {
// Shared by headerStatus() (const) and render(): 0 nothing (disconnected or
// still reading), 1 APPLYING, 2 EDITED, 3 APPLIED.
uint8_t headerCode(bool alive, bool haveData, bool pending, bool dirty) {
    if (!alive || !haveData)
        return 0;
    if (pending)
        return 1;
    if (dirty)
        return 2;
    return 3;
}
}  // namespace
HeaderStatus UIAllocationPage::headerStatus() const {
    const auto& s = model_.State();
    const bool haveData = model_.Valid() && s.valid;
    switch (headerCode(alive_, haveData, model_.Pending(), s.dirty)) {
        case 1:
            return {"APPLYING", HeaderTone::Accent};
        case 2:
            return {"EDITED", HeaderTone::Warn};
        case 3:
            return {"APPLIED", HeaderTone::Ok};
        default:
            return {};
    }
}
void UIAllocationPage::render() {
    if (!root_)
        return;
    const auto& s = model_.State();
    const auto p = model_.Effective();
    const bool ready = alive_ && model_.Ready();
    const bool haveData = model_.Valid() && s.valid;
    const bool trackScope = scope_ == ALLOC_TRACK;

    for (uint8_t i = 0; i < 4; ++i) {
        const bool focused = i == focus_ && ready;
        cardSetFocus(card_[i], focused);
        badgeSetActive(badge_[i], focused);
    }
    segmentedSetEnabled(seg_settings_, ready && trackScope);
    segmentedSetEnabled(seg_mode_, ready);
    cycleSetEnabled(cycle_limit_, ready);
    segmentedSetEnabled(seg_steal_, ready);

    char limitText[16];
    std::snprintf(limitText, sizeof(limitText), "%u", p.limit);
    if (haveData) {
        const int settingsIdx = (!trackScope || s.inherited) ? 0 : 1;
        segmentedSetChecked(seg_settings_, settingsIdx);
        segmentedSetChecked(seg_mode_, p.mode == A::PlayMode::Mono ? 1 : 0);
        cycleSet(cycle_limit_, p.limit, p.limit ? limitText : "Auto");
        segmentedSetChecked(seg_steal_, static_cast<int>(p.steal));
    } else {
        segmentedSetChecked(seg_settings_, -1);
        segmentedSetChecked(seg_mode_, -1);
        cycleSet(cycle_limit_, 0, "--");
        segmentedSetChecked(seg_steal_, -1);
    }

    labelSet(desc_[0],
             trackScope
                 ? "Track override is saved with the Project. Voice uses the sound's own settings."
                 : "Only Track Polyphony has a Settings From override.");
    labelSet(desc_[1], "Mono: releasing a key retriggers the previous held key.");
    labelSet(desc_[2], "Includes release tails. Changes affect new notes.");
    labelSet(desc_[3], "Which note is replaced when the limit is reached.");

    const uint32_t state =
        static_cast<uint32_t>(alive_) | (static_cast<uint32_t>(model_.Ready()) << 1) |
        (static_cast<uint32_t>(model_.Pending()) << 2) | (static_cast<uint32_t>(s.dirty) << 3) |
        (static_cast<uint32_t>(focus_) << 8);
    if (state != keys_) {
        keys_ = state;
        UINavigator::instance().refreshSoftkeys();
    }

    off_track_ = scope_ == ALLOC_SOUND && !noVoice() && !currentVoiceOnTrack(getCurrentTrack());
    char offTrack[64];
    std::snprintf(offTrack,
                  sizeof(offTrack),
                  "Not on Track %u - notes play Track %u's Preset",
                  trackDisplayNumber(getCurrentTrack()),
                  trackDisplayNumber(getCurrentTrack()));
    const char* message = !alive_            ? ""
                          : noVoice()        ? "No Voice selected"
                          : !model_.Valid()  ? "Reading polyphony..."
                          : !s.valid         ? "Load a Voice first."
                          : s.busy           ? "Voice loader busy."
                          : model_.Pending() ? "Applying..."
                          : timed_out_       ? "Edit not confirmed. Showing audio engine settings."
                          : s.error          ? "Edit rejected. Try again."
                          : off_track_       ? offTrack
                                             : "";
    labelSet(hint_, message);

    const uint8_t hc = headerCode(alive_, haveData, model_.Pending(), s.dirty);
    if (hc != header_state_) {
        header_state_ = hc;
        UINavigator::instance().refreshContext();
    }
}
std::array<Softkey, NUM_SOFTKEYS> UIAllocationPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    const bool ready = alive_ && model_.Ready();
    const bool dirty = model_.State().dirty;
    keys[5] = {
        "Apply",
        [this] { send(ALLOC_APPLY, model_.Effective(), scope_ && model_.State().inherited); },
        ready && dirty,
        "No edits",
        false,
        dirty ? SoftkeyRole::Primary : SoftkeyRole::Normal};
    keys[4] = {
        "Revert",
        [this] { send(ALLOC_REVERT, model_.Effective(), scope_ && model_.State().inherited); },
        ready && dirty,
        "No edits",
        false,
        SoftkeyRole::Destructive};
    return keys;
}
void UIAllocationPage::onInput(const InputEvent& e) {
    // NAV_A chooses the field, NAV_B changes it, a push of either moves on to the next.
    if (e.type == InputType::EncoderRight || e.type == InputType::EncoderLeft) {
        const int lo = scope_ ? 0 : 1;
        const int next = static_cast<int>(focus_) + (e.steps() > 0 ? 1 : -1);
        focus_ = static_cast<uint8_t>(next < lo ? lo : (next > 3 ? 3 : next));
        render();
    } else if (e.isNavBTurn()) {
        adjust(focus_, e.steps());
    } else if (e.isPush()) {
        focus_ = static_cast<uint8_t>((focus_ + 1) % 4);
        if (!scope_ && !focus_)
            focus_ = 1;
        render();
    }
}
size_t UIAllocationPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    const auto p = model_.Effective();
    const auto& s = model_.State();
    len = AppendKvInt(out, cap, len, "allocready", alive_ && model_.Ready());
    len = AppendKvInt(out, cap, len, "allocscope", scope_);
    len = AppendKvInt(out, cap, len, "allocmode", static_cast<uint8_t>(p.mode));
    len = AppendKvInt(out, cap, len, "alloclimit", p.limit);
    len = AppendKvInt(out, cap, len, "allocsteal", static_cast<uint8_t>(p.steal));
    len = AppendKvInt(out, cap, len, "allocinherit", s.inherited);
    len = AppendKvInt(out, cap, len, "allocdirty", s.dirty);
    len = AppendKvInt(out, cap, len, "allocrevision", s.revision);
    return AppendKvInt(out, cap, len, "allocfocus", focus_);
}
bool UIAllocationPage::consoleCommand(const char* args, char* reply, size_t cap) {
    char name[16], extra;
    int value;
    if (!args || std::sscanf(args, "%15s %d %c", name, &value, &extra) != 2 || !model_.Ready())
        return false;
    auto p = model_.Effective();
    bool inherit = scope_ && model_.State().inherited;
    if (!std::strcmp(name, "MODE") && value >= 0 && value <= 1) {
        p.mode = static_cast<A::PlayMode>(value);
        inherit = false;
    } else if (!std::strcmp(name, "LIMIT") && value >= 0 && value <= 8) {
        p.limit = static_cast<uint8_t>(value);
        inherit = false;
    } else if (!std::strcmp(name, "STEAL") && value >= 0 && value <= 2) {
        p.steal = static_cast<A::StealFrom>(value);
        inherit = false;
    } else if (!std::strcmp(name, "INHERIT") && scope_ && value >= 0 && value <= 1)
        inherit = value;
    else
        return false;
    if (!send(ALLOC_SET, p, inherit))
        return false;
    std::snprintf(reply, cap, "ok");
    return true;
}
void UIAllocationPage::tick(lv_timer_t* timer) {
    static_cast<UIAllocationPage*>(lv_timer_get_user_data(timer))->service();
}
std::shared_ptr<UIPage> createAllocationPage(uint8_t scope) {
    return std::make_shared<UIAllocationPage>(scope);
}
}  // namespace wavex_ui
