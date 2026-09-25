#include <gtest/gtest.h>

#include "ui/ui_navigator.h"
#include "ui/ui_softkey_bar.h"
#include "ui_theme.h"

#include <cstdint>

// The widget owns scheduling; navigation itself is covered by two-board HIL.
namespace wavex_ui {
void UINavigator::notifySoftkeyUsed() {}
}  // namespace wavex_ui

namespace {
uint16_t framebuffer[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick_ms = 0;
uint32_t flushes = 0;
uint32_t Tick() {
    return tick_ms;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    ++flushes;
    lv_display_flush_ready(display);
}
lv_display_t* Display() {
    static lv_display_t* display = nullptr;
    if (!display) {
        lv_init();
        lv_tick_set_cb(Tick);
        display = lv_display_create(UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
        lv_display_set_buffers(
            display, framebuffer, nullptr, sizeof(framebuffer), LV_DISPLAY_RENDER_MODE_DIRECT);
        lv_display_set_flush_cb(display, Flush);
    }
    return display;
}
class SoftkeyBarRenderTest : public ::testing::Test {
   protected:
    void SetUp() override {
        display_ = Display();
        screen_ = lv_obj_create(nullptr);
        lv_screen_load(screen_);
        bar_.create(screen_);
    }
    void TearDown() override {
        bar_.cancelPending();
        lv_obj_delete(screen_);
    }
    void Draw() {
        tick_ms += 100;
        lv_timer_handler();
        lv_refr_now(display_);
    }
    void Settle() {
        for (int i = 0; i < 4; ++i)
            Draw();
    }
    lv_obj_t* Button(int index) { return lv_obj_get_child(bar_.container(), index); }
    lv_display_t* display_ = nullptr;
    lv_obj_t* screen_ = nullptr;
    wavex_ui::SoftkeyBar bar_;
};
}  // namespace

TEST_F(SoftkeyBarRenderTest, IdenticalAppearanceDoesNotRedrawButReplacesItsAction) {
    int old_calls = 0, new_calls = 0;
    std::array<wavex_ui::Softkey, wavex_ui::NUM_SOFTKEYS> keys{};
    keys[0] = {"Run", [&] { ++old_calls; }};
    bar_.setSoftkeys(keys);
    Settle();
    flushes = 0;
    keys[0].onPress = [&] { ++new_calls; };
    keys[0].why = "Current action";
    keys[0].active = true;  // LED-only metadata must survive visual deduplication.
    for (int i = 0; i < 10; ++i)
        bar_.setSoftkeys(keys);
    Draw();
    EXPECT_EQ(flushes, 0u);
    EXPECT_STREQ(bar_.key(0).why.c_str(), "Current action");
    EXPECT_TRUE(bar_.key(0).active);
    ASSERT_TRUE(bar_.press(0));
    Draw();
    EXPECT_EQ(old_calls, 0);
    EXPECT_EQ(new_calls, 1);
}

TEST_F(SoftkeyBarRenderTest, PageTransitionReusesBarAndOnlyRedrawsChangedKeys) {
    int calls = 0;
    std::array<wavex_ui::Softkey, wavex_ui::NUM_SOFTKEYS> keys{};
    keys[0] = {"Back", [] {}};
    keys[1] = {"Open", [] {}};
    bar_.setSoftkeys(keys);
    Settle();

    lv_obj_t* original = bar_.container();
    flushes = 0;
    bar_.create(screen_);
    keys[1].onPress = [&] { ++calls; };
    bar_.setSoftkeys(keys);
    Draw();
    EXPECT_EQ(bar_.container(), original);
    EXPECT_EQ(flushes, 0u);
    ASSERT_TRUE(bar_.press(1));
    Draw();
    EXPECT_EQ(calls, 1);

    flushes = 0;
    keys[1].label = "Save";
    bar_.create(screen_);
    bar_.setSoftkeys(keys);
    Draw();
    EXPECT_EQ(bar_.container(), original);
    EXPECT_GT(flushes, 0u);
    EXPECT_STREQ(lv_label_get_text(lv_obj_get_child(Button(1), 0)), "Save");
}

TEST_F(SoftkeyBarRenderTest, EmptyDisabledAndRecreatedSlotsKeepCorrectInteraction) {
    std::array<wavex_ui::Softkey, wavex_ui::NUM_SOFTKEYS> keys{};
    bar_.setSoftkeys(keys);
    EXPECT_FALSE(bar_.press(0));
    EXPECT_FALSE(lv_obj_has_flag(Button(0), LV_OBJ_FLAG_CLICKABLE));
    // Empty: a ghost outline, no fill.
    EXPECT_EQ(lv_obj_get_style_bg_opa(Button(0), LV_PART_MAIN), LV_OPA_TRANSP);
    EXPECT_EQ(lv_obj_get_style_border_width(Button(0), LV_PART_MAIN), UI_BORDER_WIDTH);
    keys[0] = {"Run", [] {}, false, "Unavailable"};
    bar_.setSoftkeys(keys);
    EXPECT_FALSE(bar_.press(0));
    bar_.create(screen_);
    bar_.setSoftkeys(keys);
    EXPECT_FALSE(lv_obj_has_flag(Button(0), LV_OBJ_FLAG_CLICKABLE));
    keys[0].enabled = true;
    bar_.setSoftkeys(keys);
    EXPECT_TRUE(lv_obj_has_flag(Button(0), LV_OBJ_FLAG_CLICKABLE));
    EXPECT_EQ(lv_obj_get_style_bg_opa(Button(0), LV_PART_MAIN), LV_OPA_COVER);
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(Button(0), LV_PART_MAIN), UI_COLOR_CARD_ALT));
    EXPECT_TRUE(bar_.press(0));
    Draw();
}

TEST_F(SoftkeyBarRenderTest, RolesDrawDistinctCardsAndEmptySlotsGhost) {
    std::array<wavex_ui::Softkey, wavex_ui::NUM_SOFTKEYS> keys{};
    keys[0] = {"Back", [] {}};
    keys[1] = {"Load", [] {}};
    keys[1].role = wavex_ui::SoftkeyRole::Primary;
    keys[2] = {"Delete", [] {}};
    keys[2].role = wavex_ui::SoftkeyRole::Destructive;
    keys[3] = {"Apply", [] {}, false, "No edits"};
    bar_.setSoftkeys(keys);
    Settle();
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(Button(0), LV_PART_MAIN), UI_COLOR_CARD_ALT));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_text_color(Button(0), LV_PART_MAIN), UI_COLOR_FG));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(Button(1), LV_PART_MAIN), UI_COLOR_ACCENT));
    EXPECT_TRUE(
        lv_color_eq(lv_obj_get_style_text_color(Button(1), LV_PART_MAIN), UI_COLOR_ACCENT_FG));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_text_color(Button(2), LV_PART_MAIN), UI_COLOR_ERR));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_text_color(Button(3), LV_PART_MAIN), UI_COLOR_DIMMER));
    EXPECT_FALSE(lv_obj_has_flag(Button(3), LV_OBJ_FLAG_CLICKABLE));
    // Empty: an outline on the bar, not a card.
    EXPECT_EQ(lv_obj_get_style_bg_opa(Button(4), LV_PART_MAIN), LV_OPA_TRANSP);
    EXPECT_EQ(lv_obj_get_style_border_width(Button(4), LV_PART_MAIN), UI_BORDER_WIDTH);
    EXPECT_FALSE(lv_obj_has_flag(Button(4), LV_OBJ_FLAG_CLICKABLE));
    // The label inherits its face from the card: one style swap relooks a slot.
    EXPECT_EQ(lv_obj_get_style_text_font(lv_obj_get_child(Button(1), 0), LV_PART_MAIN),
              UI_FONT_SOFTKEY);
    // Every card keeps its slot and width whatever its role.
    lv_obj_update_layout(bar_.container());
    const int32_t w = lv_obj_get_width(Button(0));
    for (int i = 1; i < wavex_ui::NUM_SOFTKEYS; ++i)
        EXPECT_EQ(lv_obj_get_width(Button(i)), w);
    // Changing only a role redraws; repeating it does not.
    flushes = 0;
    keys[0].role = wavex_ui::SoftkeyRole::Primary;
    bar_.setSoftkeys(keys);
    Draw();
    EXPECT_GT(flushes, 0u);
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(Button(0), LV_PART_MAIN), UI_COLOR_ACCENT));
    flushes = 0;
    bar_.setSoftkeys(keys);
    Draw();
    EXPECT_EQ(flushes, 0u);
    // The shifted row tints every live key regardless of role.
    bar_.setSoftkeys(keys, true);
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(Button(1), LV_PART_MAIN), UI_COLOR_SHIFT));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_text_color(Button(3), LV_PART_MAIN), UI_COLOR_DIMMER));
}
