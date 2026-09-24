#include <gtest/gtest.h>

#include "ui/multi_touch_input.h"
#include "ui_controls.h"
#include "ui_theme.h"

#include <cstdint>

namespace {
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0, flushes = 0;
uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    ++flushes;
    lv_display_flush_ready(display);
}
class ControlsTest : public ::testing::Test {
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
        wavex_ui::TouchContact c{3, {(a.x1 + a.x2) / 2 + dx, (a.y1 + a.y2) / 2 + dy}};
        touch_.update(&c, 1);
        touch_.update(nullptr, 0);
    }
    lv_display_t* display_ = nullptr;
    lv_obj_t* screen_ = nullptr;
    wavex_ui::MultiTouchInput touch_;
};
}  // namespace

TEST_F(ControlsTest, SegmentedReportsPressesAndDrawsOnlyConfirmedChanges) {
    static const char* const labels[] = {"Poly", "Mono", "Legato"};
    auto seg = wavex_ui::segmentedCreate(screen_, 20, 20, 600, UI_CONTROL_HEIGHT, labels, 3);
    int picked = -1;
    wavex_ui::segmentedSetOnSelect(seg, [&](int i) { picked = i; });
    wavex_ui::segmentedSetChecked(seg, 1);
    Settle();
    EXPECT_EQ(wavex_ui::segmentedChecked(seg), 1);
    for (int i = 0; i < 5; ++i)
        wavex_ui::segmentedSetChecked(seg, 1);
    Draw();
    EXPECT_EQ(flushes, 0u);
    wavex_ui::segmentedSetChecked(seg, 2);
    Draw();
    EXPECT_GT(flushes, 0u);
    EXPECT_TRUE(lv_buttonmatrix_has_button_ctrl(seg.matrix, 2, LV_BUTTONMATRIX_CTRL_CHECKED));
    EXPECT_FALSE(lv_buttonmatrix_has_button_ctrl(seg.matrix, 1, LV_BUTTONMATRIX_CTRL_CHECKED));
    // A press on the first third reports 0 and checks nothing by itself.
    Tap(seg.matrix, -200);
    EXPECT_EQ(picked, 0);
    EXPECT_EQ(wavex_ui::segmentedChecked(seg), 2);
    wavex_ui::segmentedSetEnabled(seg, false);
    EXPECT_TRUE(lv_obj_has_state(seg.matrix, LV_STATE_DISABLED));
}

TEST_F(ControlsTest, ToggleReportsTheRequestedStateAndSetterRevertsRefusedEdits) {
    auto toggle = wavex_ui::toggleCreate(screen_, 20, 100);
    int requested = -1;
    wavex_ui::toggleSetOnChange(toggle, [&](bool on) { requested = on ? 1 : 0; });
    wavex_ui::toggleSet(toggle, true);
    Settle();
    for (int i = 0; i < 5; ++i)
        wavex_ui::toggleSet(toggle, true);
    Draw();
    EXPECT_EQ(flushes, 0u);
    Tap(toggle.sw);
    EXPECT_EQ(requested, 0);
    EXPECT_FALSE(wavex_ui::toggleGet(toggle));
    wavex_ui::toggleSet(toggle, true);  // the backend refused: confirmed value wins
    EXPECT_TRUE(wavex_ui::toggleGet(toggle));
    EXPECT_EQ(lv_obj_get_width(toggle.sw), UI_TOGGLE_WIDTH);
}

TEST_F(ControlsTest, StepperStepsAndCycleAdvances) {
    auto stepper = wavex_ui::stepperCreate(screen_, 20, 200, 260, UI_CONTROL_HEIGHT);
    int steps = 0;
    wavex_ui::stepperSetOnStep(stepper, [&](int d) { steps += d; });
    wavex_ui::stepperSetValue(stepper, "Ch 1");
    Settle();
    wavex_ui::stepperSetValue(stepper, "Ch 1");
    Draw();
    EXPECT_EQ(flushes, 0u);
    Tap(stepper.plus);
    Tap(stepper.plus);
    Tap(stepper.minus);
    EXPECT_EQ(steps, 1);
    wavex_ui::stepperSetEnabled(stepper, false);
    Tap(stepper.plus);
    EXPECT_EQ(steps, 1);

    auto cycle = wavex_ui::cycleCreate(screen_, 20, 300, 260, UI_CONTROL_HEIGHT + 12, 5);
    int advances = 0;
    wavex_ui::cycleSetOnAdvance(cycle, [&] { ++advances; });
    wavex_ui::cycleSet(cycle, 2, "Manual");
    Settle();
    wavex_ui::cycleSet(cycle, 2, "Manual");
    Draw();
    EXPECT_EQ(flushes, 0u);
    EXPECT_TRUE(lv_obj_has_state(cycle.dots[2], LV_STATE_CHECKED));
    EXPECT_FALSE(lv_obj_has_state(cycle.dots[1], LV_STATE_CHECKED));
    Tap(cycle.box);
    EXPECT_EQ(advances, 1);
    wavex_ui::cycleSet(cycle, 3, "Auto");
    EXPECT_TRUE(lv_obj_has_state(cycle.dots[3], LV_STATE_CHECKED));
    EXPECT_FALSE(lv_obj_has_state(cycle.dots[2], LV_STATE_CHECKED));
}

TEST_F(ControlsTest, CardFocusAndBadgeAreStateFlips) {
    auto* card = wavex_ui::cardCreate(screen_, 20, 400, 300, 150);
    auto* badge = wavex_ui::badgeCreate(card, "E1", 12, 12);
    wavex_ui::capsLabelCreate(card, "MIDI INPUT", 16, 12);
    Settle();
    EXPECT_EQ(lv_obj_get_style_border_width(card, LV_PART_MAIN), UI_BORDER_WIDTH);
    wavex_ui::cardSetFocus(card, true);
    wavex_ui::badgeSetActive(badge, true);
    Draw();
    EXPECT_GT(flushes, 0u);
    EXPECT_EQ(lv_obj_get_style_border_width(card, LV_PART_MAIN), UI_BORDER_WIDTH_FOCUS);
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(badge, LV_PART_MAIN), UI_COLOR_ACCENT));
    flushes = 0;
    wavex_ui::cardSetFocus(card, true);
    wavex_ui::badgeSetActive(badge, true);
    Draw();
    EXPECT_EQ(flushes, 0u);
}
