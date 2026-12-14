#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_record_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0, read_id = 0;
bool alive = true, respond = true;
uint16_t assigned_sample = 0;
RecordStatusMessage status;
std::vector<RecordOpMessage> mutations;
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
class SampleRecordPageTest : public ::testing::Test {
   protected:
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
        alive = respond = true;
        status = {};
        mutations.clear();
        assigned_sample = 0;
        page = wavex_ui::createSampleRecordPage();
        wavex_ui::UINavigator::instance().push(page);
        Advance(5);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    void Name() {
        char reply[64];
        ASSERT_TRUE(page->consoleCommand("NAME Night", reply, sizeof(reply)));
    }
    void Press(unsigned key) {
        const auto keys = page->getSoftkeys();
        ASSERT_TRUE(keys[key].enabled);
        ASSERT_TRUE(keys[key].onPress);
        keys[key].onPress();
        Advance(1);
    }
    std::shared_ptr<wavex_ui::UIPage> page;
};
}  // namespace
namespace wavex_ui {
// To Voice opens the cursor Voice's map with the take ready to assign; the TO VOICE
// card's tap opens the Voice chooser. Both are stubbed: the test watches the hand-off.
std::shared_ptr<UIPage> createSampleAssignmentPage(uint16_t sample) {
    assigned_sample = sample;
    return std::make_shared<EmptyPage>();
}
std::shared_ptr<UIPage> createCursorVoicePickerPage(const char*) {
    return std::make_shared<EmptyPage>();
}
}  // namespace wavex_ui
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_record_op(const RecordOpMessage& request) {
    read_id = request.request_id;
    if (request.op != REC_GET) {
        mutations.push_back(request);
        status.active_request_id = request.request_id;
    }
    return ESP_OK;
}
bool inter_mcu_get_record_status(RecordStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = read_id;
    return true;
}

TEST_F(SampleRecordPageTest, BothSourcesUseTheSameArmContractAndWaitForAcknowledgement) {
    for (unsigned source = 0; source < 4; ++source) {
        char command[24], reply[32];
        std::snprintf(command, sizeof(command), "SOURCE %u", source);
        ASSERT_TRUE(page->consoleCommand(command, reply, sizeof(reply)));
        Press(1);
        ASSERT_EQ(mutations.size(), source + 1);
        EXPECT_EQ(mutations.back().source, source);
        EXPECT_EQ(mutations.back().op, REC_ARM);
        EXPECT_FALSE(page->getSoftkeys()[1].enabled);
        Advance(20);
        EXPECT_EQ(mutations.size(), source + 1);  // Polling must not re-arm.
        status.completed_request_id = mutations.back().request_id;
        status.active_request_id = 0;
        status.error = REC_NO_MEMORY;
        Advance(4);
    }
}
TEST_F(SampleRecordPageTest, SavedTakeUsesDoneAndCarriesBackendIdentity) {
    status.state = REC_READY;
    status.take_id = 42;
    status.sample_id = 1234;
    status.frames = 48000;
    status.max_frames = 48000;
    std::strcpy(status.path, "/wavex/recordings/Take.wav");
    Advance(5);
    EXPECT_EQ(page->getSoftkeys()[5].label, "Done");
    EXPECT_EQ(page->getSoftkeys()[4].label, "To Voice");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].take_id, 42u);
    EXPECT_EQ(mutations[0].op, REC_DISCARD);
}
TEST_F(SampleRecordPageTest, DisconnectAndLeavingPageNeverReplayOrDiscardTake) {
    Press(1);
    alive = false;
    Advance(3);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    alive = true;
    Advance(10);
    EXPECT_EQ(mutations.size(), 1u);
    respond = false;
    Advance(20);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
}

TEST_F(SampleRecordPageTest, AssignmentNavigatesOnlyAfterSuccessfulDoneAcknowledgement) {
    status.state = REC_READY;
    status.take_id = 42;
    status.sample_id = 1234;
    status.frames = status.max_frames = 48000;
    Advance(5);
    EXPECT_EQ(page->getSoftkeys()[4].label, "Save");
    std::strcpy(status.path, "/wavex/recordings/Take.wav");
    Advance(5);
    auto key = page->getSoftkeys()[4];
    EXPECT_EQ(key.label, "To Voice");
    ASSERT_TRUE(key.enabled);
    key.onPress();
    ASSERT_EQ(mutations.size(), 1u);
    Advance(5);
    EXPECT_EQ(assigned_sample, 0);
    status = {};
    status.completed_request_id = mutations.back().request_id;
    status.completed_op = REC_DISCARD;
    Advance(5);
    EXPECT_EQ(assigned_sample, 1234);
    wavex_ui::UINavigator::instance().pop();  // Return to Record for fixture teardown.
}

namespace {
lv_obj_t* FindType(lv_obj_t* obj, const lv_obj_class_t* type) {
    if (lv_obj_check_type(obj, type))
        return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (auto* found = FindType(lv_obj_get_child(obj, i), type))
            return found;
    return nullptr;
}
lv_obj_t* FindButtonLabelled(lv_obj_t* obj, const char* text) {
    if (lv_obj_check_type(obj, &lv_button_class) && lv_obj_get_child_count(obj) &&
        lv_obj_check_type(lv_obj_get_child(obj, 0), &lv_label_class) &&
        !std::strcmp(lv_label_get_text(lv_obj_get_child(obj, 0)), text))
        return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (auto* found = FindButtonLabelled(lv_obj_get_child(obj, i), text))
            return found;
    return nullptr;
}
lv_obj_t* FindLabelContaining(lv_obj_t* obj, const char* substr) {
    if (lv_obj_check_type(obj, &lv_label_class) && std::strstr(lv_label_get_text(obj), substr))
        return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (auto* found = FindLabelContaining(lv_obj_get_child(obj, i), substr))
            return found;
    return nullptr;
}
}  // namespace
TEST_F(SampleRecordPageTest, RenameOpensTheSharedNameSheetAndConfirmStoresTheTakeName) {
    EXPECT_EQ(FindType(lv_screen_active(), &lv_keyboard_class), nullptr);
    auto* rename = FindButtonLabelled(lv_screen_active(), "Rename");
    ASSERT_NE(rename, nullptr);
    lv_obj_send_event(rename, LV_EVENT_CLICKED, nullptr);
    Advance(1);
    auto* keyboard = FindType(lv_screen_active(), &lv_keyboard_class);
    ASSERT_NE(keyboard, nullptr);
    auto* input = FindType(lv_screen_active(), &lv_textarea_class);
    ASSERT_NE(input, nullptr);
    lv_textarea_set_text(input, "Night");
    lv_obj_send_event(keyboard, LV_EVENT_READY, nullptr);
    Advance(1);
    EXPECT_EQ(FindType(lv_screen_active(), &lv_keyboard_class),
              nullptr);  // Confirm closes the sheet.

    status.state = REC_READY;
    status.take_id = 42;
    status.sample_id = 1234;
    status.frames = status.max_frames = 48000;
    Advance(5);
    Press(4);  // Save
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_STREQ(mutations.back().name, "Night");
    EXPECT_EQ(mutations.back().op, REC_SAVE);
}
TEST_F(SampleRecordPageTest, CancelSoftkeyLeavesTheStoredNameAloneWhileTheSheetIsOpen) {
    Name();  // consoleCommand NAME sets the stored take name directly, no sheet.
    auto* rename = FindButtonLabelled(lv_screen_active(), "Rename");
    ASSERT_NE(rename, nullptr);
    lv_obj_send_event(rename, LV_EVENT_CLICKED, nullptr);
    Advance(1);
    ASSERT_NE(FindType(lv_screen_active(), &lv_keyboard_class), nullptr);
    auto* input = FindType(lv_screen_active(), &lv_textarea_class);
    ASSERT_NE(input, nullptr);
    lv_textarea_set_text(input, "Discarded edit");
    auto cancel = page->getSoftkeys()[0];
    EXPECT_EQ(cancel.label, "Cancel");
    ASSERT_TRUE(cancel.enabled);
    cancel.onPress();
    Advance(1);
    EXPECT_EQ(FindType(lv_screen_active(), &lv_keyboard_class), nullptr);

    status.state = REC_READY;
    status.take_id = 42;
    status.sample_id = 1234;
    status.frames = status.max_frames = 48000;
    Advance(5);
    Press(4);  // Save
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_STREQ(mutations.back().name, "Night");  // Cancel left the console-set name in place.
}

TEST_F(SampleRecordPageTest,
       RightColumnUsesShortSourceLabelsAtTheProtocolIndicesAndFullNameInTheHero) {
    // Layout pin: SOURCE is the mock's E1 segmented control, using short
    // labels that fit a ~100 px segment (the literal protocol names
    // overflowed and overlapped on hardware) but keeping RecordSource's
    // order/indices; the full protocol name still appears in the hero card's
    // source line.
    auto* matrix = FindType(lv_screen_active(), &lv_buttonmatrix_class);
    ASSERT_NE(matrix, nullptr);
    EXPECT_STREQ(lv_buttonmatrix_get_button_text(matrix, 0), "Stereo");
    EXPECT_STREQ(lv_buttonmatrix_get_button_text(matrix, 1), "Left");
    EXPECT_STREQ(lv_buttonmatrix_get_button_text(matrix, 2), "Right");
    EXPECT_STREQ(lv_buttonmatrix_get_button_text(matrix, 3), "Mix");
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("SOURCE 3", reply, sizeof(reply)));
    Advance(1);
    EXPECT_TRUE(lv_buttonmatrix_has_button_ctrl(matrix, 3, LV_BUTTONMATRIX_CTRL_CHECKED));

    char state[256] = {0};
    page->consoleState(state, sizeof(state), 0);
    EXPECT_NE(std::strstr(state, "recsource=3"), nullptr);  // Same index the short label maps to.
    EXPECT_NE(FindLabelContaining(lv_screen_active(), "Internal mix"),
              nullptr);  // Full name, hero.
}

// HIL bug 2: the Start/Stop row was left disabled on a revisit. The page is re-entered with
// the recorder already armed, so its first status reply produces the same key signature it
// had when it was left; the row built at entry (before the reply, link not yet "ready") must
// still be refreshed once the reply lands.
TEST_F(SampleRecordPageTest, RevisitingAnArmedRecorderRefreshesTheSoftkeyRow) {
    auto& nav = wavex_ui::UINavigator::instance();
    status.state = REC_ARMED;
    Advance(5);
    ASSERT_TRUE(nav.softkeyBar()->created());
    EXPECT_TRUE(nav.softkeyBar()->key(1).enabled);  // Stop
    EXPECT_TRUE(nav.softkeyBar()->key(2).enabled);  // Start

    nav.pop();
    nav.push(page);  // The same page instance, as a tab revisit does.
    Advance(5);
    EXPECT_TRUE(nav.softkeyBar()->key(1).enabled);
    EXPECT_TRUE(nav.softkeyBar()->key(2).enabled);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(SampleRecordPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// NAV_A chooses the field, NAV_B changes its value, and Shift is empty.
TEST_F(SampleRecordPageTest, NavAChoosesTheFieldAndNavBChangesIt) {
    wavex_ui::InputEvent right{wavex_ui::InputType::EncoderRight};
    wavex_ui::InputEvent up{wavex_ui::InputType::EncoderUp};
    char reply[64];
    ASSERT_TRUE(page->consoleCommand("SOURCE 0", reply, sizeof(reply)));
    const auto source = [&] {
        char state[256] = {0};
        page->consoleState(state, sizeof(state), 0);
        return std::strstr(state, "recsource=1") ? 1 : 0;
    };
    page->onInput(up);  // field 0 = source
    Advance(1);
    EXPECT_EQ(source(), 1);
    page->onInput(right);  // field 1 = monitor: NAV_B no longer moves the source
    page->onInput(up);
    Advance(1);
    EXPECT_EQ(source(), 1);
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
}
