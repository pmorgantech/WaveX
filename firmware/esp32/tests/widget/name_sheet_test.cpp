#include <gtest/gtest.h>

#include "ui/multi_touch_input.h"
#include "ui_name_sheet.h"
#include "ui_theme.h"

#include <cstring>
#include <string>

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
class NameSheetTest : public ::testing::Test {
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
        root_ = lv_obj_create(screen_);
        lv_obj_remove_style_all(root_);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        lv_obj_set_pos(root_, 0, UI_CONTENT_TOP);
    }
    void TearDown() override { lv_obj_delete(screen_); }
    void Draw() {
        tick += 50;
        lv_timer_handler();
        lv_refr_now(display_);
    }
    lv_display_t* display_ = nullptr;
    lv_obj_t* screen_ = nullptr;
    lv_obj_t* root_ = nullptr;
};
}  // namespace

TEST_F(NameSheetTest, ConfirmDeliversTheTextAfterTheKeyEventAndSurvivesClosingInside) {
    wavex_ui::NameSheet sheet;
    std::string confirmed;
    int cancelled = 0;
    wavex_ui::NameSheetConfig cfg;
    cfg.initial = "Pattern 1";
    cfg.accepted = wavex_ui::kNameSheetFileChars;
    cfg.max_len = 23;
    sheet = wavex_ui::nameSheetOpen(
        root_,
        cfg,
        [&](const char* text) {
            confirmed = text;
            wavex_ui::nameSheetClose(sheet);  // what a page does: accept and close
        },
        [&] { ++cancelled; });
    ASSERT_TRUE(sheet.open());
    Draw();
    EXPECT_STREQ(wavex_ui::nameSheetText(sheet), "Pattern 1");
    EXPECT_STREQ(lv_label_get_text(sheet.counter), "9 / 23");
    EXPECT_STREQ(lv_buttonmatrix_get_button_text(sheet.keyboard, 0), "1#");
    // The sheet covers the lower 420 px and the scrim the rest.
    lv_obj_update_layout(root_);
    EXPECT_EQ(lv_obj_get_height(sheet.dim), UI_CONTENT_HEIGHT);
    EXPECT_GE(lv_obj_get_y(sheet.sheet), UI_CONTENT_HEIGHT - 420 - 1);

    lv_textarea_add_text(sheet.input, "x!");  // '!' is not a file-name character
    EXPECT_STREQ(wavex_ui::nameSheetText(sheet), "Pattern 1x");
    EXPECT_STREQ(lv_label_get_text(sheet.counter), "10 / 23");

    lv_obj_send_event(sheet.keyboard, LV_EVENT_READY, nullptr);
    EXPECT_TRUE(confirmed.empty());  // deferred until the event has unwound
    Draw();
    EXPECT_EQ(confirmed, "Pattern 1x");
    EXPECT_FALSE(sheet.open());
    EXPECT_EQ(cancelled, 0);
    EXPECT_EQ(lv_obj_get_child_count(root_), 0u);
}

TEST_F(NameSheetTest, ScrimBlocksTheTapAndCloseCancelsAPendingCallback) {
    int clicks = 0, cancelled = 0;
    auto* button = lv_button_create(root_);
    lv_obj_set_pos(button, 40, 40);
    lv_obj_set_size(button, 200, 100);
    lv_obj_add_event_cb(
        button,
        [](lv_event_t* e) { ++*static_cast<int*>(lv_event_get_user_data(e)); },
        LV_EVENT_CLICKED,
        &clicks);
    Draw();
    wavex_ui::NameSheet sheet = wavex_ui::nameSheetOpen(
        root_, wavex_ui::NameSheetConfig{}, [](const char*) {}, [&] { ++cancelled; });
    Draw();
    wavex_ui::MultiTouchInput touch;
    ASSERT_TRUE(touch.init(display_));
    lv_area_t a;
    lv_obj_get_coords(button, &a);
    wavex_ui::TouchContact c{5, {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2}};
    touch.update(&c, 1);
    touch.update(nullptr, 0);
    touch.deinit();
    EXPECT_EQ(clicks, 0);

    // Softkey path calls back directly; the keyboard's cancel is deferred and
    // a close in between must drop it.
    wavex_ui::nameSheetCancel(sheet);
    EXPECT_EQ(cancelled, 1);
    lv_obj_send_event(sheet.keyboard, LV_EVENT_CANCEL, nullptr);
    wavex_ui::nameSheetClose(sheet);
    Draw();
    EXPECT_EQ(cancelled, 1);
    EXPECT_FALSE(sheet.open());
}
