#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_system_pages.h"

#include <cstring>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0, reply_id = 0, override_id = 0;
bool respond = true;
UsbStorageStatusMessage status;
std::vector<UsbStorageOpMessage> mutations;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
class UsbStoragePageTest : public ::testing::Test {
   protected:
    std::shared_ptr<wavex_ui::UIPage> page;
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* display = lv_display_create(1280, 800);
            lv_display_set_buffers(
                display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display, Flush);
            wavex_ui::UINavigator::instance().push(std::make_shared<EmptyPage>());
            initialized = true;
        }
        status = {};
        respond = true;
        override_id = 0;
        mutations.clear();
        page = wavex_ui::createUsbStoragePage();
        wavex_ui::UINavigator::instance().push(page);
        Advance(2);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    void Press(unsigned key) {
        auto keys = page->getSoftkeys();
        ASSERT_TRUE(keys[key].enabled);
        keys[key].onPress();
        Advance(1);
    }
    void Ready() {
        status.state = USB_STORAGE_READY;
        status.media = 7;
        status.count = 2;
        std::strcpy(status.path, "1:/");
        std::strcpy(status.entries[0].name, "Drum.wav");
        std::strcpy(status.entries[1].name, "Folder");
        status.entries[1].directory = 1;
        Advance(7);
    }
    // The real panel: NAV_B's push arrives as a ButtonPress, not EncoderClick.
    void Select() {
        wavex_ui::InputEvent push{wavex_ui::InputType::ButtonPress};
        push.source_id = static_cast<uint8_t>(wavex_ui::PanelKey::NavBPush);
        page->onInput(push);
    }
};
}  // namespace
esp_err_t inter_mcu_send_usb_storage(const UsbStorageOpMessage& r) {
    reply_id = r.request_id;
    if (r.op != USB_STORAGE_GET) {
        mutations.push_back(r);
        status.operation_id = r.op == USB_STORAGE_CANCEL ? r.target_id : r.request_id;
    }
    return ESP_OK;
}
bool inter_mcu_get_usb_storage(UsbStorageStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = override_id ? override_id : reply_id;
    return true;
}
TEST_F(UsbStoragePageTest, EntryOnlyReadsAndSelectionSendsPathAndGenerationOnce) {
    EXPECT_TRUE(mutations.empty());
    Ready();
    Select();
    Select();
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, USB_STORAGE_COPY);
    EXPECT_EQ(mutations[0].media, 7u);
    EXPECT_STREQ(mutations[0].path, "1:/Drum.wav");
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
}
TEST_F(UsbStoragePageTest, StaleRepliesAndErrorsCannotSelect) {
    Ready();
    override_id = 900;
    status.entries[0].name[0] = 'X';
    Advance(60);
    Select();
    EXPECT_TRUE(mutations.empty());
    override_id = 0;
    status.error = USB_STORAGE_BUSY;
    Advance(7);
    Select();
    EXPECT_TRUE(mutations.empty());
}
TEST_F(UsbStoragePageTest, MissingMutationReplyNeverReplaysAndLeavingNeverCancels) {
    Ready();
    respond = false;
    Select();
    Advance(60);
    Select();
    ASSERT_EQ(mutations.size(), 1u);
    Press(4);
    EXPECT_EQ(mutations.size(), 1u);  // unknown Refresh only reads status
    page->onExit();
    EXPECT_EQ(mutations.size(), 1u);
    page->onEnter(lv_screen_active());
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(UsbStoragePageTest, CancelTargetsActiveOperationAndFolderSelectionBrowses) {
    Ready();
    page->onInput({wavex_ui::InputType::EncoderRight});
    Select();
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, USB_STORAGE_BROWSE);
    EXPECT_STREQ(mutations[0].path, "1:/Folder");
    status.state = USB_STORAGE_SCANNING;
    Advance(2);
    Press(5);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, USB_STORAGE_CANCEL);
    EXPECT_EQ(mutations[1].target_id, mutations[0].request_id);
}
TEST_F(UsbStoragePageTest, LongNamesFitEightCardsAndTouchSelects) {
    Ready();
    status.count = 8;
    for (auto& e: status.entries) {
        std::strcpy(e.name, "A_long_sample_name_for_a_stereo_drum_loop_take_0123456789.wav");
        e.directory = 0;
    }
    Advance(7);
    lv_obj_update_layout(lv_screen_active());
    std::vector<lv_obj_t*> labels;
    auto visit = [&](auto&& self, lv_obj_t* obj) -> void {
        if (lv_obj_check_type(obj, &lv_label_class) &&
            std::strcmp(lv_label_get_text(obj), status.entries[0].name) == 0)
            labels.push_back(obj);
        for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
            self(self, lv_obj_get_child(obj, static_cast<int32_t>(i)));
    };
    visit(visit, lv_screen_active());
    ASSERT_EQ(labels.size(), 8u);
    for (auto* label: labels) {
        auto* button = lv_obj_get_parent(label);
        lv_area_t a, b;
        lv_obj_get_coords(label, &a);
        lv_obj_get_coords(button, &b);
        EXPECT_GE(a.x1, b.x1);
        EXPECT_LE(a.x2, b.x2);
        EXPECT_GE(a.y1, b.y1);
        EXPECT_LE(a.y2, b.y2);
    }
    lv_obj_send_event(lv_obj_get_parent(labels[0]), LV_EVENT_CLICKED, nullptr);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, USB_STORAGE_COPY);
}

TEST_F(UsbStoragePageTest, PreparingCopyingAndFinalizingKeepCancelAndPreventDuplicateImports) {
    Ready();
    Select();
    for (auto stage: {USB_STORAGE_PREPARING, USB_STORAGE_COPYING, USB_STORAGE_FINALIZING}) {
        status.state = stage;
        Advance(7);
        EXPECT_FALSE(page->getSoftkeys()[4].enabled);
        EXPECT_TRUE(page->getSoftkeys()[5].enabled);
        Select();
        EXPECT_EQ(mutations.size(), 1u);
    }
    Press(5);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations.back().op, USB_STORAGE_CANCEL);
    EXPECT_EQ(mutations.back().target_id, mutations.front().request_id);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(UsbStoragePageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// NAV_B turns the listing's pages; there are no Previous / Next keys (the encoders walk).
TEST_F(UsbStoragePageTest, NavBPagesTheListingAndThereAreNoPreviousNextKeys) {
    Ready();
    for (const auto& key: page->getSoftkeys()) {
        EXPECT_NE(key.label, "Previous");
        EXPECT_NE(key.label, "Next");
    }
    status.more = 1;
    status.page = 0;
    Advance(7);
    mutations.clear();
    page->onInput({wavex_ui::InputType::EncoderDown});  // first page: nothing before it
    EXPECT_TRUE(mutations.empty());
    page->onInput({wavex_ui::InputType::EncoderUp});
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, USB_STORAGE_BROWSE);
    EXPECT_EQ(mutations[0].page, 1u);
}
