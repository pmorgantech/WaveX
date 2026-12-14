#include "ui/ui_playback_picker_page.h"

#include "config/hardware_config.h"
#include "debug/console_command.h"
#include "ui/ui_navigator.h"
#include "ui_pick_list.h"
#include "ui_theme.h"

#include "audio/sample_playback.hpp"
#include <array>
#include <cstdio>
#include <cstring>
namespace wavex_ui {
namespace {
namespace Playback = WaveX::Audio::Playback;
struct Mode {
    const char* group;  // non-null on a section's first row
    const char* label;
    const char* detail;
};
// Row index == the persisted playback value.
constexpr Mode kModes[] = {
    {"SMOOTH", "Interpolated", "Smooth interpolation between samples."},
    {"HELD", "Held", "Holds each sample for its period, without the vintage clock."},
    {"ENSONIQ MIRAGE",
     "Mirage DOC32",
     "The Mirage's DOC 5503 scan clock: pitch by stepped frequency words."},
    {"E-MU EMULATOR II",
     "EII",
     "10 MHz over an integer divisor, stepped pitch, S3528 filter at the recorded rate."},
    {"KORG DSS-1",
     "12-bit",
     "32 MHz over an integer divisor, no reconstruction filter; DAC truncated to 12 bits."},
    {nullptr,
     "10-bit",
     "32 MHz over an integer divisor, no reconstruction filter; DAC truncated to 10 bits."},
    {nullptr,
     "8-bit",
     "32 MHz over an integer divisor, no reconstruction filter; DAC truncated to 8 bits."},
    {nullptr,
     "7-bit",
     "32 MHz over an integer divisor, no reconstruction filter; DAC truncated to 7 bits."},
    {nullptr,
     "6-bit",
     "32 MHz over an integer divisor, no reconstruction filter; DAC truncated to 6 bits."},
};
constexpr int kModeCount = sizeof(kModes) / sizeof(kModes[0]);
static_assert(kModeCount == Playback::Last + 1, "one row per playback value");

class PlaybackPickerPage final : public UIPage {
   public:
    PlaybackPickerPage(uint8_t current, std::function<bool(uint8_t)> use)
        : current_(current < kModeCount ? current : 0), use_(std::move(use)) {}
    const char* name() const override { return "Playback"; }
    void onEnter(lv_obj_t* parent) override {
        constexpr int32_t kListW = 520, kHintH = 34;
        constexpr int32_t kBodyH = UI_CONTENT_HEIGHT - 2 * UI_PAGE_PAD - kHintH;
        busy_ = false;
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
        pick_.create(
            root_,
            UI_PAGE_PAD,
            UI_PAGE_PAD,
            kListW,
            kBodyH,
            kModeCount,
            [](int i) { return PickListEntry{kModes[i].group, kModes[i].label}; },
            nullptr);
        const int32_t x = UI_PAGE_PAD * 2 + kListW, w = UI_CONTENT_WIDTH - x - UI_PAGE_PAD;
        const auto text = [&](const lv_font_t* font, lv_color_t color, int32_t y) {
            lv_obj_t* label = lv_label_create(root_);
            lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
            lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
            lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(label, w);
            lv_obj_set_pos(label, x, y);
            lv_label_set_text(label, "");
            return label;
        };
        title_ = text(UI_FONT_HEADING, UI_COLOR_FG, UI_PAGE_PAD + 4);
        detail_ = text(UI_FONT_BODY, UI_COLOR_DIM, UI_PAGE_PAD + 56);
        note_ = text(UI_FONT_BODY, UI_COLOR_WARN, UI_PAGE_PAD + 230);
        lv_obj_t* hint = lv_label_create(root_);
        lv_obj_set_style_text_font(hint, UI_FONT_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(hint, UI_COLOR_DIM, LV_PART_MAIN);
        lv_obj_set_pos(hint, UI_PAGE_PAD, UI_CONTENT_HEIGHT - UI_PAGE_PAD - kHintH + 8);
        lv_label_set_text(hint, "Turn either encoder or tap to choose; push or Use applies it.");
        pick_.select(current_);
        render();
    }
    void onExit() override {
        pick_.forget();
        if (root_)
            lv_obj_delete(root_);
        root_ = title_ = detail_ = note_ = nullptr;
    }
    void onInput(const InputEvent& e) override {
        if (e.type == InputType::EncoderLeft || e.type == InputType::EncoderRight ||
            e.type == InputType::EncoderUp || e.type == InputType::EncoderDown) {
            busy_ = false;
            pick_.select(pick_.selected() + (e.steps() > 0 ? 1 : -1));
            render();
        } else if (e.isPush()) {
            use();
        }
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        keys[0] = {"Cancel", [] { UINavigator::instance().pop(); }};
        keys[5] = {"Use", [this] { use(); }};
        keys[5].role = SoftkeyRole::Primary;
        return keys;
    }
    size_t consoleState(char* out, size_t cap, size_t len) override {
        using namespace WaveX::Debug;
        len = AppendKvInt(out, cap, len, "pick", pick_.selected());
        return AppendKvInt(out, cap, len, "pickcur", current_);
    }

   private:
    void use() {
        busy_ = !use_ || !use_(static_cast<uint8_t>(pick_.selected()));
        if (busy_)
            render();
        else
            UINavigator::instance().pop();
    }
    void render() {
        if (!root_)
            return;
        const int index = pick_.selected();
        lv_label_set_text(title_, Playback::Name(static_cast<uint8_t>(index)));
        char detail[200];
        const unsigned cost = Playback::ClockedCost(static_cast<uint8_t>(index));
        if (cost)
            std::snprintf(detail,
                          sizeof(detail),
                          "%s\nUp to %u notes at once (shared EII/DSS-1 budget).",
                          kModes[index].detail,
                          static_cast<unsigned>(WAVEX_CLOCKED_VOICE_BUDGET / cost));
        else
            std::snprintf(detail, sizeof(detail), "%s", kModes[index].detail);
        lv_label_set_text(detail_, detail);
        lv_label_set_text(note_, busy_ ? "Voice is busy" : "");
    }
    PickList pick_;
    lv_obj_t *title_ = nullptr, *detail_ = nullptr, *note_ = nullptr;
    uint8_t current_;
    std::function<bool(uint8_t)> use_;
    bool busy_ = false;
};
}  // namespace
std::shared_ptr<UIPage> createPlaybackPickerPage(uint8_t current,
                                                 std::function<bool(uint8_t)> use) {
    return std::make_shared<PlaybackPickerPage>(current, std::move(use));
}
}  // namespace wavex_ui
