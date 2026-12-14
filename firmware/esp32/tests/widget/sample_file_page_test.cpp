#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_file_page.h"
#include "ui/ui_sample_render_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0, read_id = 0;
bool alive = true, respond = true;
SampleFileStatusMessage status;
std::vector<SampleFileOpMessage> mutations;
std::vector<SampleLoadRequest> loads;
std::vector<uint16_t> auditions;
wavex_sample_load_cb_t load_listener = nullptr;
void* load_user = nullptr;
uint16_t mapped_sample = 0;
unsigned stops = 0;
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
class SampleFilePageTest : public ::testing::Test {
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
        page = wavex_ui::createSampleFilePage(1234, true);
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
    // NAV_A: the option row (0 name, 1 range, 2 level, 3 fades, 4 reverse); NAV_B: its value.
    void NavA(int steps) {
        for (int i = 0; i < (steps < 0 ? -steps : steps); ++i)
            page->onInput(
                {steps < 0 ? wavex_ui::InputType::EncoderLeft : wavex_ui::InputType::EncoderRight});
        Advance(1);
    }
    void NavB(int steps) {
        for (int i = 0; i < (steps < 0 ? -steps : steps); ++i)
            page->onInput(
                {steps < 0 ? wavex_ui::InputType::EncoderDown : wavex_ui::InputType::EncoderUp});
        Advance(1);
    }
    static void Labels(lv_obj_t* obj, std::vector<std::string>& out) {
        if (lv_obj_check_type(obj, &lv_label_class))
            out.push_back(lv_label_get_text(obj));
        for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
            Labels(lv_obj_get_child(obj, i), out);
    }
    // The text of the option row called `name`, e.g. "Range:  Trim".
    std::string Row(const std::string& name) {
        std::vector<std::string> labels;
        Labels(page->root(), labels);
        for (const auto& text: labels)
            if (text.rfind(name + ":", 0) == 0)
                return text;
        return "";
    }
    void Preview(const char* variable) {
        if (const char* path = std::getenv(variable)) {
            lv_refr_now(nullptr);
            FILE* image = std::fopen(path, "wb");
            ASSERT_NE(image, nullptr);
            std::fprintf(image, "P6\n1280 800\n255\n");
            for (uint16_t pixel: pixels) {
                const unsigned char rgb[] = {
                    static_cast<unsigned char>(((pixel >> 11) & 31) * 255 / 31),
                    static_cast<unsigned char>(((pixel >> 5) & 63) * 255 / 63),
                    static_cast<unsigned char>((pixel & 31) * 255 / 31)};
                std::fwrite(rgb, 1, sizeof(rgb), image);
            }
            EXPECT_EQ(std::fclose(image), 0);
        }
    }
    std::shared_ptr<wavex_ui::UIPage> page;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_sample_file_op(const SampleFileOpMessage& request) {
    read_id = request.request_id;
    if (request.op != SAMPLE_FILE_GET) {
        mutations.push_back(request);
        status.busy = 1;
        status.active_request_id = request.request_id;
    }
    return ESP_OK;
}
bool inter_mcu_get_sample_file_status(SampleFileStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = read_id;
    return true;
}
TEST_F(SampleFilePageTest, LongJobAndReconnectPollWithoutReplayingMutation) {
    Name();
    Preview("WAVEX_SAMPLE_FILE_PREVIEW");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SAMPLE_FILE_COPY);
    const auto id = mutations[0].request_id;
    Advance(300);
    EXPECT_EQ(mutations.size(), 1u);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    alive = false;
    Advance(3);
    alive = true;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    EXPECT_EQ(mutations.size(), 1u);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = id;
    status.completed_op = SAMPLE_FILE_COPY;
    status.progress = 100;
    std::strcpy(status.path, "/Night.wav");
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(SampleFilePageTest, StaleStatusDisablesActionsAndExitDeletesItsTimer) {
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    respond = false;
    Advance(20);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    const auto before = read_id;
    wavex_ui::UINavigator::instance().pop();
    Advance(20);
    EXPECT_EQ(read_id, before);
    // Restore a page so fixture teardown balances the navigator stack.
    wavex_ui::UINavigator::instance().push(page);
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
lv_obj_t* FindNameField(lv_obj_t* root) {
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) {
        auto* child = lv_obj_get_child(root, i);
        if (lv_obj_check_type(child, &lv_label_class) &&
            lv_obj_has_flag(child, LV_OBJ_FLAG_CLICKABLE))
            return child;
    }
    return nullptr;
}
}  // namespace
TEST_F(SampleFilePageTest, NameSheetOpensOnFieldTapAndClosesOnCancel) {
    auto* field = FindNameField(page->root());
    ASSERT_NE(field, nullptr);
    EXPECT_EQ(FindType(page->root(), &lv_keyboard_class), nullptr);
    lv_obj_send_event(field, LV_EVENT_CLICKED, nullptr);
    auto* keyboard = FindType(page->root(), &lv_keyboard_class);
    ASSERT_NE(keyboard, nullptr);
    EXPECT_EQ(page->getSoftkeys()[0].label, "Cancel");
    EXPECT_EQ(page->getSoftkeys()[5].label, "Confirm");
    lv_obj_send_event(keyboard, LV_EVENT_CANCEL, nullptr);
    Advance(1);  // the sheet's cancel is deferred through lv_async_call
    EXPECT_EQ(FindType(page->root(), &lv_keyboard_class), nullptr);
    EXPECT_TRUE(page->getSoftkeys()[0].label.empty());  // no Back softkey (decision 18)
}
TEST_F(SampleFilePageTest, RequestCarriesSampleIdentityAndFailureAllowsExplicitRetry) {
    Name();
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].sample_id, 1234);
    EXPECT_STREQ(mutations[0].name, "Night");
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = mutations[0].request_id;
    status.completed_op = SAMPLE_FILE_COPY;
    status.error = SAMPLE_FILE_EXISTS;
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    Press(5);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_NE(mutations[0].request_id, mutations[1].request_id);
}
TEST_F(SampleFilePageTest, TrimModeSendsRenderOperationAndResetsOnReentry) {
    Name();
    EXPECT_EQ(Row("Range"), "Range:  All");
    NavA(1);
    NavB(1);
    EXPECT_EQ(Row("Range"), "Range:  Trim");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SAMPLE_FILE_RENDER_TRIM);
    EXPECT_STREQ(mutations[0].name, "Night");
    wavex_ui::UINavigator::instance().pop();
    page = wavex_ui::createSampleFilePage(1234, true);
    wavex_ui::UINavigator::instance().push(page);
    Advance(5);
    EXPECT_EQ(Row("Range"), "Range:  All");
}
TEST_F(SampleFilePageTest, LoopRenderClearsOtherPrintOptionsAndStillAllowsCancellation) {
    Name();
    NavA(2);
    NavB(1);  // level: print gain
    NavA(1);
    NavB(1);  // fades: print
    NavA(1);
    NavB(1);  // reverse
    EXPECT_EQ(Row("Level"), "Level:  Print gain");
    EXPECT_EQ(Row("Fades"), "Fades:  Print fades");
    EXPECT_EQ(Row("Reverse"), "Reverse:  On");
    NavA(-3);
    NavB(2);  // range: all -> trim -> loop
    EXPECT_EQ(Row("Range"), "Range:  Loop");
    EXPECT_EQ(page->getSoftkeys()[5].label, "Render loop");
    EXPECT_EQ(Row("Level"), "Level:  Keep gain");
    // The options no longer change under a loop render.
    NavA(1);
    NavB(1);
    EXPECT_EQ(Row("Level"), "Level:  Keep gain");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SAMPLE_FILE_RENDER_LOOP);
    EXPECT_EQ(mutations[0].reserved, 0u);
    EXPECT_STREQ(mutations[0].name, "Night");
    Press(4);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, SAMPLE_FILE_CANCEL);
}
TEST_F(SampleFilePageTest, TrimAndGainModesSendCombinedRenderOperation) {
    Name();
    NavA(1);
    NavB(1);
    NavA(1);
    NavB(1);
    EXPECT_EQ(Row("Level"), "Level:  Print gain");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SAMPLE_FILE_RENDER_TRIM_GAIN);
}
TEST_F(SampleFilePageTest, NormalizeModeUsesTwoPassRenderOperation) {
    Name();
    NavA(1);
    NavB(1);
    NavA(1);
    NavB(2);
    EXPECT_EQ(Row("Level"), "Level:  Normalize");
    NavB(1);  // wraps back to keeping the gain
    EXPECT_EQ(Row("Level"), "Level:  Keep gain");
    NavB(-1);
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SAMPLE_FILE_RENDER_TRIM_NORMALIZE);
}
// Navigation conventions: a push changes the focused option, a tap on its row does too, and
// no key cycles an option or pairs with an encoder.
TEST_F(SampleFilePageTest, PushAndTapChangeTheFocusedOptionAndNoKeyCyclesOne) {
    NavA(3);
    page->onInput({wavex_ui::InputType::EncoderClick});
    EXPECT_EQ(Row("Fades"), "Fades:  Print fades");
    page->onInput(
        {wavex_ui::InputType::ButtonPress, static_cast<uint8_t>(wavex_ui::PanelKey::NavBPush)});
    EXPECT_EQ(Row("Fades"), "Fades:  Keep fades");
    std::vector<lv_obj_t*> rows;
    for (uint32_t i = 0; i < lv_obj_get_child_count(page->root()); ++i) {
        auto* child = lv_obj_get_child(page->root(), i);
        if (lv_obj_check_type(child, &lv_label_class) &&
            lv_obj_has_flag(child, LV_OBJ_FLAG_CLICKABLE))
            rows.push_back(child);
    }
    ASSERT_EQ(rows.size(), 5u);
    lv_obj_send_event(rows[4], LV_EVENT_CLICKED, nullptr);  // Reverse
    EXPECT_EQ(Row("Reverse"), "Reverse:  On");
    const auto keys = page->getSoftkeys();
    for (const auto& key: keys) {
        for (const char* gone: {"Use Trim",
                                "Use Loop",
                                "Use All",
                                "Print gain",
                                "Normalize",
                                "Keep gain",
                                "Reverse On",
                                "Reverse Off",
                                "Print fades",
                                "Keep fades"})
            EXPECT_NE(key.label, gone);
    }
    EXPECT_EQ(keys[5].label, "Save copy");
    EXPECT_EQ(keys[1].label, "Review copy");
    EXPECT_FALSE(keys[1].enabled);
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
}
// NAV_A on the name row and a push open the name sheet.
TEST_F(SampleFilePageTest, PushOnTheNameRowOpensTheSheet) {
    page->onInput({wavex_ui::InputType::EncoderClick});
    EXPECT_NE(FindType(page->root(), &lv_keyboard_class), nullptr);
}
TEST_F(SampleFilePageTest, CancelTargetsActiveRequestWithoutReplayingSave) {
    Name();
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    const auto active = mutations[0].request_id;
    ASSERT_TRUE(page->getSoftkeys()[4].enabled);
    Press(4);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, SAMPLE_FILE_CANCEL);
    EXPECT_EQ(mutations[1].request_id, active);
    EXPECT_EQ(mutations[1].sample_id, 1234);
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = active;
    status.completed_op = SAMPLE_FILE_COPY;
    status.error = SAMPLE_FILE_CANCELLED;
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    EXPECT_EQ(mutations.size(), 2u);
}

esp_err_t inter_mcu_send_sample_load(const SampleLoadRequest& request) {
    loads.push_back(request);
    return ESP_OK;
}
bool inter_mcu_get_sample_meta(uint16_t, SampleMetadata* metadata) {
    *metadata = {};
    std::strcpy(metadata->name, "Source.wav");
    return true;
}
void inter_mcu_set_sample_load_listener(wavex_sample_load_cb_t cb, void* user) {
    load_listener = cb;
    load_user = user;
}
esp_err_t inter_mcu_send_sample_audition(uint16_t sample) {
    auditions.push_back(sample);
    return ESP_OK;
}
esp_err_t inter_mcu_send_sample_stop_req() {
    ++stops;
    return ESP_OK;
}
namespace wavex_ui {
// To Voice opens the cursor Voice's map with the result ready to assign (stubbed).
std::shared_ptr<UIPage> createSampleAssignmentPage(uint16_t sample) {
    mapped_sample = sample;
    return std::make_shared<EmptyPage>();
}
}  // namespace wavex_ui
namespace {
class RenderReviewTest : public SampleFilePageTest {
   protected:
    void SetUp() override {
        SampleFilePageTest::SetUp();
        wavex_ui::UINavigator::instance().pop();
        loads.clear();
        auditions.clear();
        stops = mapped_sample = 0;
        page = wavex_ui::createSampleRenderPage(1234, "/samples/Night.wav");
        wavex_ui::UINavigator::instance().push(page);
        Advance(1);
    }
    void Reply(uint32_t id, uint8_t state, uint16_t sample, uint32_t value = 0) {
        SampleLoadReply reply;
        reply.request_id = id;
        reply.status.state = state;
        reply.status.sample_id = sample;
        reply.status.frames_played = value;
        ASSERT_NE(load_listener, nullptr);
        load_listener(reply, load_user);
        Advance(1);
    }
};
}  // namespace
TEST_F(RenderReviewTest, ExplicitLoadAndCorrelatedCompletionEnableCompareAndMapping) {
    EXPECT_TRUE(loads.empty());
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    Press(2);
    ASSERT_EQ(loads.size(), 1u);
    EXPECT_STREQ(loads[0].sample.path, "/samples/Night.wav");
    EXPECT_EQ(loads[0].sample.sample_id, 0u);
    EXPECT_TRUE(auditions.empty());
    const uint32_t request = loads[0].request_id;
    Reply(request + 1, SAMPLE_STATUS_LOAD_COMPLETE, 77);
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    Reply(request, SAMPLE_STATUS_LOAD_COMPLETE, 88);
    Reply(request, SAMPLE_STATUS_LOAD_PROGRESS, 0, 50);  // sticky terminal
    EXPECT_EQ(page->getSoftkeys()[2].label, "B: Result");
    Preview("WAVEX_RENDER_REVIEW_PREVIEW");
    Press(1);
    Press(2);
    EXPECT_EQ(auditions, (std::vector<uint16_t>{1234, 88}));
    Advance(50);
    EXPECT_EQ(loads.size(), 1u);
    EXPECT_EQ(page->getSoftkeys()[4].label, "To Voice");
    Press(4);
    EXPECT_EQ(mapped_sample, 88u);
    EXPECT_EQ(stops, 1u);
    EXPECT_EQ(load_listener, nullptr);
    // Return from the mocked map so fixture teardown leaves the root intact.
    wavex_ui::UINavigator::instance().pop();
}
TEST_F(RenderReviewTest, FailedLoadKeepsSavedFileAvailableForExplicitRetry) {
    Press(2);
    const auto first = loads[0].request_id;
    Reply(first, SAMPLE_STATUS_LOAD_FAILED, 0, SAMPLE_LOAD_FAIL_RAM);
    EXPECT_TRUE(page->getSoftkeys()[2].enabled);
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    EXPECT_EQ(mapped_sample, 0u);
    Press(2);
    ASSERT_EQ(loads.size(), 2u);
    EXPECT_NE(loads[1].request_id, first);
    Reply(first, SAMPLE_STATUS_LOAD_COMPLETE, 77);
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    Reply(loads[1].request_id, SAMPLE_STATUS_LOAD_COMPLETE, 88);
    EXPECT_TRUE(page->getSoftkeys()[4].enabled);
}
TEST_F(RenderReviewTest, DisconnectExpiresIdentitiesAndNeverReplaysLoadOrAudition) {
    Press(2);
    const auto first = loads[0].request_id;
    Reply(first, SAMPLE_STATUS_LOAD_COMPLETE, 88);
    Press(2);
    alive = false;
    Advance(1);
    alive = true;
    Advance(10);
    EXPECT_EQ(loads.size(), 1u);
    EXPECT_EQ(auditions.size(), 1u);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    EXPECT_EQ(page->getSoftkeys()[2].label, "Load result");
    Reply(first, SAMPLE_STATUS_LOAD_COMPLETE, 88);
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    Press(3);  // Stop stays useful even after the preview identity expired.
    EXPECT_EQ(stops, 1u);
}
TEST_F(RenderReviewTest, TimeoutAndExitDiscardLateLoadReplies) {
    Press(2);
    const auto first = loads[0].request_id;
    Advance(301);
    EXPECT_TRUE(page->getSoftkeys()[2].enabled);
    Reply(first, SAMPLE_STATUS_LOAD_COMPLETE, 88);
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    Press(2);
    wavex_ui::UINavigator::instance().pop();
    EXPECT_EQ(load_listener, nullptr);
    Advance(10);
    EXPECT_EQ(loads.size(), 2u);
    wavex_ui::UINavigator::instance().push(page);
}
TEST_F(SampleFilePageTest, ReviewOpensOnlyAfterThisCopyCompletesSuccessfully) {
    Name();
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    Press(5);
    const auto own = mutations.back().request_id;
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = own + 1;
    status.completed_op = SAMPLE_FILE_RENDER_LOOP;
    std::strcpy(status.path, "/samples/Night.wav");
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    status.completed_request_id = own;
    Advance(5);
    auto review = page->getSoftkeys()[1];
    EXPECT_EQ(review.label, "Review copy");
    ASSERT_TRUE(review.enabled);
    review.onPress();
    EXPECT_NE(load_listener, nullptr);
    wavex_ui::UINavigator::instance().pop();
    EXPECT_EQ(load_listener, nullptr);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(SampleFilePageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}
