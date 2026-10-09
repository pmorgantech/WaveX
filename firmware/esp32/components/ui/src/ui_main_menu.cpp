// WaveX UI Main Menu Implementation
#include "ui/ui_main_menu.h"

#include <esp_log.h>

#include "bsp/esp32_p4_nano.h"
#include "config/hardware_config.h"
#include "display_settings_store.h"
#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/display_manager.h"
#include "ui/ui_api.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_cv_cal_page.h"
#include "ui/ui_diagnostics_page.h"
#include "ui/ui_global_lfo_page.h"
#include "ui/ui_pattern_slots_page.h"
#include "ui/ui_play_page.h"
#include "ui/ui_pool_page.h"
#include "ui/ui_pot_cal_page.h"
#include "ui/ui_presets_page.h"
#include "ui/ui_project_files_page.h"
#include "ui/ui_sample_browser.h"
#include "ui/ui_sample_edit_page.h"
#include "ui/ui_sample_manager_page.h"
#include "ui/ui_sample_record_page.h"
#include "ui/ui_scene_page.h"
#include "ui/ui_settings_page.h"
#include "ui/ui_song_page.h"
#include "ui/ui_system_info_page.h"
#include "ui/ui_tab_host_page.h"
#include "ui/ui_voice_page.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <string>

static const char* TAG = "UI_MAIN_MENU";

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

// The root menu gets four fast-path softkeys (Patterns / Songs / Voices /
// Presets) beside Open, so a common destination is one press instead of two
// through its group; Shift swaps Open for Scenes and adds Project files. These belong to the root
// page only - a page pushed from a card keeps UIMenuPage's own Back/Select row, not this one.
class RootMenuPage : public UIMenuPage {
   public:
    using UIMenuPage::UIMenuPage;
    const char* contextLine() const override { return "Shift: Scenes"; }
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override {
        auto keys = getSoftkeys();
        keys[1] = {"Scenes", [] { UINavigator::instance().push(createScenePage()); }};
        keys[2] = {"Project files",
                   []() { UINavigator::instance().push(createProjectFilesPage()); }};
        return keys;
    }

    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        // Slot 0 stays empty: the root has nothing to pop to.
        keys[1] = {"Open", [this]() { activateSelection(); }};
        keys[1].role = SoftkeyRole::Primary;
        keys[2] = {"Patterns", []() { UINavigator::instance().push(createPatternSlotsPage()); }};
        keys[3] = {"Songs", []() { UINavigator::instance().push(createSongPage()); }};
        keys[4] = {"Voices", []() { UINavigator::instance().push(createPoolPage()); }};
        keys[5] = {"Presets", []() { UINavigator::instance().push(createPresetsPage()); }};
        return keys;
    }
};

// The corner hint is only honest for a group that really has a panel jump
// key (root_group.h documents which do); Sequencer and Diagnostics are menu-
// and-softkey-only, so they get an empty corner rather than an invented key.
const char* jumpKeyHint(RootGroup group) {
    switch (group) {
        case RootGroup::Sample:
            return panelKeyName(PanelKey::JumpSample);
        case RootGroup::Play:
            return panelKeyName(PanelKey::JumpPlay);
        case RootGroup::Voice:
            return panelKeyName(PanelKey::JumpVoice);
        case RootGroup::Track:
            return panelKeyName(PanelKey::JumpTrack);
        case RootGroup::Mixer:
            return panelKeyName(PanelKey::JumpMixer);
        case RootGroup::Settings:
            return panelKeyName(PanelKey::JumpSettings);
        default:
            return "";
    }
}

}  // namespace

std::shared_ptr<UIPage> createMainMenu() {
    auto menu = std::make_shared<RootMenuPage>("Main Menu");

    // Each item is a jump to its root group - the same call the panel's jump
    // keys make (panel-controls.md §4.3), so a menu selection and a key press
    // are one code path. The pages come from the factories
    // initNavigationSystem() registers, not from here.
    //
    // Voice is a tab group too, but one page builds its own tabview
    // rather than a UITabHostPage: its five stages share the Voice being
    // edited, so the header and status line have to outlive a tab switch. See
    // UIVoicePage.
    //
    // Context reads the shared backend snapshots; no page-local mirror.
    // Separator is ASCII "/" and not a middle dot: LVGL's built-in Montserrat
    // tables cover printable ASCII, so U+00B7 renders as a box on the panel.
    // Order matches the v2 design's 4x2 grid (numbered 01..08, reading
    // order), not the RootGroup enum.
    static const struct {
        const char* label;
        const char* purpose;
        RootGroup group;
    } kItems[] = {
        {"Project", "Tracks / Voices / MIDI", RootGroup::Track},
        {"Mixer", "Level / Pan / Mute / Solo / Master", RootGroup::Mixer},
        {"Voice", "Browse / Edit sound", RootGroup::Voice},
        {"Play", "Pads / Keys", RootGroup::Play},
        {"Sequencer", "Steps / Tempo / Swing", RootGroup::Sequencer},
        {"Sample", "Manage / Browse / Edit / Record", RootGroup::Sample},
        {"Settings", "Display / Storage / MIDI / System / Calibrate", RootGroup::Settings},
        {"Diagnostics",
         "ESP32 / Daisy / Audio / Link / Storage / MIDI / Panel",
         RootGroup::Diagnostics},
    };
    for (const auto& item: kItems) {
        const RootGroup group = item.group;
        auto open = [group]() {
            ESP_LOGI(TAG, "Opening %s", rootGroupName(group));
            UINavigator::instance().jumpToRoot(group); };

        std::function<std::string()> context;
        std::function<bool()> ok;
        if (group == RootGroup::Play) {
            context = []() {
                char buf[16];
                snprintf(buf, sizeof(buf), "Track %u", trackDisplayNumber(getCurrentTrack()));
                return std::string(buf);
            };
        } else if (group == RootGroup::Sample) {
            context = []() {
                if (!inter_mcu_backend_link_alive())
                    return std::string("Pool unavailable");
                // Menu context runs once per second, only while visible.
                inter_mcu_request_sample_meta_page(0, 1);
                uint16_t count = 0;
                if (!inter_mcu_get_sample_pool_count(&count, 3000))
                    return std::string("Pool: checking");
                char text[32];
                snprintf(text, sizeof(text), "%u resident", count);
                return std::string(text);
            };
        } else if (group == RootGroup::Voice) {
            context = []() {
                if (!inter_mcu_backend_link_alive())
                    return std::string("Voice unavailable");
                const auto track = getCurrentTrack();
                inter_mcu_request_track_binding(track);
                WaveX::Protocol::TrackBindingMessage binding;
                if (!inter_mcu_get_track_binding(track, &binding, 3000))
                    return std::string("Voice: checking");
                char text[64];
                const char* name = binding.state == WaveX::Protocol::TRACK_BINDING_EMPTY ? "Empty"
                                   : binding.state == WaveX::Protocol::TRACK_BINDING_LOADING
                                       ? "Loading"
                                   : binding.name[0] ? binding.name
                                                     : "Unnamed";
                snprintf(text, sizeof(text), "Track %u / %.23s", trackDisplayNumber(track), name);
                return std::string(text);
            };
        } else if (group == RootGroup::Diagnostics) {
            // The one piece of root-level state worth seeing without opening
            // anything: a dead link makes every other page lie quietly.
            context = []() {
                return std::string(inter_mcu_backend_link_alive() ? "link OK" : "link down");
            };
            // Not hb.valid: that latches true on the first heartbeat and never
            // clears, so the dot sat on green from boot regardless of whether
            // the Daisy was still talking. It has to go red when the beacons
            // stop or it is not an indicator, just decoration.
            ok = []() { return inter_mcu_backend_link_alive(); };
        }

        menu->addItem(
            item.label, item.purpose, std::move(context), std::move(ok), open, jumpKeyHint(group));
    }

    return menu;
}

// Sample: four views of the CURRENT sample, so they are tabs rather than menu
// entries (docs/ui-information-architecture.md §2). Grouping them is also what
// gives the edit page a way to change which sample it edits - selecting in
// Browse or Manage is now that mechanism, closing roadmap 1.5.1 item 7.
std::shared_ptr<UIPage> createSampleGroup() {
    auto group = std::make_shared<UITabHostPage>("Sample");
    group->addTab("Manage", createSampleManagerPage());
    if (auto comm = wavex_ui::uiContext().comm) {
        group->addTab("Browse", createSampleBrowserPage(*comm));
    } else {
        // Browse needs the link; without it the tab would build an empty list
        // and look broken rather than absent.
        ESP_LOGE(TAG, "No comm interface - Browse tab omitted");
    }
    group->addTab("Edit", createSampleEditPage());
    group->addTab("Record", createSampleRecordPage());
    return group;
}

// Settings: one tab group in the same chrome as Sample and Diagnostics, with
// CV Calibration folded in as the Calibrate tab
// (docs/ui-information-architecture.md §6).
std::shared_ptr<UIPage> createSettingsGroup() {
    auto group = std::make_shared<UITabHostPage>("Settings");
    group->addTab("Display", createDisplaySettingsPage());
    group->addTab("Storage", createStorageSettingsPage());
    group->addTab("MIDI", createMidiSettingsPage());
    group->addTab("System", createSystemInfoPage());
    group->addTab("Calibrate", createCvCalPage());
    group->addTab("Pots", createPotCalPage());
    group->addTab("Global LFO", createGlobalLfoPage());
    return group;
}

std::shared_ptr<UIPage> createDisplaySettingsPage() {
    return std::make_shared<DisplaySettingsPage>();
}

}  // namespace wavex_ui
