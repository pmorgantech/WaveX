// The main menu (Voice/Preset roadmap decision 21): six cards that mirror the six mode keys.
// The modes are replaced by tab hosts over stand-in tabs: what is asserted is which mode and
// tab the card reached, not the pages.
#include <gtest/gtest.h>

#include "ui/current_cursor.h"
#include "ui/current_sample.h"
#include "ui/current_track.h"
#include "ui/multi_touch_input.h"
#include "ui/ui_main_menu_page.h"
#include "ui/ui_mode.h"
#include "ui/ui_navigator.h"
#include "ui/ui_samples_page.h"
#include "ui/ui_tab_host_page.h"
#include "ui_theme.h"

#include <cstring>
#include <memory>
#include <string>

namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui

using namespace wavex_ui;

namespace {
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0;
uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}

class Tab : public UIPage {
   public:
    explicit Tab(std::string name) : name_(std::move(name)) {}
    const char* name() const override { return name_.c_str(); }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }

   private:
    std::string name_;
};

std::shared_ptr<UIPage> MakeMode(UiMode mode) {
    auto host = std::make_shared<UITabHostPage>(modeName(mode), mode);
    const ModeTabRow row = modeTabs(mode);
    for (uint8_t i = 0; i < row.count; ++i) {
        const std::string title = row.titles[i];
        host->addTab(row.titles[i], [title] { return std::make_shared<Tab>(title); });
    }
    return host;
}

lv_obj_t* FindLabel(lv_obj_t* parent, const char* text) {
    if (lv_obj_check_type(parent, &lv_label_class) &&
        std::strcmp(lv_label_get_text(parent), text) == 0)
        return parent;
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i)
        if (auto* found = FindLabel(lv_obj_get_child(parent, static_cast<int32_t>(i)), text))
            return found;
    return nullptr;
}

CursorObject Object(uint8_t slot, uint32_t id, const char* name) {
    CursorObject o;
    o.slot = slot;
    o.id = id;
    std::strncpy(o.name, name, sizeof(o.name) - 1);
    return o;
}

class MainMenuPageTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            display_ = lv_display_create(UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
            lv_display_set_buffers(
                display_, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display_, Flush);
            for (size_t m = 1; m <= kModeCount; ++m) {
                const auto mode = static_cast<UiMode>(m);
                UINavigator::instance().setModeFactory(mode, [mode] { return MakeMode(mode); });
            }
            UINavigator::instance().setHomeFactory(createMainMenuPage);
            initialized = true;
        }
        display_ = lv_display_get_default();
        auto& nav = UINavigator::instance();
        for (size_t m = 1; m <= kModeCount; ++m)
            nav.rememberModeTab(static_cast<UiMode>(m), 0);
        setCurrentTrack(0);
        setCurrentSampleId(0);
        clearCurrentVoice();
        clearCurrentPreset();
        // Leave whatever the previous test opened: Home from anywhere is the same code the
        // header icon uses. The first call also builds the screen.
        nav.goHome();
        Draw();
    }
    void Draw() {
        tick += 50;
        lv_timer_handler();
        lv_refr_now(display_);
    }
    // The card titled `title`: the label's parent.
    lv_obj_t* Card(UiMode mode) {
        auto* label = FindLabel(lv_screen_active(), modeName(mode));
        // The header title also reads "Home", never a mode name, so the first hit is the card.
        return label ? lv_obj_get_parent(label) : nullptr;
    }
    void Tap(lv_obj_t* obj) {
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        MultiTouchInput touch;
        ASSERT_TRUE(touch.init(display_));
        TouchContact contact{1, {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2}};
        touch.update(&contact, 1);
        touch.update(nullptr, 0);
        Draw();
        Draw();  // the card defers its activation to after the event
        touch.deinit();
    }
    std::string LiveTab() {
        auto* host = static_cast<UITabHostPage*>(UINavigator::instance().active().get());
        return modeTabs(UINavigator::instance().activeMode()).titles[host->activeTab()];
    }
    lv_display_t* display_ = nullptr;
};

constexpr UiMode kModes[] = {
    UiMode::Sample, UiMode::Voice, UiMode::Preset, UiMode::Sequence, UiMode::System, UiMode::Play};
}  // namespace

TEST_F(MainMenuPageTest, BootsAsHomeWithSixCardsAndNoModeOpen) {
    auto& nav = UINavigator::instance();
    EXPECT_TRUE(nav.isHome());
    EXPECT_EQ(nav.activeMode(), UiMode::None);  // so every mode LED is off
    EXPECT_STREQ(nav.active()->name(), "Home");
    EXPECT_NE(FindLabel(lv_screen_active(), "Home"), nullptr);
    for (UiMode mode: kModes)
        EXPECT_NE(Card(mode), nullptr) << modeName(mode);
    EXPECT_TRUE(nav.headerTabs().empty());
    EXPECT_EQ(nav.active()->getSoftkeys()[0].label, "Load sample");
    EXPECT_EQ(nav.active()->getSoftkeys()[1].label, "Play");
    EXPECT_TRUE(nav.active()->getShiftedSoftkeys()[0].label.empty());
}

TEST_F(MainMenuPageTest, EachCardShowsItsModesTabNames) {
    for (UiMode mode: kModes) {
        const ModeTabRow row = modeTabs(mode);
        std::string expected;
        for (uint8_t i = 0; i < row.count; ++i)
            expected += std::string(i ? " / " : "") + row.titles[i];
        EXPECT_NE(FindLabel(Card(mode), expected.c_str()), nullptr) << expected;
    }
}

// Touching a card does what the mode key does: the mode opens at its remembered tab.
TEST_F(MainMenuPageTest, EachCardReachesItsModeAtTheRememberedTab) {
    auto& nav = UINavigator::instance();
    for (UiMode mode: kModes) {
        const uint8_t tab = static_cast<uint8_t>(modeTabs(mode).count - 1);
        nav.rememberModeTab(mode, tab);
        ASSERT_TRUE(nav.goHome());
        Draw();
        Tap(Card(mode));
        EXPECT_FALSE(nav.isHome()) << modeName(mode);
        EXPECT_EQ(nav.activeMode(), mode);
        EXPECT_EQ(nav.depth(), 1u);
        EXPECT_EQ(LiveTab(), modeTabs(mode).titles[tab]) << modeName(mode);
        EXPECT_EQ(nav.headerTabs().count(), modeTabs(mode).count);
        EXPECT_EQ(nav.headerTabs().active(), tab);
    }
}

TEST_F(MainMenuPageTest, ACardOpensAFreshModeAtItsFirstTab) {
    auto& nav = UINavigator::instance();
    Tap(Card(UiMode::Sequence));
    EXPECT_EQ(nav.activeMode(), UiMode::Sequence);
    EXPECT_EQ(LiveTab(), "Steps");
}

// The encoder moves the focus round the six cards and Select opens the focused one.
TEST_F(MainMenuPageTest, EncoderMovesFocusAndSelectOpensTheFocusedCard) {
    auto& nav = UINavigator::instance();
    auto page = nav.active();
    InputEvent right{InputType::EncoderRight};
    right.delta = 1;
    InputEvent left{InputType::EncoderLeft};
    left.delta = 1;
    InputEvent select{InputType::EncoderClick};
    page->onInput(right);
    page->onInput(right);
    page->onInput(right);  // Sample, Voice, Preset -> Sequence
    page->onInput(left);   // back to Preset
    Draw();
    EXPECT_TRUE(lv_obj_has_state(Card(UiMode::Preset), LV_STATE_CHECKED));
    EXPECT_FALSE(lv_obj_has_state(Card(UiMode::Sample), LV_STATE_CHECKED));
    page->onInput(select);
    EXPECT_EQ(nav.activeMode(), UiMode::Preset);
    ASSERT_TRUE(nav.goHome());
    // Left from the first card wraps to the last.
    page = nav.active();
    page->onInput(left);
    page->onInput(select);
    EXPECT_EQ(nav.activeMode(), UiMode::Play);
}

// The cursor objects, in the header chips' text.
TEST_F(MainMenuPageTest, CardsShowTheCursorObjectsInTheChipText) {
    setCurrentSampleId(7);
    setCurrentPreset(Object(2, 20, "Warm Pad"), Object(3, 30, "Saw"));
    setCurrentTrack(2);
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.goHome());  // already home: the cursor poll (or a Track change) refreshes
    nav.active()->onTrackChanged();
    Draw();
    char chip[48];
    formatPresetChip(chip, sizeof(chip));
    EXPECT_NE(FindLabel(Card(UiMode::Preset), chip), nullptr) << chip;
    formatVoiceChip(chip, sizeof(chip));
    EXPECT_NE(FindLabel(Card(UiMode::Voice), chip), nullptr) << chip;
    formatTrackChip(chip, sizeof(chip), 2);
    EXPECT_NE(FindLabel(Card(UiMode::Play), chip), nullptr) << chip;
    EXPECT_NE(FindLabel(Card(UiMode::Sample), "S7"), nullptr);
    // Without a Voice the card shows no placeholder.
    clearCurrentVoice();
    nav.active()->onTrackChanged();
    EXPECT_NE(FindLabel(Card(UiMode::Voice), ""), nullptr);
    EXPECT_EQ(FindLabel(Card(UiMode::Voice), chip), nullptr);
}

TEST_F(MainMenuPageTest, LoadSampleOpensCardRegardlessOfRememberedSampleTab) {
    auto& nav = UINavigator::instance();
    UISamplesPage::setRememberedView(UISamplesPage::View::Memory);
    nav.rememberModeTab(UiMode::Sample, modetab::kSampleProcess);
    nav.active()->getSoftkeys()[0].onPress();
    EXPECT_EQ(nav.activeMode(), UiMode::Sample);
    EXPECT_EQ(LiveTab(), "Samples");
    EXPECT_EQ(UISamplesPage::rememberedView(), UISamplesPage::View::Card);
}
