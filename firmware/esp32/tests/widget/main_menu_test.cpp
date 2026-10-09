#include <gtest/gtest.h>

#include "ui/current_track.h"
#include "ui/ui_menu_page.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace wavex_ui {
// ui_navigator.cpp (WAVEX_CHROME_SOURCES) calls this to build the header's
// meter/CPU strip; every other page test stubs it the same way rather than
// linking the real ui_status_strip.cpp, which is not this page's concern.
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui

namespace {
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0, flushes = 0;
uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    ++flushes;
    lv_display_flush_ready(d);
}

// The grid this page draws: UI_PAGE_PAD insets, UI_GUTTER_WIDE gaps, 4x2
// cards filling the content area - independently recomputed here (not
// reaching into ui_menu_page.cpp's anonymous namespace) so the test actually
// pins the layout rather than restating the production formula.
constexpr int kCols = 4;
constexpr int kRows = 2;
constexpr int kCardW = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - (kCols - 1) * UI_GUTTER_WIDE) / kCols;
constexpr int kCardH = (UI_CONTENT_HEIGHT - 2 * UI_PAGE_PAD - (kRows - 1) * UI_GUTTER_WIDE) / kRows;
int ColX(int col) {
    return UI_PAGE_PAD + col * (kCardW + UI_GUTTER_WIDE);
}
int RowY(int row) {
    return UI_PAGE_PAD + row * (kCardH + UI_GUTTER_WIDE);
}

class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Test root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};

// Test-controlled context/health so the page's once-a-second callbacks can be
// driven without a real backend.
struct Fixture {
    std::string voice_ctx = "T1 / Kit";
    std::string sample_ctx = "2 resident";
    std::string diag_ctx = "link OK";
    bool diag_ok = true;
    std::array<int, 8> activated{};
};

class MainMenuTest : public ::testing::Test {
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
            wavex_ui::UINavigator::instance().push(std::make_shared<EmptyPage>());
            initialized = true;
        }
        wavex_ui::setCurrentTrack(0);
        fx_ = Fixture{};
        page_ = std::make_shared<wavex_ui::UIMenuPage>("Main Menu");

        // Eight items exercising every combination the brief calls for: a
        // bare item, purpose-only, purpose+context, and purpose+context+ok
        // (the health dot) - each optionally carrying a corner hint.
        page_->addItem(
            "Project", "Tracks / Voices / MIDI", {}, {}, [this]() { fx_.activated[0]++; });
        page_->addItem(
            "Mixer", "Level / Pan / Mute", {}, {}, [this]() { fx_.activated[1]++; }, "MIXER");
        page_->addItem(
            "Voice",
            "Sample / Env / Amp",
            [this]() { return fx_.voice_ctx; },
            {},
            [this]() { fx_.activated[2]++; },
            "VOICE");
        page_->addItem(
            "Play",
            "Pads / Keys",
            [this]() { return std::string("Track 1"); },
            {},
            [this]() { fx_.activated[3]++; },
            "PLAY");
        page_->addItem(
            "Sequencer", "Steps / Tempo / Swing", {}, {}, [this]() { fx_.activated[4]++; });
        page_->addItem(
            "Sample",
            "Manage / Browse / Edit",
            [this]() { return fx_.sample_ctx; },
            {},
            [this]() { fx_.activated[5]++; },
            "SAMPLE");
        page_->addItem(
            "Settings",
            "Display / Storage / MIDI",
            {},
            {},
            [this]() { fx_.activated[6]++; },
            "SETTINGS");
        page_->addItem(
            "Diagnostics",
            "ESP32 / Daisy / Audio",
            [this]() { return fx_.diag_ctx; },
            [this]() { return fx_.diag_ok; },
            [this]() { fx_.activated[7]++; });

        wavex_ui::UINavigator::instance().push(page_);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(int count = 21) {
        for (int i = 0; i < count; ++i) {
            tick += 50;
            lv_timer_handler();
            lv_refr_now(nullptr);
        }
    }
    lv_obj_t* Card(int index) { return lv_obj_get_child(page_->root(), index); }
    std::string StateLine() {
        char out[192] = {};
        page_->consoleState(out, sizeof(out), 0);
        return std::string(out);
    }
    Fixture fx_;
    std::shared_ptr<wavex_ui::UIMenuPage> page_;
};
}  // namespace

TEST_F(MainMenuTest, LayoutIsFourByTwoGridOfEightCardsFillingTheContentArea) {
    lv_obj_update_layout(page_->root());
    ASSERT_EQ(lv_obj_get_child_count(page_->root()), 8u);
    for (int i = 0; i < 8; ++i) {
        lv_obj_t* card = Card(i);
        const int col = i % kCols;
        const int row = i / kCols;
        EXPECT_EQ(lv_obj_get_x(card), ColX(col)) << "card " << i;
        EXPECT_EQ(lv_obj_get_y(card), RowY(row)) << "card " << i;
        EXPECT_EQ(lv_obj_get_width(card), kCardW) << "card " << i;
        EXPECT_EQ(lv_obj_get_height(card), kCardH) << "card " << i;
        // Chip is always the first child, carrying the "01".."08" number.
        lv_obj_t* chip = lv_obj_get_child(card, 0);
        lv_obj_t* chip_label = lv_obj_get_child(chip, 0);
        char expected[4];
        std::snprintf(expected, sizeof(expected), "%02u", static_cast<unsigned>(i + 1));
        EXPECT_STREQ(lv_label_get_text(chip_label), expected);
    }
}

TEST_F(MainMenuTest, SelectedCardIsAccentFilledAndFocusedOthersAreLineFilledUnfocused) {
    lv_obj_t* selected_card = Card(0);
    lv_obj_t* other_card = Card(1);
    EXPECT_TRUE(lv_obj_has_state(selected_card, LV_STATE_CHECKED));
    EXPECT_FALSE(lv_obj_has_state(other_card, LV_STATE_CHECKED));

    lv_obj_t* selected_chip = lv_obj_get_child(selected_card, 0);
    lv_obj_t* other_chip = lv_obj_get_child(other_card, 0);
    EXPECT_TRUE(
        lv_color_eq(lv_obj_get_style_bg_color(selected_chip, LV_PART_MAIN), UI_COLOR_ACCENT));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(other_chip, LV_PART_MAIN), UI_COLOR_LINE));
}

TEST_F(MainMenuTest, MovingSelectionRestylesExactlyTwoCardsInReadingOrder) {
    std::array<lv_obj_t*, 8> cards{};
    for (int i = 0; i < 8; ++i)
        cards[i] = Card(i);

    auto checkedMask = [&]() {
        std::array<bool, 8> mask{};
        for (int i = 0; i < 8; ++i)
            mask[i] = lv_obj_has_state(cards[i], LV_STATE_CHECKED);
        return mask;
    };

    const auto before = checkedMask();
    wavex_ui::InputEvent right{wavex_ui::InputType::EncoderRight};
    page_->onInput(right);
    const auto after = checkedMask();

    int changed = 0;
    for (int i = 0; i < 8; ++i)
        if (before[i] != after[i])
            ++changed;
    EXPECT_EQ(changed, 2);
    EXPECT_FALSE(after[0]);
    EXPECT_TRUE(after[1]);
    // No rebuild: the grid still has exactly the eight cards it started with,
    // and they are the same objects (moveSelection restyles in place).
    EXPECT_EQ(lv_obj_get_child_count(page_->root()), 8u);
    for (int i = 0; i < 8; ++i)
        EXPECT_EQ(Card(i), cards[i]);

    // Wraps in reading order: seven more EncoderRight presses return to card 0.
    for (int i = 0; i < 7; ++i)
        page_->onInput(right);
    EXPECT_TRUE(lv_obj_has_state(cards[0], LV_STATE_CHECKED));

    wavex_ui::InputEvent left{wavex_ui::InputType::EncoderLeft};
    page_->onInput(left);
    EXPECT_TRUE(lv_obj_has_state(cards[7], LV_STATE_CHECKED));
}

TEST_F(MainMenuTest, ClickAndEncoderClickBothActivateTheTargetedCard) {
    Advance(1);
    lv_obj_send_event(Card(3), LV_EVENT_SHORT_CLICKED, nullptr);
    Advance(1);  // the lv_async_call deferral
    EXPECT_EQ(fx_.activated[3], 1);
    EXPECT_NE(StateLine().find("selidx=3"), std::string::npos);

    wavex_ui::InputEvent click{wavex_ui::InputType::EncoderClick};
    page_->onInput(click);
    EXPECT_EQ(fx_.activated[3], 2);
}

TEST_F(MainMenuTest, UnchangedContextAndHealthDoNotRedrawButAChangeDoes) {
    Advance();  // settle initial layout + first context poll
    flushes = 0;
    Advance();
    EXPECT_EQ(flushes, 0u) << "identical context/ok snapshots must not invalidate a card";

    fx_.diag_ctx = "link down";
    fx_.diag_ok = false;
    Advance();
    EXPECT_GT(flushes, 0u) << "a real context/health change must still redraw";
}

TEST_F(MainMenuTest, ContextLineTracksCurrentTrackAndSoftkeysDefaultToBackAndSelect) {
    EXPECT_STREQ(page_->contextLine(), "Track 1");
    wavex_ui::setCurrentTrack(2);
    page_->onTrackChanged();
    EXPECT_STREQ(page_->contextLine(), "Track 3");

    // EmptyPage sits below this page on the stack, so canPop() is true here -
    // a submenu (unlike the root menu) does get a Back key.
    auto keys = page_->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Back");
    EXPECT_EQ(keys[1].label, "Select");
}

TEST_F(MainMenuTest, ConsoleStateReportsItemsSelectionAndLabelUnchanged) {
    const std::string state = StateLine();
    EXPECT_NE(state.find(" items=8"), std::string::npos) << state;
    EXPECT_NE(state.find(" selidx=0"), std::string::npos) << state;
    EXPECT_NE(state.find(" sel=Project"), std::string::npos) << state;
}

// A blocked card (the Edit hub's, while the cursor is empty) is dimmed, says why in place
// of its context line and ignores activation; it opens again once the reason clears.
TEST_F(MainMenuTest, BlockedCardShowsItsReasonIsDimmedAndRefusesActivation) {
    bool blocked = true;
    int opened = 0;
    auto page = std::make_shared<wavex_ui::UIMenuPage>("Edit hub");
    page->addItem(
        "Voice",
        "Sound",
        [] { return std::string("Voice: V3 Kick"); },
        {},
        [&opened]() { ++opened; },
        "",
        [&blocked]() { return blocked ? std::string("No Voice selected") : std::string(); });
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::UINavigator::instance().push(page);
    page_ = page;
    Advance();

    auto contextText = [&]() {
        lv_obj_t* card = Card(0);
        std::string last;
        for (uint32_t i = 0; i < lv_obj_get_child_count(card); ++i) {
            lv_obj_t* child = lv_obj_get_child(card, static_cast<int32_t>(i));
            if (lv_obj_check_type(child, &lv_label_class))
                last = lv_label_get_text(child);
        }
        return last;
    };
    EXPECT_TRUE(lv_obj_has_state(Card(0), LV_STATE_DISABLED));
    EXPECT_EQ(lv_obj_get_style_opa(Card(0), LV_PART_MAIN), LV_OPA_50);
    EXPECT_EQ(contextText(), "No Voice selected");
    EXPECT_NE(StateLine().find("selblocked=1"), std::string::npos) << StateLine();

    wavex_ui::InputEvent click{wavex_ui::InputType::EncoderClick};
    page_->onInput(click);
    EXPECT_EQ(opened, 0);

    blocked = false;
    Advance();
    EXPECT_FALSE(lv_obj_has_state(Card(0), LV_STATE_DISABLED));
    EXPECT_EQ(lv_obj_get_style_opa(Card(0), LV_PART_MAIN), LV_OPA_COVER);
    EXPECT_EQ(contextText(), "Voice: V3 Kick");
    page_->onInput(click);
    EXPECT_EQ(opened, 1);
}
