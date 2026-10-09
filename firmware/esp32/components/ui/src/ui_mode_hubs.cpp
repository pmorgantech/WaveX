// WaveX root screen and its three mode hubs
#include "ui/ui_mode_hubs.h"

#include "../styles/ui_theme.h"
#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_sample.h"
#include "ui/current_track.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_main_menu.h"
#include "ui/ui_menu_page.h"
#include "ui/ui_mixer_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pattern_slots_page.h"
#include "ui/ui_play_page.h"
#include "ui/ui_pool_page.h"
#include "ui/ui_preset_edit_page.h"
#include "ui/ui_presets_page.h"
#include "ui/ui_project_files_page.h"
#include "ui/ui_sample_edit_page.h"
#include "ui/ui_scene_page.h"
#include "ui/ui_sequencer_page.h"
#include "ui/ui_song_page.h"
#include "ui/ui_track_page.h"
#include "ui/ui_voice_page.h"

#include <cstdio>
#include <string>

namespace wavex_ui {

namespace {

// Pushed, not jumped: Back from a destination returns to its hub, and Back from the
// hub returns to the root. (A jump key unwinds to the root and replaces the stack.)
std::function<void()> open(std::shared_ptr<UIPage> (*factory)()) {
    return [factory]() { UINavigator::instance().push(factory()); };
}

std::string trackLine() {
    char text[16];
    std::snprintf(text, sizeof(text), "Track %u", trackDisplayNumber(getCurrentTrack()));
    return text;
}

// The root: three large mode cards (items 0-2) over a row of compact utility cards.
class RootMenuPage : public UIMenuPage {
   public:
    using UIMenuPage::UIMenuPage;

    // The few shortcuts worth a button on the root; everything else is one hub away.
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        // Slot 0 stays empty: the root has nothing to pop to.
        keys[1] = {"Open", [this]() { activateSelection(); }};
        keys[1].role = SoftkeyRole::Primary;
        keys[2] = {"Patterns", open(createPatternSlotsPage)};
        keys[3] = {"Voices", open(createPoolPage)};
        keys[4] = {"Presets", []() { UINavigator::instance().push(createPresetsPage()); }};
        return keys;
    }

   protected:
    CardRect cardRect(size_t index) const override {
        constexpr int kModes = 3;
        constexpr int kUtilityH = 150;
        const int inner_w = UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD;
        if (static_cast<int>(index) < kModes) {
            const int w = (inner_w - (kModes - 1) * UI_GUTTER_WIDE) / kModes;
            const int h = UI_CONTENT_HEIGHT - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE - kUtilityH;
            return {UI_PAGE_PAD + static_cast<int>(index) * (w + UI_GUTTER_WIDE),
                    UI_PAGE_PAD,
                    w,
                    h,
                    false};
        }
        const int w = (inner_w - UI_GUTTER_WIDE) / 2;
        const int slot = static_cast<int>(index) - kModes;
        return {UI_PAGE_PAD + slot * (w + UI_GUTTER_WIDE),
                UI_CONTENT_HEIGHT - UI_PAGE_PAD - kUtilityH,
                w,
                kUtilityH,
                true};
    }
};

// The corner hint is only honest for a destination that really has a panel jump key
// (panel-controls.md §4.3): the hubs name the key beside the card it duplicates.
const char* kPlayKey = "PLAY";
const char* kMixerKey = "MIXER";
const char* kTrackKey = "TRACK";
const char* kVoiceKey = "VOICE";
const char* kSettingsKey = "SETTINGS";

std::string sampleCount() {
    if (!inter_mcu_backend_link_alive())
        return "Pool unavailable";
    // Menu context runs once per second, only while visible.
    inter_mcu_request_sample_meta_page(0, 1);
    uint16_t count = 0;
    if (!inter_mcu_get_sample_pool_count(&count, 3000))
        return "Pool: checking";
    char text[32];
    std::snprintf(text, sizeof(text), "%u resident", count);
    return text;
}

std::string currentSampleLine() {
    const uint16_t id = getCurrentSampleId();
    WaveX::Protocol::SampleMetadata meta;
    char text[48];
    if (inter_mcu_get_sample_meta(id, &meta) && meta.name[0])
        std::snprintf(text, sizeof(text), "Sample: %.32s", meta.name);
    else
        std::snprintf(text, sizeof(text), "Sample: #%u", static_cast<unsigned>(id));
    return text;
}

std::string cursorLine(const char* kind, void (*format)(char*, unsigned)) {
    char chip[48];
    format(chip, sizeof(chip));
    char text[64];
    std::snprintf(text, sizeof(text), "%s: %s", kind, chip);
    return text;
}

void openCurrentPreset() {
    const CursorObject& preset = getCurrentPreset();
    if (preset.valid())
        UINavigator::instance().push(createPresetEditPage(preset.slot, preset.id));
}

}  // namespace

std::shared_ptr<UIPage> createRootMenu() {
    auto menu = std::make_shared<RootMenuPage>("Main Menu");
    menu->addItem("Browse",
                  "Presets / Voices / Samples / Patterns / Songs / Projects / Banks",
                  {},
                  {},
                  open(createBrowseHub));
    menu->addItem(
        "Edit",
        "Preset / Voice / Sample / Pattern / Track setup",
        [] { return trackLine(); },
        {},
        open(createEditHub));
    menu->addItem(
        "Play",
        "Pads and keys / Mixer / Scenes",
        [] { return trackLine(); },
        {},
        open(createPlayHub));
    // Settings and Diagnostics are jumps, like the Settings panel key: one code path.
    menu->addItem(
        "Settings",
        "Display / Storage / MIDI / System / Calibrate",
        {},
        {},
        []() { UINavigator::instance().jumpToRoot(RootGroup::Settings); },
        kSettingsKey);
    // The one piece of root-level state worth seeing without opening anything: a dead
    // link makes every other page lie quietly. Not hb.valid: that latches true on the
    // first heartbeat and never clears, so the dot has to follow the link itself.
    menu->addItem(
        "Diagnostics",
        "ESP32 / Daisy / Audio / Link / Storage / MIDI / Panel",
        []() { return std::string(inter_mcu_backend_link_alive() ? "link OK" : "link down"); },
        []() { return inter_mcu_backend_link_alive(); },
        []() { UINavigator::instance().jumpToRoot(RootGroup::Diagnostics); });
    return menu;
}

std::shared_ptr<UIPage> createBrowseHub() {
    auto hub = std::make_shared<UIMenuPage>("Browse hub");
    hub->addItem("Presets", "Playable patches: stacks of Voices", {}, {}, [] {
        UINavigator::instance().push(createPresetsPage());
    });
    hub->addItem("Voices", "Voice Pool / Import", {}, {}, open(createPoolPage));
    hub->addItem("Samples",
                 "Resident samples / Files / New Voice",
                 sampleCount,
                 {},
                 open(createSamplesBrowseGroup));
    hub->addItem("Patterns", "Pattern slots / Files", {}, {}, open(createPatternSlotsPage));
    hub->addItem("Songs", "Song chains", {}, {}, open(createSongPage));
    hub->addItem("Projects", "Project files", {}, {}, open(createProjectFilesPage));
    hub->addItem("Banks", "Preset Banks", {}, {}, [] {
        UINavigator::instance().push(createBankGridPage());
    });
    return hub;
}

std::shared_ptr<UIPage> createEditHub() {
    auto hub = std::make_shared<UIMenuPage>("Edit hub");
    hub->addItem(
        "Preset",
        "Voice stack / Key and velocity ranges",
        [] { return cursorLine("Preset", formatPresetChip); },
        {},
        openCurrentPreset,
        "",
        [] {
            return getCurrentPreset().valid() ? std::string() : std::string("No Preset selected");
        });
    hub->addItem(
        "Voice",
        "Sound / Key map / Pad map",
        [] { return cursorLine("Voice", formatVoiceChip); },
        {},
        open(createVoicePage),
        kVoiceKey,
        [] {
            return getCurrentVoice().valid() ? std::string() : std::string("No Voice selected");
        });
    hub->addItem(
        "Sample",
        "Region / Loop / Process",
        currentSampleLine,
        {},
        open(createSampleEditPage),
        "",
        [] { return getCurrentSampleId() ? std::string() : std::string("No Sample selected"); });
    hub->addItem(
        "Pattern",
        "Step grid / Tempo / Swing",
        [] { return trackLine(); },
        {},
        open(createSequencerPage));
    hub->addItem(
        "Track",
        "Select / Preset / MIDI in / Program Change",
        [] {
            char text[64];
            const CursorObject& preset = getCurrentPreset();
            std::snprintf(text,
                          sizeof(text),
                          "Track %u: %.32s",
                          trackDisplayNumber(getCurrentTrack()),
                          preset.valid() ? preset.name : "no Preset");
            return std::string(text);
        },
        {},
        open(createTrackPage),
        kTrackKey);
    return hub;
}

std::shared_ptr<UIPage> createPlayHub() {
    auto hub = std::make_shared<UIMenuPage>("Play hub");
    hub->addItem(
        "Play",
        "Pads / Keys / Arp",
        [] { return trackLine(); },
        {},
        open(createPlayPage),
        kPlayKey);
    hub->addItem(
        "Mixer", "Level / Pan / Mute / Solo / Master", {}, {}, open(createMixerPage), kMixerKey);
    hub->addItem("Scenes", "Recall mixer and mute scenes", {}, {}, open(createScenePage));
    return hub;
}

}  // namespace wavex_ui
