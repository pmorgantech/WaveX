#include <gtest/gtest.h>

#include "ui/input_event.h"
#include "ui/multi_touch_input.h"
#include "ui/panel_key.h"
#include "ui/ui_settings_page.h"
#include "ui_styles.h"
#include "ui_theme.h"

#include <cstdint>
#include <cstring>

namespace {
using wavex_ui::InputEvent;
using wavex_ui::InputType;

uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0, flushes = 0;
uint64_t submittedPixels = 0;
uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* display, const lv_area_t* area, uint8_t*) {
    ++flushes;
    submittedPixels += static_cast<uint64_t>(lv_area_get_width(area)) * lv_area_get_height(area);
    lv_display_flush_ready(display);
}

lv_obj_t* LastChild(lv_obj_t* obj) {
    if (!obj) {
        return nullptr;
    }
    uint32_t n = lv_obj_get_child_count(obj);
    return n ? lv_obj_get_child(obj, n - 1) : nullptr;
}

// Finds a direct child label by its exact text. Used for the Info/chip/
// "COMING SOON" control column, which - unlike Toggle/Segmented/Stepper - is
// not reliably the card's last child: it is built and measured before the
// title (so the title's width can subtract the control's real size), and
// gains a subtitle after itself when the row has one, so its position in the
// child list varies with what else the row draws.
lv_obj_t* FindChildByText(lv_obj_t* obj, const char* text) {
    if (!obj) {
        return nullptr;
    }
    uint32_t n = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t* child = lv_obj_get_child(obj, i);
        if (lv_obj_check_type(child, &lv_label_class) &&
            std::strcmp(lv_label_get_text(child), text) == 0) {
            return child;
        }
    }
    return nullptr;
}

// Row-cards are the only children of the grid with a title label somewhere
// among their children; a Section header (capsLabelCreate) is a bare label
// with no children of its own, so it can never be mistaken for one. The
// title is not always child(0): an Info/chip/"COMING SOON" control is built
// and measured before the title so the title's width can subtract the
// control's real size, so every child is searched rather than assuming a
// fixed position.
lv_obj_t* FindCard(lv_obj_t* list, const char* title) {
    uint32_t n = lv_obj_get_child_count(list);
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t* child = lv_obj_get_child(list, i);
        uint32_t childCount = lv_obj_get_child_count(child);
        if (childCount == 0) {
            continue;
        }
        for (uint32_t j = 0; j < childCount; ++j) {
            lv_obj_t* candidate = lv_obj_get_child(child, j);
            if (lv_obj_check_type(candidate, &lv_label_class) &&
                std::strcmp(lv_label_get_text(candidate), title) == 0) {
                return child;
            }
        }
    }
    return nullptr;
}

class SettingsPageTest : public ::testing::Test {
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
            initialized = true;
        }
        display_ = lv_display_get_default();
        screen_ = lv_obj_create(nullptr);
        lv_screen_load(screen_);
        ASSERT_TRUE(touch_.init(display_));
    }
    void TearDown() override {
        touch_.update(nullptr, 0);
        touch_.deinit();
        lv_obj_delete(screen_);
    }
    void Draw() {
        tick += 50;
        lv_timer_handler();
        lv_refr_now(display_);
    }
    void Settle() {
        for (int i = 0; i < 4; ++i)
            Draw();
        flushes = 0;
    }
    void Tap(lv_obj_t* obj, int32_t dx = 0, int32_t dy = 0) {
        lv_obj_update_layout(obj);
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        wavex_ui::TouchContact c{5, {(a.x1 + a.x2) / 2 + dx, (a.y1 + a.y2) / 2 + dy}};
        touch_.update(&c, 1);
        touch_.update(nullptr, 0);
    }
    lv_display_t* display_ = nullptr;
    lv_obj_t* screen_ = nullptr;
    wavex_ui::MultiTouchInput touch_;
};

}  // namespace

TEST_F(SettingsPageTest, SameSelectionDoesNotRepaintOrResetTouchScroll) {
    wavex_ui::UISettingsPage page("Test");
    page.addSetting("Value", 50, 0, 100, [](int) {});
    for (int i = 0; i < 14; ++i)
        page.addInfo("Status " + std::to_string(i), "Ready");
    page.onEnter(screen_);
    Settle();
    submittedPixels = 0;
    page.onInput(InputEvent{InputType::EncoderClick});
    Draw();
    RecordProperty("same_selection_pixels", std::to_string(submittedPixels));
    EXPECT_EQ(submittedPixels, 0u);

    auto* list = lv_obj_get_child(page.root(), 0);
    lv_obj_scroll_to_y(list, 120, LV_ANIM_OFF);
    Settle();
    const auto scroll = lv_obj_get_scroll_y(list);
    ASSERT_GT(scroll, 0);
    submittedPixels = 0;
    page.onInput(InputEvent{InputType::EncoderClick});
    Draw();
    EXPECT_EQ(lv_obj_get_scroll_y(list), scroll);
    EXPECT_EQ(submittedPixels, 0u);
    page.onExit();
}

TEST_F(SettingsPageTest, LongInfoValueStaysInsideItsColumn) {
    wavex_ui::UISettingsPage page("Test");
    const char* text = "Fixed 5 min; touch/button/encoder wakes";
    page.addInfo("Screen blanking", text);
    page.onEnter(screen_);
    Settle();
    auto* list = lv_obj_get_child(page.root(), 0);
    auto* card = FindCard(list, "Screen blanking");
    ASSERT_NE(card, nullptr);
    // The value is created before the title so its measured width can be
    // reserved. DOT may modify label text, so locate it by child position.
    auto* value = lv_obj_get_child(card, 0);
    auto* title = FindChildByText(card, "Screen blanking");
    ASSERT_NE(title, nullptr);
    lv_area_t valueArea, titleArea, cardArea;
    lv_obj_get_coords(value, &valueArea);
    lv_obj_get_coords(title, &titleArea);
    lv_obj_get_coords(card, &cardArea);
    EXPECT_GT(valueArea.x1, titleArea.x2);
    EXPECT_LT(valueArea.x2, cardArea.x2);
    EXPECT_EQ(lv_obj_get_height(value), lv_font_get_line_height(UI_FONT_MONO_SMALL));
    page.onExit();
}

// One page carrying every row shape the relayout added: a Section header,
// a Segmented override on a 0..1 row, a plain Toggle, a wide-range Stepper,
// a plain-text Info row, a short-uppercase Info row (chip), an actionable
// Info row (button), and an Unimplemented row - built the same way a real
// settings page builds one, straight off addSetting()/addInfo()/
// addUnimplemented().
TEST_F(SettingsPageTest, BuildsTheTwoColumnGridAndPicksControlsByKindAndRange) {
    wavex_ui::UISettingsPage page("Test");

    int modeChanges = 0, lastMode = -1;
    int powerChanges = 0, lastPower = -1;
    int volumeChanges = 0, lastVolume = -1;
    bool jumped = false;

    page.addSection("INPUTS");
    page.addSetting(
        "Mode",
        0,
        0,
        1,
        [&](int v) {
            ++modeChanges;
            lastMode = v;
        },
        [](int v) { return std::string(v ? "Host" : "Device"); });
    page.setSegmented("Mode");
    page.addSetting("Power", 0, 0, 1, [&](int v) {
        ++powerChanges;
        lastPower = v;
    });
    page.addSetting("Volume", 50, 0, 100, [&](int v) {
        ++volumeChanges;
        lastVolume = v;
    });
    page.addInfo("Status", "Ready");
    page.addInfo("Link", "UNAVAILABLE");
    page.addInfo("Jump", "Go");
    page.setAction("Jump", [&] { jumped = true; });
    page.addUnimplemented("Extra", "Not wired yet");
    page.addSection("CLOCK");
    page.addInfo("Note", "fyi text here");

    page.onEnter(screen_);
    Settle();

    // --- Bounded repainting: idle ticks with nothing changed flush nothing.
    for (int i = 0; i < 10; ++i)
        Draw();
    EXPECT_EQ(flushes, 0u);

    lv_obj_t* list = lv_obj_get_child(page.root(), 0);
    ASSERT_NE(list, nullptr);

    // --- Layout: Mode and Power land in the same row's two columns; Volume
    // (the row after them) starts the next row.
    lv_obj_t* modeCard = FindCard(list, "Mode");
    lv_obj_t* powerCard = FindCard(list, "Power");
    lv_obj_t* volumeCard = FindCard(list, "Volume");
    ASSERT_NE(modeCard, nullptr);
    ASSERT_NE(powerCard, nullptr);
    ASSERT_NE(volumeCard, nullptr);
    lv_obj_update_layout(list);
    lv_area_t modeArea, powerArea, volumeArea;
    lv_obj_get_coords(modeCard, &modeArea);
    lv_obj_get_coords(powerCard, &powerArea);
    lv_obj_get_coords(volumeCard, &volumeArea);
    EXPECT_EQ(modeArea.y1, powerArea.y1);
    EXPECT_NE(modeArea.x1, powerArea.x1);
    EXPECT_GT(volumeArea.y1, modeArea.y1);
    EXPECT_EQ(lv_obj_get_height(modeCard), 96);

    // --- Control kind: Mode is a Segmented pair (override on a 0..1 row).
    lv_obj_t* seg = LastChild(modeCard);
    ASSERT_NE(seg, nullptr);
    lv_obj_t* matrix = lv_obj_get_child(seg, 0);
    ASSERT_NE(matrix, nullptr);
    EXPECT_TRUE(lv_obj_check_type(matrix, &lv_buttonmatrix_class));
    EXPECT_TRUE(lv_buttonmatrix_has_button_ctrl(matrix, 0, LV_BUTTONMATRIX_CTRL_CHECKED));

    // --- Control kind: Power is a plain Toggle (0..1, no override).
    lv_obj_t* sw = LastChild(powerCard);
    ASSERT_NE(sw, nullptr);
    EXPECT_TRUE(lv_obj_check_type(sw, &lv_switch_class));
    EXPECT_FALSE(lv_obj_has_state(sw, LV_STATE_CHECKED));

    // --- Control kind: Volume (0..100) is a Stepper showing "%d".
    lv_obj_t* stepperBox = LastChild(volumeCard);
    ASSERT_NE(stepperBox, nullptr);
    EXPECT_EQ(lv_obj_get_child_count(stepperBox), 3u);
    lv_obj_t* stepperValue = lv_obj_get_child(stepperBox, 2);
    EXPECT_STREQ(lv_label_get_text(stepperValue), "50");

    // --- Info: a short, all-caps word draws as a chip (filled pill, micro
    // mono); a longer/mixed-case fact draws as plain right-aligned mono text.
    lv_obj_t* linkValue = FindChildByText(FindCard(list, "Link"), "UNAVAILABLE");
    ASSERT_NE(linkValue, nullptr);
    EXPECT_EQ(lv_obj_get_style_bg_opa(linkValue, LV_PART_MAIN), LV_OPA_COVER);
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(linkValue, LV_PART_MAIN), UI_COLOR_LINE));
    EXPECT_EQ(lv_obj_get_style_text_font(linkValue, LV_PART_MAIN), UI_FONT_MONO_MICRO);

    lv_obj_t* statusValue = FindChildByText(FindCard(list, "Status"), "Ready");
    ASSERT_NE(statusValue, nullptr);
    EXPECT_EQ(lv_obj_get_style_text_font(statusValue, LV_PART_MAIN), UI_FONT_MONO_SMALL);

    // --- Info + action: an actionable Info row reads as a small accent
    // button and fires on tap.
    lv_obj_t* jumpValue = FindChildByText(FindCard(list, "Jump"), "Go");
    ASSERT_NE(jumpValue, nullptr);
    EXPECT_TRUE(lv_obj_has_flag(jumpValue, LV_OBJ_FLAG_CLICKABLE));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_text_color(jumpValue, LV_PART_MAIN), UI_COLOR_ACCENT));
    Tap(jumpValue);
    EXPECT_TRUE(jumped);

    // --- Unimplemented: the whole card is dimmed and always reads "COMING
    // SOON" in the control column; the reason moves to the subtitle.
    lv_obj_t* extraCard = FindCard(list, "Extra");
    ASSERT_NE(extraCard, nullptr);
    // Dim colours keep the card opaque: no intermediate transparency layer.
    EXPECT_EQ(lv_obj_get_style_opa(extraCard, LV_PART_MAIN), LV_OPA_COVER);
    auto* extraTitle = FindChildByText(extraCard, "Extra");
    ASSERT_NE(extraTitle, nullptr);
    const auto dimTitle = lv_obj_get_style_text_color(extraTitle, LV_PART_MAIN);
    EXPECT_LT(lv_color_luminance(dimTitle), lv_color_luminance(UI_COLOR_FG));
    EXPECT_GT(lv_color_luminance(dimTitle), lv_color_luminance(UI_COLOR_CARD));
    lv_obj_t* extraChip = FindChildByText(extraCard, "COMING SOON");
    EXPECT_NE(extraChip, nullptr);
    lv_obj_t* extraSubtitle = FindChildByText(extraCard, "Not wired yet");
    EXPECT_NE(extraSubtitle, nullptr);

    // --- Touch drives the same updateSetting()/onChange path as the
    // encoder, and the setter draws the confirmed value.
    Tap(matrix, 90);  // right half of the 2-segment well: picks "Host" (index 1)
    EXPECT_EQ(modeChanges, 1);
    EXPECT_EQ(lastMode, 1);
    EXPECT_TRUE(lv_buttonmatrix_has_button_ctrl(matrix, 1, LV_BUTTONMATRIX_CTRL_CHECKED));

    Tap(sw);
    EXPECT_EQ(powerChanges, 1);
    EXPECT_EQ(lastPower, 1);
    EXPECT_TRUE(lv_obj_has_state(sw, LV_STATE_CHECKED));

    lv_obj_t* plus = lv_obj_get_child(stepperBox, 1);
    Tap(plus);
    EXPECT_EQ(volumeChanges, 1);
    EXPECT_EQ(lastVolume, 51);
    EXPECT_STREQ(lv_label_get_text(stepperValue), "51");

    // --- Repeating the same confirmed state after a real change draws
    // nothing further: only the touched objects invalidated, not the grid.
    Draw();
    flushes = 0;
    for (int i = 0; i < 5; ++i)
        Draw();
    EXPECT_EQ(flushes, 0u);
}

// Encoder selection must skip every non-editable row - two Section headers,
// three Info rows (one a chip, one actionable) and an Unimplemented row -
// landing only on Mode, Power and Volume, in that order, wrapping around.
TEST_F(SettingsPageTest, EncoderSelectionSkipsNonEditableRowsAndWraps) {
    wavex_ui::UISettingsPage page("Test");
    int modeChanges = 0, lastMode = -1;
    int powerChanges = 0;
    int volumeChanges = 0;

    page.addSection("INPUTS");
    page.addSetting("Mode", 0, 0, 1, [&](int v) {
        ++modeChanges;
        lastMode = v;
    });
    page.addSetting("Power", 0, 0, 1, [&](int) { ++powerChanges; });
    page.addSetting("Volume", 50, 0, 100, [&](int) { ++volumeChanges; });
    page.addInfo("Status", "Ready");
    page.addInfo("Link", "UNAVAILABLE");
    page.addInfo("Jump", "Go");
    page.addUnimplemented("Extra", "Not wired yet");
    page.addSection("CLOCK");
    page.addInfo("Note", "fyi text here");

    page.onEnter(screen_);
    Settle();

    // onEnter lands on the first editable row (Mode), skipping the Section. NAV_B changes it
    // with no edit mode; NAV_A only moves.
    page.onInput(InputEvent{InputType::EncoderUp});
    EXPECT_EQ(modeChanges, 1);
    EXPECT_EQ(lastMode, 1);
    EXPECT_EQ(powerChanges, 0);
    EXPECT_EQ(volumeChanges, 0);

    // Mode -> Power (adjacent, no skip needed) -> Volume.
    page.onInput(InputEvent{InputType::EncoderRight});
    EXPECT_EQ(modeChanges, 1);
    page.onInput(InputEvent{InputType::EncoderUp});
    EXPECT_EQ(powerChanges, 1);
    page.onInput(InputEvent{InputType::EncoderRight});
    page.onInput(InputEvent{InputType::EncoderUp});
    EXPECT_EQ(volumeChanges, 1);

    // From Volume, the next EncoderRight has to cross Status/Link/Jump/
    // Extra/the CLOCK section/Note/the INPUTS section to land back on Mode.
    page.onInput(InputEvent{InputType::EncoderRight});
    page.onInput(InputEvent{InputType::EncoderDown});  // 1 -> 0: a real change
    EXPECT_EQ(modeChanges, 2);
    EXPECT_EQ(lastMode, 0);
    EXPECT_EQ(powerChanges, 1);
    EXPECT_EQ(volumeChanges, 1);

    // NAV_A to the left walks back, one row per event.
    page.onInput(InputEvent{InputType::EncoderLeft});
    page.onInput(InputEvent{InputType::EncoderUp});  // Volume 51
    EXPECT_EQ(volumeChanges, 2);
}

// A push flips a two-value row and does nothing to a wider one; either encoder's push counts.
TEST_F(SettingsPageTest, PushFlipsATwoValueRowAndRunsAnActionRow) {
    wavex_ui::UISettingsPage page("Test");
    int powerChanges = 0, lastPower = -1, volumeChanges = 0;
    bool jumped = false;
    page.addSetting("Power", 0, 0, 1, [&](int v) {
        ++powerChanges;
        lastPower = v;
    });
    page.addSetting("Volume", 50, 0, 100, [&](int) { ++volumeChanges; });
    page.addInfo("Jump", "Go");
    page.setAction("Jump", [&] { jumped = true; });
    page.onEnter(screen_);
    Settle();
    page.onInput(InputEvent{InputType::EncoderClick});
    EXPECT_EQ(powerChanges, 1);
    EXPECT_EQ(lastPower, 1);
    InputEvent nav_b_push{InputType::ButtonPress};
    nav_b_push.source_id = static_cast<uint8_t>(wavex_ui::PanelKey::NavBPush);
    page.onInput(nav_b_push);
    EXPECT_EQ(lastPower, 0);
    page.onInput(InputEvent{InputType::EncoderRight});  // Volume
    page.onInput(InputEvent{InputType::EncoderClick});
    EXPECT_EQ(volumeChanges, 0);
    page.onInput(InputEvent{InputType::EncoderRight});  // Jump: an action row is selectable
    EXPECT_FALSE(jumped);
    page.onInput(InputEvent{InputType::EncoderClick});
    EXPECT_TRUE(jumped);
    page.onExit();
}

// The System tabs built on the settings engine have no Back softkey (decision 18) and, with no
// edit mode, no softkeys of their own: the encoders walk and change, subclasses add Save keys.
TEST_F(SettingsPageTest, NoBackSoftkeyAndNoEditKey) {
    wavex_ui::UISettingsPage page("Test");
    page.addSetting("Mode", 0, 0, 1, [](int) {});
    page.onEnter(screen_);
    Settle();
    for (const auto& key: page.getSoftkeys()) {
        EXPECT_TRUE(key.label.empty());
        EXPECT_NE(key.label, "Edit");
        EXPECT_NE(key.label, "Done");
    }
    for (const auto& key: page.getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
    page.onExit();
}
