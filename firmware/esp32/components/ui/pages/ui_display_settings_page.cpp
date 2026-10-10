// WaveX System -> Display: brightness and screen blanking
#include <esp_log.h>

#include "bsp/esp32_p4_nano.h"
#include "config/hardware_config.h"
#include "display_settings_store.h"
#include "ui/display_manager.h"
#include "ui/ui_settings_page.h"
#include "ui/ui_system_pages.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <string>

static const char* TAG = "UI_DISPLAY";

namespace wavex_ui {

namespace {

void applyBrightness(int percent) {
    esp_err_t err = DisplayManager::instance().requestBrightness(static_cast<uint8_t>(percent));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "brightness set to %d%% failed: %d", percent, (int)err);
    }
}

std::string formatPercent(int v) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", v);
    return std::string(buf);
}

class DisplaySettingsPage : public UISettingsPage {
   public:
    DisplaySettingsPage() : UISettingsPage("Display") {
        addSetting("Brightness", 100, 10, 100, applyBrightness, formatPercent);
        setDesc("Brightness", "Backlight PWM / 10-100");
        addInfo("Save status", "NVS error - retry");
        addSetting(
            "Screen blanking",
            2,
            0,
            4,
            [](int) {},
            [](int value) {
                constexpr const char* labels[] = {"Off", "1 min", "5 min", "10 min", "30 min"};
                return std::string(labels[value]);
            });
        setSegmented("Screen blanking");
        setDesc("Screen blanking", "Touch, button or encoder wakes; Save display applies");
        addUnimplemented("Rotation", "not implemented - fixed landscape");
    }

    void onEnter(lv_obj_t* parent) override {
        const auto saved = wavex_display::ReadSettings();
        settings_[0].value = saved.saved_brightness;
        for (int i = 0; i < 5; ++i)
            if (minutes_[i] == saved.saved_blank_minutes)
                settings_[2].value = i;
        UISettingsPage::onEnter(parent);
        refreshStatus();
        timer_ = lv_timer_create(
            [](lv_timer_t* timer) {
                static_cast<DisplaySettingsPage*>(lv_timer_get_user_data(timer))->refreshStatus();
            },
            100,
            this);
    }
    void onExit() override {
        if (timer_)
            lv_timer_delete(timer_);
        timer_ = nullptr;
        const auto saved = wavex_display::ReadSettings().saved_brightness;
        if (settings_[0].value != saved)
            applyBrightness(saved);
        UISettingsPage::onExit();
    }
    bool canLeave() override { return !wavex_display::ReadSettings().saving; }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        auto keys = UISettingsPage::getSoftkeys();
        const auto state = wavex_display::ReadSettings();
        keys[5] = {state.saving ? "Saving..." : "Save display",
                   [this] {
                       wavex_display::SaveDisplay(static_cast<uint8_t>(settings_[0].value),
                                                  minutes_[settings_[2].value]);
                   },
                   !state.saving && (dirty(state) || state.error != ESP_OK),
                   state.saving ? "Saving device settings" : "No display change",
                   false,
                   SoftkeyRole::Primary};
        return keys;
    }

   private:
    static constexpr uint8_t minutes_[] = {0, 1, 5, 10, 30};
    bool dirty(const wavex_display::SettingsStatus& state) const {
        return settings_[0].value != state.saved_brightness ||
               minutes_[settings_[2].value] != state.saved_blank_minutes;
    }
    void refreshStatus() {
        const auto state = wavex_display::ReadSettings();
        const char* value = DisplayManager::instance().brightnessError() != ESP_OK
                                ? "Backlight error - retrying"
                            : state.saving          ? "Saving..."
                            : state.error != ESP_OK ? "NVS error - retry"
                            : dirty(state)          ? "Unsaved changes"
                                                    : "Saved";
        if (settings_[1].text != value) {
            settings_[1].text = value;
            if (valueLabels_.size() > 1 && valueLabels_[1] &&
                std::strcmp(lv_label_get_text(valueLabels_[1]), value))
                lv_label_set_text(valueLabels_[1], value);
            UINavigator::instance().refreshSoftkeys();
        }
    }
    lv_timer_t* timer_ = nullptr;
};

}  // namespace

std::shared_ptr<UIPage> createDisplaySettingsPage() {
    return std::make_shared<DisplaySettingsPage>();
}

}  // namespace wavex_ui
