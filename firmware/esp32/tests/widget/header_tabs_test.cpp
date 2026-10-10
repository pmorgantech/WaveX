#include <gtest/gtest.h>

#include "ui/multi_touch_input.h"
#include "ui/ui_navigator.h"
#include "ui/ui_tab_host_page.h"
#include "ui_theme.h"

#include <cstring>
#include <memory>

// Meter telemetry is unrelated to the chrome under test and needs the link.
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui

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
class CountingPage : public wavex_ui::UIPage {
   public:
    explicit CountingPage(const char* name) : name_(name) {}
    const char* name() const override { return name_; }
    void onEnter(lv_obj_t* parent) override {
        ++enters;
        root_ = lv_obj_create(parent);
    }
    void onExit() override {
        ++exits;
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    int enters = 0, exits = 0;

   private:
    const char* name_;
};
class StatusPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Sequencer"; }
    const char* contextLine() const override { return "Pattern 1 / Steps 1-16"; }
    wavex_ui::HeaderStatus headerStatus() const override { return {status, tone}; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    const char* status = "PLAYING";
    wavex_ui::HeaderTone tone = wavex_ui::HeaderTone::Ok;
};
lv_obj_t* FindLabel(lv_obj_t* parent, const char* text) {
    if (lv_obj_check_type(parent, &lv_label_class) &&
        std::strcmp(lv_label_get_text(parent), text) == 0)
        return parent;
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i)
        if (auto* found = FindLabel(lv_obj_get_child(parent, static_cast<int32_t>(i)), text))
            return found;
    return nullptr;
}
class HeaderTabsTest : public ::testing::Test {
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
            wavex_ui::UINavigator::instance().push(std::make_shared<CountingPage>("Root"));
            initialized = true;
        }
        display_ = lv_display_get_default();
    }
    void Draw() {
        tick += 50;
        lv_timer_handler();
        lv_refr_now(display_);
    }
    lv_obj_t* Header() {
        // The title is the header's first child; its parent is the header.
        return lv_obj_get_parent(FindLabel(lv_screen_active(), "Sample"));
    }
    lv_display_t* display_ = nullptr;
};
}  // namespace

TEST_F(HeaderTabsTest, StatusPillFollowsThePageAndYieldsSpaceToTheContext) {
    auto& nav = wavex_ui::UINavigator::instance();
    auto page = std::make_shared<StatusPage>();
    nav.push(page);
    Draw();
    auto* pill = FindLabel(lv_screen_active(), "PLAYING");
    ASSERT_NE(pill, nullptr);
    EXPECT_FALSE(lv_obj_has_flag(pill, LV_OBJ_FLAG_HIDDEN));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(pill, LV_PART_MAIN), UI_COLOR_OK));
    lv_obj_update_layout(lv_screen_active());
    EXPECT_LE(lv_obj_get_x(pill) + lv_obj_get_width(pill), UI_HEADER_STATUS_X - UI_HEADER_GAP);
    auto* context = FindLabel(lv_screen_active(), "Pattern 1 / Steps 1-16");
    ASSERT_NE(context, nullptr);
    EXPECT_LE(lv_obj_get_x(context) + lv_obj_get_width(context),
              lv_obj_get_x(pill) - UI_HEADER_GAP);

    for (int i = 0; i < 3; ++i)
        Draw();
    flushes = 0;
    nav.refreshContext();
    Draw();
    EXPECT_EQ(flushes, 0u);

    page->status = "STOPPED";
    page->tone = wavex_ui::HeaderTone::Warn;
    nav.refreshContext();
    Draw();
    EXPECT_GT(flushes, 0u);
    EXPECT_STREQ(lv_label_get_text(pill), "STOPPED");
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(pill, LV_PART_MAIN), UI_COLOR_WARN));

    page->status = nullptr;
    nav.refreshContext();
    Draw();
    EXPECT_TRUE(lv_obj_has_flag(pill, LV_OBJ_FLAG_HIDDEN));
    lv_obj_update_layout(lv_screen_active());
    EXPECT_LE(lv_obj_get_x(context) + lv_obj_get_width(context),
              UI_HEADER_STATUS_X - UI_HEADER_GAP);
    nav.pop();
}
