// Mode and tab navigation (Voice/Preset roadmap decisions 17-19 and 21): the tab host under
// the header strip, mode keys, TAB_PREV / TAB_NEXT, the EDIT key's availability, the Back
// and Home icons, Home itself and the header layout. The real pages are replaced by counting
// stand-ins: what is asserted is which one is live and what the chrome shows, not the pages.
#include <gtest/gtest.h>

#include "ui/multi_touch_input.h"
#include "ui/ui_mode.h"
#include "ui/ui_navigator.h"
#include "ui/ui_tab_host_page.h"
#include "ui_theme.h"

#include <cstring>
#include <memory>
#include <string>
#include <vector>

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

// A tab: counts entries and exits, can refuse to be left, and can say it has an EDIT.
class Tab : public UIPage {
   public:
    explicit Tab(std::string name) : name_(std::move(name)) {}
    const char* name() const override { return name_.c_str(); }
    void onEnter(lv_obj_t* parent) override {
        ++enters;
        root_ = lv_obj_create(parent);
    }
    void onExit() override {
        ++exits;
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    bool canLeave() override { return !locked; }
    bool canEdit() const override { return editable; }
    bool onEdit() override {
        ++edits;
        return editable;
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        keys[1] = {name_ + " action", [] {}};
        return keys;
    }
    int enters = 0, exits = 0, edits = 0;
    bool locked = false, editable = false;

   private:
    std::string name_;
};

// A pushed sub-page (a picker, a dialog).
class Sub : public Tab {
   public:
    Sub() : Tab("Sub") {}
};

std::vector<std::shared_ptr<Tab>> built;  // every tab page a factory made, in order

std::shared_ptr<UIPage> MakeMode(UiMode mode) {
    auto host = std::make_shared<UITabHostPage>(modeName(mode), mode);
    const ModeTabRow row = modeTabs(mode);
    for (uint8_t i = 0; i < row.count; ++i) {
        const std::string title = row.titles[i];
        host->addTab(row.titles[i], [title] {
            auto page = std::make_shared<Tab>(title);
            built.push_back(page);
            return page;
        });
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

class ModeNavigationTest : public ::testing::Test {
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
            UINavigator::instance().setHomeFactory([] { return std::make_shared<Tab>("Home"); });
            initialized = true;
        }
        display_ = lv_display_get_default();
        built.clear();
        auto& nav = UINavigator::instance();
        for (size_t m = 1; m <= kModeCount; ++m)
            nav.rememberModeTab(static_cast<UiMode>(m), 0);
        // Boot's screen is the main menu; most tests want a mode, so open Play from it.
        ASSERT_TRUE(nav.goHome());
        ASSERT_TRUE(nav.isHome());
        ASSERT_TRUE(nav.selectMode(UiMode::Play));
        Draw();
    }
    void Draw() {
        tick += 50;
        lv_timer_handler();
        lv_refr_now(display_);
    }
    // A tap through the real touch path at the centre of `chip`.
    void TouchChip(lv_obj_t* chip) {
        lv_area_t a;
        lv_obj_get_coords(chip, &a);
        MultiTouchInput touch;
        ASSERT_TRUE(touch.init(display_));
        TouchContact contact{1, {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2}};
        touch.update(&contact, 1);
        touch.update(nullptr, 0);
        Draw();
        touch.deinit();
    }
    UITabHostPage* Host() {
        return static_cast<UITabHostPage*>(UINavigator::instance().active().get());
    }
    Tab* Live() {
        auto* host = static_cast<UITabHostPage*>(UINavigator::instance().active().get());
        return static_cast<Tab*>(host->tabPage(static_cast<size_t>(host->activeTab())));
    }
    std::string LiveTab() { return Live() ? Live()->name() : "-"; }
    lv_display_t* display_ = nullptr;
};
}  // namespace

// Boot (and HOME) land on the main menu (decision 21): no mode is open, so every mode LED
// is off, and the header shows Back and Home dimmed with no tab strip.
TEST_F(ModeNavigationTest, HomeIsTheMainMenuWithNoModeOpen) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.goHome());
    Draw();
    EXPECT_TRUE(nav.isHome());
    EXPECT_EQ(nav.activeMode(), UiMode::None);
    EXPECT_STREQ(nav.active()->name(), "Home");
    EXPECT_EQ(nav.depth(), 1u);
    EXPECT_TRUE(nav.headerTabs().empty());
    EXPECT_FALSE(nav.backAvailable());
    EXPECT_EQ(lv_obj_get_style_opa(nav.backChip(), LV_PART_MAIN), LV_OPA_60);
    EXPECT_EQ(lv_obj_get_style_opa(nav.homeChip(), LV_PART_MAIN), LV_OPA_60);
    // Back does nothing there, and opening a mode leaves Home.
    EXPECT_FALSE(nav.back());
    EXPECT_TRUE(nav.isHome());
    ASSERT_TRUE(nav.selectMode(UiMode::Voice));
    EXPECT_FALSE(nav.isHome());
    EXPECT_EQ(nav.activeMode(), UiMode::Voice);
}

// Home with nothing to rebuild is a no-op that still reports success.
TEST_F(ModeNavigationTest, HomeFromHomeDoesNotRebuild) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.goHome());
    auto page = nav.active();
    EXPECT_TRUE(nav.goHome());
    EXPECT_EQ(nav.active(), page);
}

TEST_F(ModeNavigationTest, HomeUnwindsPushedSubPagesAndHonoursCanLeave) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.selectMode(UiMode::Preset));
    auto sub = std::make_shared<Sub>();
    nav.push(sub);
    nav.push(std::make_shared<Sub>());
    EXPECT_EQ(nav.depth(), 3u);
    sub = std::static_pointer_cast<Sub>(nav.active());
    sub->locked = true;
    EXPECT_FALSE(nav.goHome());  // a page that refuses to be left keeps the stack
    EXPECT_EQ(nav.depth(), 3u);
    sub->locked = false;
    ASSERT_TRUE(nav.goHome());
    EXPECT_EQ(nav.depth(), 1u);
    EXPECT_TRUE(nav.isHome());
    EXPECT_EQ(sub->exits, 1);
}

TEST_F(ModeNavigationTest, PlayPerformIsStillTheModeKeysFirstPlayTab) {
    auto& nav = UINavigator::instance();
    EXPECT_EQ(nav.activeMode(), UiMode::Play);
    EXPECT_EQ(Host()->activeTab(), modetab::kPlayPerform);
    EXPECT_EQ(LiveTab(), "Perform");
    EXPECT_STREQ(nav.active()->name(), "Play");
    EXPECT_NE(FindLabel(lv_screen_active(), "Play"), nullptr);  // the header title is the mode
    EXPECT_EQ(nav.depth(), 1u);
}

TEST_F(ModeNavigationTest, TheHeaderStripShowsTheModesTabsInOrder) {
    auto& nav = UINavigator::instance();
    const ModeTabRow row = modeTabs(UiMode::Play);
    auto& tabs = nav.headerTabs();
    ASSERT_EQ(tabs.count(), row.count);
    EXPECT_EQ(tabs.active(), 0u);
    EXPECT_FALSE(lv_obj_has_flag(tabs.container(), LV_OBJ_FLAG_HIDDEN));
    for (uint8_t i = 0; i < row.count; ++i)
        EXPECT_NE(FindLabel(tabs.container(), row.titles[i]), nullptr) << row.titles[i];
    // Only the tab being shown is built; the others cost nothing until visited.
    EXPECT_EQ(built.size(), 1u);
}

// Tapping a tab in the header selects it, through the real touch path.
TEST_F(ModeNavigationTest, TappingAHeaderTabSelectsIt) {
    auto& nav = UINavigator::instance();
    int32_t x = 0, y = 0;
    ASSERT_TRUE(nav.headerTabs().chipCenter(modetab::kPlayMixer, &x, &y));
    EXPECT_LT(y, UI_HEADER_HEIGHT);
    MultiTouchInput touch;
    ASSERT_TRUE(touch.init(display_));
    TouchContact contact{1, {x, y}};
    touch.update(&contact, 1);
    touch.update(nullptr, 0);
    Draw();
    touch.deinit();
    EXPECT_EQ(Host()->activeTab(), modetab::kPlayMixer);
    EXPECT_EQ(nav.headerTabs().active(), static_cast<uint32_t>(modetab::kPlayMixer));
    EXPECT_EQ(LiveTab(), "Mixer");
    // The tab left was exited; the one entered is live.
    EXPECT_EQ(built.front()->exits, 1);
    EXPECT_EQ(nav.modeTab(UiMode::Play), modetab::kPlayMixer);
}

TEST_F(ModeNavigationTest, TabKeysStepAndWrap) {
    auto& nav = UINavigator::instance();
    EXPECT_TRUE(nav.stepTab(+1));
    EXPECT_EQ(LiveTab(), "Arp");
    EXPECT_TRUE(nav.stepTab(-1));
    EXPECT_EQ(LiveTab(), "Perform");
    EXPECT_TRUE(nav.stepTab(-1));  // wraps backwards to the last tab
    EXPECT_EQ(LiveTab(), "Global LFO");
    EXPECT_TRUE(nav.stepTab(+1));  // and forwards to the first
    EXPECT_EQ(LiveTab(), "Perform");
    EXPECT_EQ(nav.headerTabs().active(), 0u);
}

// A tab that cannot be left (an unsaved draft in flight) keeps the strip where it is.
TEST_F(ModeNavigationTest, ALockedTabRefusesToBeLeft) {
    auto& nav = UINavigator::instance();
    Live()->locked = true;
    EXPECT_FALSE(nav.stepTab(+1));
    EXPECT_EQ(LiveTab(), "Perform");
    EXPECT_EQ(nav.headerTabs().active(), 0u);
    EXPECT_FALSE(nav.selectMode(UiMode::Voice));
    EXPECT_EQ(nav.activeMode(), UiMode::Play);
    Live()->locked = false;
    EXPECT_TRUE(nav.stepTab(+1));
}

// A mode key opens the mode at its last-used tab; pressing it again goes to the first tab;
// the LED shows the open mode (decision 17).
TEST_F(ModeNavigationTest, ModeKeyReopensTheLastTabAndTheLitKeyGoesToTheFirst) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.selectMode(UiMode::Voice));
    EXPECT_EQ(nav.activeMode(), UiMode::Voice);
    EXPECT_EQ(LiveTab(), "Voices");
    EXPECT_EQ(nav.headerTabs().count(), 9u);
    nav.stepTab(+1);
    nav.stepTab(+1);
    nav.stepTab(+1);
    EXPECT_EQ(LiveTab(), "Env");
    // Away and back: the mode reopens where it was left.
    ASSERT_TRUE(nav.selectMode(UiMode::Sample));
    EXPECT_EQ(LiveTab(), "Record");
    EXPECT_EQ(nav.activeMode(), UiMode::Sample);
    ASSERT_TRUE(nav.selectMode(UiMode::Voice));
    EXPECT_EQ(LiveTab(), "Env");
    EXPECT_EQ(nav.headerTabs().active(), static_cast<uint32_t>(modetab::kVoiceEnv));
    // The lit key again: the first tab, in place (the host is not rebuilt).
    auto* host = Host();
    ASSERT_TRUE(nav.selectMode(UiMode::Voice));
    EXPECT_EQ(Host(), host);
    EXPECT_EQ(LiveTab(), "Voices");
    EXPECT_EQ(nav.headerTabs().active(), 0u);
}

TEST_F(ModeNavigationTest, ModeKeyDropsPushedSubPagesAndTheLitKeyDoesToo) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.selectMode(UiMode::Preset));
    nav.stepTab(+1);
    auto sub = std::make_shared<Sub>();
    nav.push(sub);
    EXPECT_EQ(nav.depth(), 2u);
    EXPECT_TRUE(nav.headerTabs().empty());  // a sub-page shows no strip
    EXPECT_FALSE(nav.stepTab(+1));          // and TAB keys have nothing to step
    ASSERT_TRUE(nav.selectMode(UiMode::Preset));
    EXPECT_EQ(nav.depth(), 1u);
    EXPECT_EQ(sub->exits, 1);
    EXPECT_EQ(LiveTab(), "Presets");
    nav.push(std::make_shared<Sub>());
    ASSERT_TRUE(nav.selectMode(UiMode::System));
    EXPECT_EQ(nav.depth(), 1u);
    EXPECT_EQ(nav.activeMode(), UiMode::System);
}

// Back pops sub-pages and returns to the same tab; it never leaves the mode by itself.
TEST_F(ModeNavigationTest, BackPopsSubPagesToTheSameTabAndNeverLeavesTheMode) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.selectMode(UiMode::Sequence));
    nav.stepTab(+1);
    nav.stepTab(+1);
    EXPECT_EQ(LiveTab(), "Songs");
    nav.push(std::make_shared<Sub>());
    EXPECT_TRUE(nav.canPop());
    nav.pop();
    Draw();
    EXPECT_EQ(nav.activeMode(), UiMode::Sequence);
    EXPECT_EQ(LiveTab(), "Songs");
    EXPECT_EQ(nav.headerTabs().active(), static_cast<uint32_t>(modetab::kSequenceSongs));
    EXPECT_FALSE(nav.canPop());
    nav.pop();  // pop() itself still refuses at a mode's root; Back is back()
    EXPECT_EQ(nav.activeMode(), UiMode::Sequence);
    EXPECT_EQ(nav.depth(), 1u);
}

// Back at a mode's root goes Home (decision 21), and the mode remembers its tab.
TEST_F(ModeNavigationTest, BackAtAModeRootGoesHomeAndTheModeKeepsItsTab) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.selectMode(UiMode::Sequence));
    nav.stepTab(+2);
    nav.push(std::make_shared<Sub>());
    EXPECT_TRUE(nav.back());  // pops the sub-page first
    EXPECT_EQ(nav.activeMode(), UiMode::Sequence);
    EXPECT_EQ(LiveTab(), "Songs");
    EXPECT_TRUE(nav.backAvailable());
    EXPECT_TRUE(nav.back());  // then leaves the mode
    EXPECT_TRUE(nav.isHome());
    EXPECT_EQ(nav.activeMode(), UiMode::None);
    EXPECT_FALSE(nav.back());
    ASSERT_TRUE(nav.selectMode(UiMode::Sequence));
    EXPECT_EQ(LiveTab(), "Songs");
}

TEST_F(ModeNavigationTest, BackRefusedByALockedPageStaysPut) {
    auto& nav = UINavigator::instance();
    Live()->locked = true;
    EXPECT_FALSE(nav.back());
    EXPECT_EQ(nav.activeMode(), UiMode::Play);
    Live()->locked = false;
    EXPECT_TRUE(nav.back());
    EXPECT_TRUE(nav.isHome());
}

// The Back icon: left of the SHIFT chip, inside the header, dimmed only on the main menu
// and working by touch everywhere else: pops a sub-page, or at a mode's root goes Home.
TEST_F(ModeNavigationTest, BackIconSitsLeftOfShiftAndPopsThenGoesHomeByTouch) {
    auto& nav = UINavigator::instance();
    auto* back = nav.backChip();
    ASSERT_NE(back, nullptr);
    lv_obj_update_layout(lv_screen_active());
    EXPECT_EQ(lv_obj_get_x(back), UI_BACK_CHIP_X);
    EXPECT_LT(lv_obj_get_x(back) + lv_obj_get_width(back), UI_SHIFT_CHIP_X);
    EXPECT_LE(lv_obj_get_y(back) + lv_obj_get_height(back), UI_HEADER_HEIGHT);
    // At a mode's root Back has somewhere to go, so it is not dimmed.
    EXPECT_EQ(lv_obj_get_style_opa(back, LV_PART_MAIN), LV_OPA_COVER);

    nav.push(std::make_shared<Sub>());
    Draw();
    EXPECT_EQ(lv_obj_get_style_opa(back, LV_PART_MAIN), LV_OPA_COVER);
    TouchChip(back);
    EXPECT_EQ(nav.depth(), 1u);
    EXPECT_EQ(nav.activeMode(), UiMode::Play);
    EXPECT_EQ(lv_obj_get_style_opa(back, LV_PART_MAIN), LV_OPA_COVER);

    TouchChip(back);  // at the root: Home
    EXPECT_TRUE(nav.isHome());
    EXPECT_EQ(nav.activeMode(), UiMode::None);
    EXPECT_EQ(lv_obj_get_style_opa(back, LV_PART_MAIN), LV_OPA_60);
}

// The Home icon: left of Back, same size, opens the main menu from anywhere.
TEST_F(ModeNavigationTest, HomeIconSitsLeftOfBackAndOpensTheMainMenuByTouch) {
    auto& nav = UINavigator::instance();
    auto* home = nav.homeChip();
    auto* back = nav.backChip();
    ASSERT_NE(home, nullptr);
    lv_obj_update_layout(lv_screen_active());
    EXPECT_EQ(lv_obj_get_x(home), UI_HOME_CHIP_X);
    EXPECT_LT(lv_obj_get_x(home) + lv_obj_get_width(home), lv_obj_get_x(back));
    EXPECT_EQ(lv_obj_get_width(home), lv_obj_get_width(back));
    EXPECT_EQ(lv_obj_get_height(home), lv_obj_get_height(back));
    EXPECT_LE(lv_obj_get_y(home) + lv_obj_get_height(home), UI_HEADER_HEIGHT);
    EXPECT_EQ(lv_obj_get_style_opa(home, LV_PART_MAIN), LV_OPA_COVER);

    // From a sub-page two deep: unwinds them all.
    nav.push(std::make_shared<Sub>());
    nav.push(std::make_shared<Sub>());
    Draw();
    TouchChip(home);
    EXPECT_TRUE(nav.isHome());
    EXPECT_EQ(nav.depth(), 1u);
    EXPECT_EQ(lv_obj_get_style_opa(home, LV_PART_MAIN), LV_OPA_60);
    // Home on Home does nothing.
    TouchChip(home);
    EXPECT_TRUE(nav.isHome());
}

// The meters, the pill and the tab strip all stay clear of the Back and Home icons.
TEST_F(ModeNavigationTest, TheHeaderKeepsTheStripAndMetersClearOfTheBackAndHomeIcons) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.selectMode(UiMode::Voice));  // the longest row: nine tabs
    Draw();
    lv_obj_update_layout(lv_screen_active());
    auto* strip = nav.headerTabs().container();
    EXPECT_LE(lv_obj_get_x(strip) + lv_obj_get_width(strip), UI_HEADER_STATUS_X - UI_HEADER_GAP);
    EXPECT_LT(UI_HEADER_STATUS_X, UI_HOME_CHIP_X);
    // The Track and Voice chips keep their room: the strip clamps rather than crowd them.
    EXPECT_GE(lv_obj_get_x(strip), 0);
    EXPECT_GE(nav.cursorChips().left(), 0);
    EXPECT_LE(nav.cursorChips().left() + 1, lv_obj_get_x(strip) + 1);
}

// A row wider than the room scrolls and keeps the current tab in view.
TEST_F(ModeNavigationTest, ANarrowStripScrollsToKeepTheCurrentTabVisible) {
    auto& nav = UINavigator::instance();
    auto host = std::make_shared<UITabHostPage>("Long", UiMode::None);
    for (int i = 0; i < 9; ++i) {
        const std::string title = "A rather long tab title " + std::to_string(i + 1);
        host->addTab(title.c_str(), [title] { return std::make_shared<Tab>(title); });
    }
    nav.push(host);
    Draw();
    lv_obj_update_layout(lv_screen_active());
    auto& tabs = nav.headerTabs();
    auto* strip = tabs.container();
    ASSERT_TRUE(tabs.scrolling());
    EXPECT_TRUE(lv_obj_has_flag(strip, LV_OBJ_FLAG_SCROLLABLE));
    // Inside the header, clear of the meters, and not wider than the room it was given.
    EXPECT_LE(lv_obj_get_x(strip) + lv_obj_get_width(strip), UI_HEADER_STATUS_X - UI_HEADER_GAP);
    for (int step = 0; step < 8; ++step) {
        ASSERT_TRUE(nav.stepTab(+1));
        Draw();
        lv_obj_update_layout(lv_screen_active());
        int32_t x = 0, y = 0;
        ASSERT_TRUE(tabs.chipCenter(tabs.active(), &x, &y));
        lv_area_t a;
        lv_obj_get_coords(strip, &a);
        EXPECT_GE(x, a.x1) << "tab " << tabs.active();
        EXPECT_LE(x, a.x2) << "tab " << tabs.active();
    }
    // Wrapping back to the first brings it into view again.
    ASSERT_TRUE(nav.stepTab(+1));
    Draw();
    lv_obj_update_layout(lv_screen_active());
    int32_t x = 0, y = 0;
    ASSERT_TRUE(tabs.chipCenter(0, &x, &y));
    lv_area_t a;
    lv_obj_get_coords(strip, &a);
    EXPECT_GE(x, a.x1);
    nav.pop();
}

// EDIT: the tab's own page decides; a mode can give its tabs a default (the Play tabs).
TEST_F(ModeNavigationTest, EditAvailabilityFollowsTheTabAndFallbackIsTheModes) {
    auto& nav = UINavigator::instance();
    EXPECT_FALSE(nav.editAvailable());
    EXPECT_FALSE(nav.pressEdit());
    Live()->editable = true;
    EXPECT_TRUE(nav.editAvailable());
    EXPECT_TRUE(nav.pressEdit());
    EXPECT_EQ(static_cast<Tab*>(Host()->tabPage(0))->edits, 1);
    Live()->editable = false;

    // Play's fallback: EDIT opens the Track's Preset in Preset -> Edit.
    int opened = 0;
    bool has_preset = false;
    auto host = std::make_shared<UITabHostPage>("Play", UiMode::Play);
    host->addTab("Perform", [] { return std::make_shared<Tab>("Perform"); });
    host->setEditFallback([&has_preset] { return has_preset; }, [&opened] { return ++opened > 0; });
    nav.push(host);
    Draw();
    EXPECT_FALSE(nav.editAvailable());
    has_preset = true;
    EXPECT_TRUE(nav.editAvailable());
    EXPECT_TRUE(nav.pressEdit());
    EXPECT_EQ(opened, 1);
    // The tab's own EDIT takes precedence over the mode's.
    static_cast<Tab*>(host->tabPage(0))->editable = true;
    EXPECT_TRUE(nav.pressEdit());
    EXPECT_EQ(opened, 1);
    nav.pop();
}

// openModeTab (the EDIT key's jump): the live host switches tab in place; from elsewhere
// it opens the mode on that tab, dropping sub-pages.
TEST_F(ModeNavigationTest, OpenModeTabSwitchesInPlaceOrOpensTheMode) {
    auto& nav = UINavigator::instance();
    auto* host = Host();
    ASSERT_TRUE(nav.openModeTab(UiMode::Play, modetab::kPlayMixer));
    EXPECT_EQ(Host(), host);
    EXPECT_EQ(LiveTab(), "Mixer");
    ASSERT_TRUE(nav.openModeTab(UiMode::Voice, modetab::kVoiceOsc));
    EXPECT_EQ(nav.activeMode(), UiMode::Voice);
    EXPECT_EQ(LiveTab(), "Osc");
    EXPECT_EQ(nav.headerTabs().active(), static_cast<uint32_t>(modetab::kVoiceOsc));
    nav.push(std::make_shared<Sub>());
    ASSERT_TRUE(nav.openModeTab(UiMode::Voice, modetab::kVoiceTags));
    EXPECT_EQ(nav.depth(), 1u);
    EXPECT_EQ(LiveTab(), "Tags");
    // The console path: the mode's own remembered tab, and a refusal for an unknown mode.
    EXPECT_FALSE(nav.openModeTab(UiMode::None, 0));
    EXPECT_FALSE(nav.selectMode(UiMode::None));
}

// A tab keeps its place when a sub-page it pushed pops: the host re-enters the same tab.
TEST_F(ModeNavigationTest, ThePoppedHostReentersTheSameTab) {
    auto& nav = UINavigator::instance();
    ASSERT_TRUE(nav.selectMode(UiMode::System));
    nav.stepTab(+3);
    EXPECT_EQ(LiveTab(), "MIDI");
    nav.push(std::make_shared<Sub>());
    nav.pop();
    Draw();
    EXPECT_EQ(LiveTab(), "MIDI");
    EXPECT_EQ(nav.headerTabs().active(), static_cast<uint32_t>(modetab::kSystemMidi));
    EXPECT_EQ(nav.headerTabs().count(), static_cast<uint32_t>(modetab::kSystemCount));
}

// The softkeys, context and encoder bindings are the live tab's (the host forwards).
TEST_F(ModeNavigationTest, SoftkeysAndContextBelongToTheLiveTab) {
    auto& nav = UINavigator::instance();
    EXPECT_EQ(nav.active()->getSoftkeys()[1].label, "Perform action");
    nav.stepTab(+1);
    EXPECT_EQ(nav.active()->getSoftkeys()[1].label, "Arp action");
    EXPECT_EQ(nav.softkeyBar()->key(1).label, "Arp action");
}

// No softkey bar slot is ever "Back": Back is the key and the header icon (decision 18).
TEST_F(ModeNavigationTest, TheHostAddsNoBackSoftkey) {
    auto& nav = UINavigator::instance();
    for (const auto& key: nav.active()->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: nav.active()->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// The Track chip is the touch route to the Track picker: a tap pushes what the
// registered factory builds, a second tap while it shows does nothing, BACK pops it,
// and a page that cannot be left refuses it like any push.
TEST_F(ModeNavigationTest, TrackChipOpensTheTrackPickerByTouchOnce) {
    auto& nav = UINavigator::instance();
    int built_pickers = 0;
    nav.setTrackPickerFactory([&built_pickers] {
        ++built_pickers;
        return std::make_shared<Tab>("Choose Track");
    });
    nav.serviceNotices();  // reads the cursor into the chips and places them
    Draw();
    auto* chip = nav.cursorChips().trackChip();
    ASSERT_NE(chip, nullptr);
    ASSERT_TRUE(nav.cursorChips().visible(0));
    EXPECT_TRUE(lv_obj_has_flag(chip, LV_OBJ_FLAG_CLICKABLE));
    TouchChip(chip);
    EXPECT_EQ(nav.depth(), 2u);
    EXPECT_STREQ(nav.active()->name(), "Choose Track");
    EXPECT_EQ(built_pickers, 1);
    TouchChip(chip);  // already showing: nothing
    EXPECT_EQ(nav.depth(), 2u);
    EXPECT_EQ(built_pickers, 1);
    EXPECT_TRUE(nav.back());
    EXPECT_EQ(nav.depth(), 1u);
    Live()->locked = true;
    EXPECT_FALSE(nav.openTrackPicker());
    EXPECT_EQ(nav.depth(), 1u);
    Live()->locked = false;
    EXPECT_TRUE(nav.openTrackPicker());
    EXPECT_EQ(nav.depth(), 2u);
    EXPECT_TRUE(nav.back());
    nav.setTrackPickerFactory(nullptr);
    EXPECT_FALSE(nav.openTrackPicker());
}
