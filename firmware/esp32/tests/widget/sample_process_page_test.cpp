#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_process_page.h"
#include "ui/ui_sample_render_page.h"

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
bool alive = true, respond = true, deliver = true;
uint32_t voice_override = 0;
SampleProcessStatusMessage status;
std::vector<SampleProcessOpMessage> mutations;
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
class SampleProcessPageTest : public ::testing::Test {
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
        alive = respond = deliver = true;
        voice_override = 0;
        status = {};
        status.sample_id = 1234;
        status.revision = 5;
        mutations.clear();
        page = wavex_ui::createSampleProcessPage(9, 77, 0);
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
// A visible label whose text contains `text`, anywhere under obj.
bool Shows(lv_obj_t* obj, const char* text) {
    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN))
        return false;
    if (lv_obj_check_type(obj, &lv_label_class) && std::strstr(lv_label_get_text(obj), text))
        return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (Shows(lv_obj_get_child(obj, static_cast<int32_t>(i)), text))
            return true;
    return false;
}
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_sample_process_op(const SampleProcessOpMessage& request) {
    read_id = request.request_id;
    status.voice = request.voice;
    status.zone = request.zone;
    status.voice_id = voice_override ? voice_override : request.voice_id;
    if (request.op != SAMPLE_PROCESS_GET) {
        mutations.push_back(request);
        if (deliver) {
            status.busy = 1;
            status.active_request_id = request.request_id;
        }
    }
    return ESP_OK;
}
bool inter_mcu_get_sample_meta(uint16_t, SampleMetadata* out) {
    *out = SampleMetadata{};
    std::snprintf(out->name, sizeof(out->name), "kick Mirage");
    return true;
}
bool inter_mcu_get_sample_process_status(SampleProcessStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = read_id;
    return true;
}

namespace wavex_ui {
std::shared_ptr<UIPage> createSampleEditPage() {
    return nullptr;
}
}  // namespace wavex_ui
TEST_F(SampleProcessPageTest, ImmediateProcessUsesBindingIdentityAndRetainsUndoAfterNavigation) {
    Preview("WAVEX_SAMPLE_PROCESS_PREVIEW");
    Press(3);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].sample_id, 1234);
    EXPECT_EQ(mutations[0].voice, 9);  // addressed by Voice slot and id, not a Track
    EXPECT_EQ(mutations[0].voice_id, 77u);
    EXPECT_EQ(mutations[0].revision, 5u);
    EXPECT_EQ(mutations[0].op, SAMPLE_PROCESS_NORMALIZE);
    const auto id = mutations[0].request_id;
    Advance(30);
    EXPECT_EQ(mutations.size(), 1u);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = id;
    status.sample_id = 2345;
    status.revision = 6;
    status.undo = 1;
    status.unsaved = 1;
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[4].enabled);
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::UINavigator::instance().push(page);
    Advance(5);
    Press(4);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, SAMPLE_PROCESS_UNDO);
    EXPECT_EQ(mutations[1].sample_id, 2345);
    EXPECT_EQ(mutations[1].revision, 6u);
}
TEST_F(SampleProcessPageTest, StaleStatusAndReconnectDoNotReplayProcessing) {
    Press(3);
    alive = false;
    Advance(3);
    alive = true;
    Advance(5);
    EXPECT_EQ(mutations.size(), 1u);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    respond = false;
    Advance(20);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
}
TEST_F(SampleProcessPageTest, CaptureSelectionSkipsUndoCancelAndSaveOperationIds) {
    const auto process = [&](uint8_t expected) {
        const auto before = mutations.size();
        Press(3);
        ASSERT_EQ(mutations.size(), before + 1);
        EXPECT_EQ(mutations.back().op, expected);
        status.busy = 0;
        status.active_request_id = 0;
        status.completed_request_id = mutations.back().request_id;
        Advance(5);
    };
    Press(1);  // Wrap backward from Normalize to the last render operation.
    Preview("WAVEX_SAMPLE_CAPTURE_PREVIEW");
    process(SAMPLE_PROCESS_MIRAGE);
    for (auto op: {SAMPLE_PROCESS_DSS1_6,
                   SAMPLE_PROCESS_DSS1_7,
                   SAMPLE_PROCESS_DSS1_8,
                   SAMPLE_PROCESS_DSS1_10}) {
        Press(1);
        process(op);
    }
    for (auto op: {SAMPLE_PROCESS_DSS1_16K,
                   SAMPLE_PROCESS_DSS1_24K,
                   SAMPLE_PROCESS_DSS1,
                   SAMPLE_PROCESS_DSS1_48K}) {
        Press(1);
        process(op);
    }
    for (auto op: {SAMPLE_PROCESS_EMAX_42K,
                   SAMPLE_PROCESS_EMAX_31K,
                   SAMPLE_PROCESS_EMAX,
                   SAMPLE_PROCESS_EMAX_20K,
                   SAMPLE_PROCESS_EMAX_15K,
                   SAMPLE_PROCESS_EMAX_10K}) {
        Press(1);
        process(op);
    }
    Press(1);
    process(SAMPLE_PROCESS_EII);
    Press(2);
    process(SAMPLE_PROCESS_EMAX_10K);
    for (int i = 0; i < 15; ++i)  // five more Emax rates, DSS-1 x8, Mirage, then wrap
        Press(2);  // Forward wrap must return to Normalize, never a control operation.
    process(SAMPLE_PROCESS_NORMALIZE);
}

TEST_F(SampleProcessPageTest, LostCommandWithHealthyReadsRecoversWithoutReplay) {
    deliver = false;
    Press(3);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    Advance(60);
    EXPECT_TRUE(page->getSoftkeys()[1].enabled);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(SampleProcessPageTest, ReentryKeepsActiveMutationBeyondAdmissionTimeout) {
    Press(3);
    const auto mutation = mutations.front().request_id;
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::UINavigator::instance().push(page);
    Advance(120);
    EXPECT_EQ(mutations.size(), 1u);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = mutation;
    status.completed_op = SAMPLE_PROCESS_NORMALIZE;
    status.revision++;
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[1].enabled);
}
TEST_F(SampleProcessPageTest, LostCommandAcrossDisconnectNeedsFreshReadAfterReconnect) {
    deliver = false;
    Press(3);
    alive = false;
    Advance(60);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    alive = true;
    respond = false;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    respond = true;
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[1].enabled);
    EXPECT_EQ(mutations.size(), 1u);
}

TEST_F(SampleProcessPageTest, StatusForAnotherVoiceInTheSameSlotIsNotAccepted) {
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
    deliver = false;
    status.voice_id = 78;  // the slot was reused; the mock keeps echoing this id
    voice_override = 78;
    Advance(20);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
}

// Sample -> Process (decision 19) acts on the cursor Voice and the zone last chosen on the
// Voice map, instead of the (Voice, zone) a pushed page was opened with.
TEST_F(SampleProcessPageTest, TheProcessTabFollowsTheCursorVoiceAndTheChosenZone) {
    wavex_ui::UINavigator::instance().pop();  // the fixture's pushed page
    wavex_ui::setCurrentVoice({11, 4242, "Loose"});
    wavex_ui::setSampleProcessZone(3);
    page = wavex_ui::createSampleProcessTab();
    wavex_ui::UINavigator::instance().push(page);
    Advance(5);
    Press(3);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].voice, 11);
    EXPECT_EQ(mutations[0].voice_id, 4242u);
    EXPECT_EQ(mutations[0].zone, 3);
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
}

TEST_F(SampleProcessPageTest, TheProcessTabSaysSoAndSendsNothingWithoutAVoice) {
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::clearCurrentVoice();
    page = wavex_ui::createSampleProcessTab();
    wavex_ui::UINavigator::instance().push(page);
    mutations.clear();
    Advance(10);
    EXPECT_TRUE(mutations.empty());
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    // A Voice arriving on the cursor (a Track change, a pick elsewhere) binds the tab.
    wavex_ui::setCurrentVoice({2, 99, "Kick"});
    page->onTrackChanged();
    Advance(5);
    Press(3);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].voice, 2);
    EXPECT_EQ(mutations[0].voice_id, 99u);
}

// Replaced PCM is freed only when nothing plays: low memory shows MEM LOW in the
// header and the editor says how much stopping playback frees.
TEST_F(SampleProcessPageTest, LowSampleMemoryWarnsAndSaysWhatStoppingPlaybackFrees) {
    auto& nav = wavex_ui::UINavigator::instance();
    test_sample_mem = {64u << 20, 3u << 20, 2u << 20, 3u << 20};
    test_sample_mem_valid = true;
    nav.serviceNotices();
    Advance(5);
    EXPECT_TRUE(nav.sampleMemoryLow());
    EXPECT_TRUE(Shows(lv_screen_active(), "MEM LOW"));
    EXPECT_TRUE(Shows(lv_screen_active(), "Stop playback to free 3.0 MB"));

    test_sample_mem = {64u << 20, 32u << 20, 32u << 20, 0};
    nav.serviceNotices();
    Advance(5);
    EXPECT_FALSE(nav.sampleMemoryLow());
    EXPECT_FALSE(Shows(lv_screen_active(), "MEM LOW"));
    EXPECT_FALSE(Shows(lv_screen_active(), "Sample memory is low"));
    test_sample_mem_valid = false;
    nav.serviceNotices();
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(SampleProcessPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}
TEST_F(SampleProcessPageTest, AbKeyNamesTheOtherVersionAndSendsSwap) {
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[0].enabled);  // no pair yet
    Press(3);
    const auto id = mutations.back().request_id;
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = id;
    status.sample_id = 2345;
    status.revision = 6;
    status.undo = 1;
    status.ab = SAMPLE_PROCESS_AB_PROCESSED;
    Advance(5);
    auto key = page->getSoftkeys()[0];
    EXPECT_TRUE(key.enabled);
    EXPECT_EQ(key.label, "Hear original");
    Press(0);
    EXPECT_EQ(mutations.back().op, SAMPLE_PROCESS_SWAP);
    EXPECT_EQ(mutations.back().sample_id, 2345);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = mutations.back().request_id;
    status.sample_id = 1234;
    status.revision = 7;
    status.ab = SAMPLE_PROCESS_AB_ORIGINAL;
    Advance(5);
    EXPECT_EQ(page->getSoftkeys()[0].label, "Hear processed");
    EXPECT_TRUE(page->getSoftkeys()[4].enabled);  // Undo still drops the copy
}
