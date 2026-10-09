// The root screen and the Browse / Edit / Play hubs (Voice/Preset roadmap Stage 7b).
//
// Every page factory the hubs open is stubbed here with a page that records its own
// name, so what is asserted is which destination a card opens, what the Edit cards
// say about the cursor, and when they refuse.
#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_sample.h"
#include "ui/current_track.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_main_menu.h"
#include "ui/ui_menu_page.h"
#include "ui/ui_mixer_page.h"
#include "ui/ui_mode_hubs.h"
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
#include "ui_theme.h"

#include <cstring>
#include <string>
#include <vector>

namespace {
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0;
uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(d);
}

class Root : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Test root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};

// A destination: it only has a name, which is what the tests read back.
class Dest : public wavex_ui::UIPage {
   public:
    explicit Dest(std::string title) : title_(std::move(title)) {}
    const char* name() const override { return title_.c_str(); }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    std::string title_;
};

std::vector<std::string> opened;
bool link_alive = true;
uint16_t sample_count = 3;
bool sample_known = true;
wavex_ui::UIPage* dest(const char* title) {
    opened.emplace_back(title);
    return new Dest(title);
}
}  // namespace

namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
#define DEST(fn, title)                              \
    std::shared_ptr<UIPage> fn() {                   \
        return std::shared_ptr<UIPage>(dest(title)); \
    }
DEST(createBankGridPage, "Banks")
DEST(createPatternSlotsPage, "Patterns")
DEST(createPoolPage, "Voices")
DEST(createProjectFilesPage, "Projects")
DEST(createSongPage, "Songs")
DEST(createSamplesBrowseGroup, "Samples")
DEST(createMixerPage, "Mixer")
DEST(createPlayPage, "Play")
DEST(createScenePage, "Scenes")
DEST(createSequencerPage, "Sequencer")
DEST(createTrackPage, "Track setup")
DEST(createVoicePage, "Voice")
DEST(createSampleEditPage, "Sample edit")
std::shared_ptr<UIPage> createBankGridPage(bool) {
    return std::shared_ptr<UIPage>(dest("Banks"));
}
std::shared_ptr<UIPage> createPresetsPage(bool) {
    return std::shared_ptr<UIPage>(dest("Presets"));
}
uint8_t preset_edit_slot = 0xFF;
uint32_t preset_edit_id = 0;
std::shared_ptr<UIPage> createPresetEditPage(uint8_t slot, uint32_t id) {
    preset_edit_slot = slot;
    preset_edit_id = id;
    return std::shared_ptr<UIPage>(dest("Preset edit"));
}
}  // namespace wavex_ui

bool inter_mcu_backend_link_alive() {
    return link_alive;
}
esp_err_t inter_mcu_request_sample_meta_page(uint16_t, uint8_t) {
    return ESP_OK;
}
bool inter_mcu_get_sample_pool_count(uint16_t* total, uint32_t) {
    *total = sample_count;
    return sample_known;
}
bool inter_mcu_get_sample_meta(uint16_t id, WaveX::Protocol::SampleMetadata* out) {
    if (id != 7)
        return false;
    *out = WaveX::Protocol::SampleMetadata{};
    std::strncpy(out->name, "kick.wav", sizeof(out->name) - 1);
    return true;
}

namespace {
using namespace wavex_ui;

class HubTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* display = lv_display_create(UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
            lv_display_set_buffers(
                display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display, Flush);
            UINavigator::instance().push(std::make_shared<Root>());
            initialized = true;
        }
        opened.clear();
        link_alive = true;
        sample_count = 3;
        sample_known = true;
        preset_edit_slot = 0xFF;
        preset_edit_id = 0;
        setCurrentTrack(0);
        clearCurrentPreset();
        clearCurrentVoice();
        setCurrentSampleId(0);
    }
    void TearDown() override {
        while (UINavigator::instance().canPop() && UINavigator::instance().depth() > 1)
            UINavigator::instance().pop();
    }
    void Open(std::shared_ptr<UIMenuPage> page) {
        page_ = page;
        UINavigator::instance().push(page_);
        Advance();
    }
    void Advance(int count = 21) {
        for (int i = 0; i < count; ++i) {
            tick += 50;
            lv_timer_handler();
            lv_refr_now(nullptr);
        }
    }
    // Moves the highlight to the card labelled `label` and activates it, as the
    // encoder and its push do.
    void Choose(const char* label) {
        for (int guard = 0; guard < 16 && !EndsWithSel(label); ++guard)
            page_->onInput(InputEvent{InputType::EncoderRight});
        ASSERT_TRUE(EndsWithSel(label)) << State();
        page_->onInput(InputEvent{InputType::EncoderClick});
    }
    std::string State() {
        char out[192] = {};
        page_->consoleState(out, sizeof(out), 0);
        return std::string(out);
    }
    bool EndsWithSel(const char* label) {
        const std::string state = State();
        const std::string tail = std::string(" sel=") + label;
        return state.size() >= tail.size() &&
               state.compare(state.size() - tail.size(), tail.size(), tail) == 0;
    }
    lv_obj_t* Card(int index) { return lv_obj_get_child(page_->root(), index); }
    // The context line of a card: the last label child that is not the title/purpose.
    std::string ContextOf(int index) {
        lv_obj_t* card = Card(index);
        std::string last;
        for (uint32_t i = 0; i < lv_obj_get_child_count(card); ++i) {
            lv_obj_t* child = lv_obj_get_child(card, static_cast<int32_t>(i));
            if (lv_obj_check_type(child, &lv_label_class))
                last = lv_label_get_text(child);
        }
        return last;
    }
    std::string Active() {
        auto page = UINavigator::instance().active();
        return page ? page->name() : "";
    }
    std::shared_ptr<UIMenuPage> page_;
};

CursorObject Obj(uint8_t slot, uint32_t id, const char* name) {
    CursorObject o;
    o.slot = slot;
    o.id = id;
    std::strncpy(o.name, name, sizeof(o.name) - 1);
    return o;
}

std::shared_ptr<UIMenuPage> AsMenu(std::shared_ptr<UIPage> page) {
    return std::static_pointer_cast<UIMenuPage>(page);
}
}  // namespace

TEST_F(HubTest, RootHasThreeLargeModeCardsOverACompactUtilityRow) {
    Open(AsMenu(createRootMenu()));
    lv_obj_update_layout(page_->root());
    ASSERT_EQ(lv_obj_get_child_count(page_->root()), 5u);
    for (int i = 0; i < 5; ++i) {
        lv_obj_t* card = Card(i);
        EXPECT_GE(lv_obj_get_x(card), 0);
        EXPECT_LE(lv_obj_get_x(card) + lv_obj_get_width(card), UI_CONTENT_WIDTH) << i;
        EXPECT_LE(lv_obj_get_y(card) + lv_obj_get_height(card), UI_CONTENT_HEIGHT) << i;
    }
    // The three mode cards share a row and are the large ones.
    EXPECT_EQ(lv_obj_get_y(Card(0)), lv_obj_get_y(Card(1)));
    EXPECT_EQ(lv_obj_get_y(Card(1)), lv_obj_get_y(Card(2)));
    EXPECT_EQ(lv_obj_get_width(Card(0)), lv_obj_get_width(Card(2)));
    // The utility row sits below them and is shorter.
    EXPECT_GT(lv_obj_get_y(Card(3)), lv_obj_get_y(Card(0)) + lv_obj_get_height(Card(0)) - 1);
    EXPECT_EQ(lv_obj_get_y(Card(3)), lv_obj_get_y(Card(4)));
    EXPECT_LT(lv_obj_get_height(Card(3)), lv_obj_get_height(Card(0)));
    // Console state names the highlighted card by its label.
    EXPECT_NE(State().find(" items=5"), std::string::npos) << State();
    EXPECT_NE(State().find(" sel=Browse"), std::string::npos) << State();
}

TEST_F(HubTest, RootModeCardsOpenTheirHubsAndBackReturnsToTheRoot) {
    Open(AsMenu(createRootMenu()));
    const char* hubs[] = {"Browse", "Edit", "Play"};
    const char* titles[] = {"Browse hub", "Edit hub", "Play hub"};
    for (int i = 0; i < 3; ++i) {
        // The root highlights Browse first; walk to each mode in reading order.
        Choose(hubs[i]);
        EXPECT_EQ(Active(), titles[i]);
        UINavigator::instance().pop();
        EXPECT_EQ(UINavigator::instance().active(), page_);
    }
}

TEST_F(HubTest, RootKeepsFewShortcutsAndNoShiftRow) {
    Open(AsMenu(createRootMenu()));
    const auto keys = page_->getSoftkeys();
    EXPECT_EQ(keys[0].label, "");  // the root has nothing to pop to
    EXPECT_EQ(keys[1].label, "Open");
    unsigned labelled = 0;
    for (const auto& k: keys)
        labelled += !k.label.empty();
    EXPECT_LE(labelled, 5u);
    for (const auto& k: page_->getShiftedSoftkeys())
        EXPECT_TRUE(k.label.empty());
}

TEST_F(HubTest, BrowseHubListsTheSevenListsAndEachCardReachesItsPage) {
    Open(AsMenu(createBrowseHub()));
    ASSERT_EQ(lv_obj_get_child_count(page_->root()), 7u);
    struct Row {
        const char* card;
        const char* page;
    } rows[] = {{"Presets", "Presets"},
                {"Voices", "Voices"},
                {"Samples", "Samples"},
                {"Patterns", "Patterns"},
                {"Songs", "Songs"},
                {"Projects", "Projects"},
                {"Banks", "Banks"}};
    for (const auto& row: rows) {
        opened.clear();
        Choose(row.card);
        ASSERT_EQ(opened.size(), 1u) << row.card;
        EXPECT_EQ(opened[0], row.page) << row.card;
        UINavigator::instance().pop();  // Back lands on the hub
        EXPECT_EQ(UINavigator::instance().active(), page_) << row.card;
    }
}

TEST_F(HubTest, BrowseCardsAreNeverBlockedWhateverTheCursorHolds) {
    Open(AsMenu(createBrowseHub()));
    for (int i = 0; i < 7; ++i)
        EXPECT_FALSE(lv_obj_has_state(Card(i), LV_STATE_DISABLED)) << i;
    EXPECT_NE(ContextOf(2).find("3 resident"), std::string::npos) << ContextOf(2);
}

TEST_F(HubTest, EditHubCardsAreDisabledWithAReasonWhenTheCursorIsEmpty) {
    Open(AsMenu(createEditHub()));
    ASSERT_EQ(lv_obj_get_child_count(page_->root()), 5u);
    // Preset, Voice, Sample: nothing selected, so nothing to open.
    for (int i = 0; i < 3; ++i)
        EXPECT_TRUE(lv_obj_has_state(Card(i), LV_STATE_DISABLED)) << i;
    EXPECT_EQ(ContextOf(0), "No Preset selected");
    EXPECT_EQ(ContextOf(1), "No Voice selected");
    EXPECT_EQ(ContextOf(2), "No Sample selected");
    // Pattern and Track setup never depend on an object cursor.
    EXPECT_FALSE(lv_obj_has_state(Card(3), LV_STATE_DISABLED));
    EXPECT_FALSE(lv_obj_has_state(Card(4), LV_STATE_DISABLED));

    for (const char* card: {"Preset", "Voice", "Sample"}) {
        opened.clear();
        Choose(card);
        EXPECT_TRUE(opened.empty()) << card;
        EXPECT_EQ(UINavigator::instance().active(), page_) << card;
        EXPECT_NE(State().find("selblocked=1"), std::string::npos) << State();
    }
}

TEST_F(HubTest, EditHubCardsNameTheCursorObjectAndOpenIt) {
    setCurrentPreset(Obj(6, 66, "Warm Pad"), Obj(11, 111, "Kick"));
    setCurrentSampleId(7);
    Open(AsMenu(createEditHub()));
    for (int i = 0; i < 3; ++i)
        EXPECT_FALSE(lv_obj_has_state(Card(i), LV_STATE_DISABLED)) << i;
    EXPECT_EQ(ContextOf(0), "Preset: P7 Warm Pad");
    EXPECT_EQ(ContextOf(1), "Voice: V12 Kick");
    EXPECT_EQ(ContextOf(2), "Sample: kick.wav");

    Choose("Voice");
    ASSERT_EQ(opened.size(), 1u);
    EXPECT_EQ(opened[0], "Voice");
    UINavigator::instance().pop();

    opened.clear();
    Choose("Preset");
    ASSERT_EQ(opened.size(), 1u);
    EXPECT_EQ(opened[0], "Preset edit");
    EXPECT_EQ(preset_edit_slot, 6);  // the cursor's Preset, not a private choice
    EXPECT_EQ(preset_edit_id, 66u);
    UINavigator::instance().pop();

    opened.clear();
    Choose("Sample");
    ASSERT_EQ(opened.size(), 1u);
    EXPECT_EQ(opened[0], "Sample edit");
}

TEST_F(HubTest, EditHubPatternAndTrackCardsAlwaysOpen) {
    Open(AsMenu(createEditHub()));
    Choose("Pattern");
    ASSERT_EQ(opened.size(), 1u);
    EXPECT_EQ(opened[0], "Sequencer");
    UINavigator::instance().pop();
    opened.clear();
    Choose("Track");
    ASSERT_EQ(opened.size(), 1u);
    EXPECT_EQ(opened[0], "Track setup");
}

TEST_F(HubTest, EditCardsUnblockOnceTheCursorFillsWithoutRebuildingThePage) {
    Open(AsMenu(createEditHub()));
    EXPECT_TRUE(lv_obj_has_state(Card(1), LV_STATE_DISABLED));
    setCurrentVoice(Obj(3, 33, "Snare"));
    Advance();  // the once-a-second context poll
    EXPECT_FALSE(lv_obj_has_state(Card(1), LV_STATE_DISABLED));
    EXPECT_EQ(ContextOf(1), "Voice: V4 Snare");
}

TEST_F(HubTest, PlayHubReachesPlayMixerAndScenes) {
    Open(AsMenu(createPlayHub()));
    ASSERT_EQ(lv_obj_get_child_count(page_->root()), 3u);
    struct Row {
        const char* card;
        const char* page;
    } rows[] = {{"Play", "Play"}, {"Mixer", "Mixer"}, {"Scenes", "Scenes"}};
    for (const auto& row: rows) {
        opened.clear();
        Choose(row.card);
        ASSERT_EQ(opened.size(), 1u) << row.card;
        EXPECT_EQ(opened[0], row.page) << row.card;
        UINavigator::instance().pop();
    }
}

TEST_F(HubTest, HubsGetBackAndSelectSoftkeysAndNoSettingsOrDiagnostics) {
    for (auto make: {createBrowseHub, createEditHub, createPlayHub}) {
        Open(AsMenu(make()));
        const auto keys = page_->getSoftkeys();
        EXPECT_EQ(keys[0].label, "Back");
        EXPECT_EQ(keys[1].label, "Select");
        UINavigator::instance().pop();
    }
}
