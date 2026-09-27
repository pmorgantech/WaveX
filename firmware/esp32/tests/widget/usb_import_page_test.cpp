#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"
#include "ui/ui_main_menu.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"
#include "usb_sample_import.h"

#include <cstring>
#include <vector>

namespace {
wavex_usb::Snapshot snapshot;
uint32_t selected_revision;
uint8_t selected_index;
uint32_t ticks;
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
void Collect(lv_obj_t* object, std::vector<lv_obj_t*>& out) {
    if (lv_obj_check_type(object, &lv_button_class))
        out.push_back(object);
    for (uint32_t i = 0; i < lv_obj_get_child_count(object); ++i)
        Collect(lv_obj_get_child(object, i), out);
}
}  // namespace
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace wavex_usb {
Snapshot ReadImport() {
    return snapshot;
}
bool BrowseImport(const char*, uint16_t) {
    return true;
}
bool CancelImport() {
    return true;
}
bool SelectImport(uint32_t rev, uint8_t index) {
    selected_revision = rev;
    selected_index = index;
    return true;
}
}  // namespace wavex_usb
TEST(UsbImportPage, CardsFitTouchUsesRevisionAndReentryRestoresStatus) {
    lv_init();
    lv_tick_set_cb([] { return ticks; });
    auto* display = lv_display_create(UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
    lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(
        display, [](lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); });
    auto* parent = lv_obj_create(lv_screen_active());
    lv_obj_set_size(parent, UI_SCREEN_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(parent, 0, 0);
    snapshot.state = wavex_usb::State::Ready;
    snapshot.revision = 77;
    snapshot.count = 8;
    std::strcpy(snapshot.path, "/Drums");
    for (auto& entry: snapshot.entries)
        std::strcpy(entry.name, "Long sample name for an imported drum loop.wav");
    auto page = wavex_ui::createUsbImportPage();
    page->onEnter(parent);
    lv_obj_update_layout(parent);
    std::vector<lv_obj_t*> buttons;
    Collect(parent, buttons);
    ASSERT_EQ(buttons.size(), 8u);
    lv_area_t bounds;
    lv_obj_get_coords(parent, &bounds);
    for (auto* button: buttons) {
        lv_area_t card;
        lv_obj_get_coords(button, &card);
        EXPECT_GE(card.x1, bounds.x1);
        EXPECT_GE(card.y1, bounds.y1);
        EXPECT_LE(card.x2, bounds.x2);
        EXPECT_LE(card.y2, bounds.y2);
        EXPECT_GE(lv_obj_get_height(button), 64);
        EXPECT_FALSE(lv_obj_has_state(button, LV_STATE_DISABLED));
    }
    lv_obj_send_event(buttons[7], LV_EVENT_CLICKED, nullptr);
    EXPECT_EQ(selected_index, 7);
    EXPECT_EQ(selected_revision, 77u);
    snapshot.state = wavex_usb::State::Importing;
    ticks += 200;
    lv_timer_handler();
    for (auto* button: buttons)
        EXPECT_TRUE(lv_obj_has_state(button, LV_STATE_DISABLED));
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    page->onExit();
    snapshot.state = wavex_usb::State::Done;
    page->onEnter(parent);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    page->onExit();
    lv_obj_delete(parent);
}

bool inter_mcu_take_lock_notice(WaveX::Protocol::SeqLockNoticeMessage*) {
    return false;
}
