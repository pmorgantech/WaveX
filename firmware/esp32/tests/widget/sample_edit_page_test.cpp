#include <gtest/gtest.h>

#include "envelope_cache.h"
#include "inter_mcu.h"
#include "ui/current_sample.h"
#include "ui/multi_touch_input.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_edit_page.h"

#include <cstdlib>
#include <cstring>
#include <vector>
using namespace WaveX::Protocol;
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0;
SampleMetadata meta;
SampleSeamStatus status;
std::vector<SampleSeamRequest> requests;
unsigned edits = 0;
bool acknowledge = true;
esp_err_t edit_result = ESP_OK;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t*) override {}
};
class SampleEditPageTest : public ::testing::Test {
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
        test_sample_session = {1, 1};
        meta = {};
        meta.backend_session = test_sample_session.boot;
        meta.sample_id = 1234;
        meta.generation = 3;
        meta.sample_rate = 48000;
        meta.total_frames = meta.end_frame = 48000;
        meta.loop_start = 512;
        meta.loop_end = 4096;
        meta.channels = 2;
        meta.loop_enabled = 1;
        status = {};
        edits = 0;
        requests.clear();
        acknowledge = true;
        edit_result = ESP_OK;
        wavex_ui::setCurrentSampleId(1234);
        page = wavex_ui::createSampleEditPage();
        wavex_ui::UINavigator::instance().push(page);
        Advance(1);
    }
    void TearDown() override {
        edit_result = ESP_OK;
        wavex_ui::UINavigator::instance().pop();
    }
    void Advance(unsigned n) {
        while (n--) {
            ticks += 50;
            lv_timer_handler();
        }
    }
    void Focus(unsigned n) {
        char arg[20], reply[100];
        snprintf(arg, sizeof(arg), "FOCUS %u", n);
        ASSERT_TRUE(page->consoleCommand(arg, reply, sizeof(reply)));
    }
    void Adjust(int n) {
        wavex_ui::InputEvent e{};
        e.type = wavex_ui::InputType::EncoderUp;  // NAV_B changes the value
        e.delta = n;
        page->onInput(e);
        Advance(1);
    }
    std::string State() {
        char out[512]{};
        page->consoleState(out, sizeof(out), 0);
        return out;
    }
};
}  // namespace
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
void EnsureEnvelopeCacheInitialised() {
    GetEnvelopeCache().init(32768, {std::malloc, std::free});
}
EnvelopePanel::Link EspEnvelopeLink() {
    return {};
}
std::shared_ptr<UIPage> createSamplePickerPage() {
    return std::make_shared<EmptyPage>();
}
std::shared_ptr<UIPage> createSampleFilePage(uint16_t, bool) {
    return std::make_shared<EmptyPage>();
}
}  // namespace wavex_ui
bool inter_mcu_get_sample_meta(uint16_t id, SampleMetadata* out) {
    if (id != meta.sample_id || !meta.backend_session ||
        meta.backend_session != test_sample_session.boot)
        return false;
    *out = meta;
    return true;
}
esp_err_t inter_mcu_send_sample_edit(uint16_t,
                                     bool loop,
                                     int16_t gain,
                                     uint32_t start,
                                     uint32_t end,
                                     uint32_t ls,
                                     uint32_t le,
                                     uint16_t fi,
                                     uint16_t fo,
                                     uint8_t xf,
                                     uint8_t mode,
                                     uint64_t backend_session) {
    EXPECT_EQ(backend_session, meta.backend_session);
    ++edits;
    if (edit_result != ESP_OK)
        return edit_result;
    if (acknowledge) {
        meta.loop_enabled = loop;
        meta.gain_db_x10 = gain;
        meta.start_frame = start;
        meta.end_frame = end;
        meta.loop_start = ls;
        meta.loop_end = le;
        meta.fade_in_ms = fi;
        meta.fade_out_ms = fo;
        meta.loop_crossfade_ms = xf;
        if (meta.channel_mode != mode)
            ++meta.generation;
        meta.channel_mode = mode;
    }
    return ESP_OK;
}
esp_err_t inter_mcu_send_sample_audition(uint16_t) {
    return ESP_OK;
}
esp_err_t inter_mcu_send_sample_stop_req() {
    return ESP_OK;
}
esp_err_t inter_mcu_send_sample_seam_request(const SampleSeamRequest& r) {
    requests.push_back(r);
    return ESP_OK;
}
bool inter_mcu_get_sample_seam_status(SampleSeamStatus* out) {
    *out = status;
    return true;
}
TEST_F(SampleEditPageTest, RejectedEnqueueRetainsLatestEditUntilTheLinkAcceptsIt) {
    Focus(7);
    edit_result = -1;  // rejected enqueue (ESP_FAIL on the device)
    Adjust(19);
    Adjust(1);
    Advance(20);  // stale metadata must not erase an edit that was never sent
    EXPECT_NE(State().find("xf=20"), std::string::npos);
    EXPECT_EQ(meta.loop_crossfade_ms, 0u);
    EXPECT_FALSE(page->canLeave());
    page->getSoftkeys()[3].onPress();
    EXPECT_TRUE(requests.empty());  // seam work cannot overtake the unsent edit

    edit_result = ESP_OK;
    Advance(3);
    EXPECT_EQ(meta.loop_crossfade_ms, 20u);
    EXPECT_TRUE(page->canLeave());
    const auto admitted = edits;
    Advance(20);
    EXPECT_EQ(edits, admitted);  // admitted mutations are never replayed
}

TEST_F(SampleEditPageTest, RebootRetiresRejectedEditBeforeSampleIdCanBeReused) {
    Focus(7);
    edit_result = -1;
    Adjust(20);
    const auto attempted = edits;
    ++test_sample_session.boot;
    ++test_sample_session.epoch;
    meta.backend_session = test_sample_session.boot;
    edit_result = ESP_OK;
    Advance(20);
    EXPECT_EQ(edits, attempted);
    EXPECT_EQ(meta.loop_crossfade_ms, 0u);
    EXPECT_TRUE(page->canLeave());
}

TEST_F(SampleEditPageTest, CrossfadeSurvivesDelayedReadbackAndExposesSeamAction) {
    Focus(7);
    acknowledge = false;
    Adjust(20);
    EXPECT_NE(State().find("xf=20"), std::string::npos);
    Advance(4);
    EXPECT_NE(State().find("xf=20"), std::string::npos);
    meta.loop_crossfade_ms = 20;
    acknowledge = true;
    Advance(4);
    EXPECT_NE(State().find("xf=20"), std::string::npos);
    EXPECT_EQ(page->getSoftkeys()[3].label, "Check Seam");
}
TEST_F(SampleEditPageTest, SnapCorrelatesReplyAndNeverRetriesOnTimeout) {
    Focus(3);
    page->getSoftkeys()[3].onPress();
    ASSERT_EQ(requests.size(), 1u);
    EXPECT_EQ(requests[0].generation, 3);
    EXPECT_EQ(requests[0].expected.loop_end, 4096u);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    Adjust(2);
    EXPECT_EQ(edits, 0u);
    status.request_id = requests[0].request_id + 1;
    status.sample_id = 1234;
    Advance(2);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    Advance(45);
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
    EXPECT_EQ(requests.size(), 1u);
    page->getSoftkeys()[3].onPress();
    ASSERT_EQ(requests.size(), 2u);
    status.request_id = requests.back().request_id;
    status.generation = 3;
    status.error = SAMPLE_SEAM_NO_CROSSING;
    Advance(1);
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
    EXPECT_NE(State().find("seamerror=3"), std::string::npos);
}
TEST_F(SampleEditPageTest, ExitDropsPendingIdentityAndTimer) {
    Focus(3);
    page->getSoftkeys()[3].onPress();
    wavex_ui::UINavigator::instance().pop();
    Advance(50);
    EXPECT_EQ(requests.size(), 1u);
    wavex_ui::UINavigator::instance().push(page);
    Advance(1);
    EXPECT_NE(State().find("seampending=0"), std::string::npos);
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
}

esp_err_t inter_mcu_request_sample_meta(uint16_t) {
    return ESP_OK;
}

namespace {
lv_obj_t* FindLabel(lv_obj_t* root, const char* text) {
    if (lv_obj_check_type(root, &lv_label_class) && !std::strcmp(lv_label_get_text(root), text))
        return root;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i)
        if (auto* found = FindLabel(lv_obj_get_child(root, i), text))
            return found;
    return nullptr;
}
lv_point_t Centre(lv_obj_t* obj) {
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}
}  // namespace
// NAV_A walks the parameters (stopping at the ends), NAV_B changes the value, and a push
// of either encoder runs Audition rather than moving the selection.
TEST_F(SampleEditPageTest, NavAChoosesTheParameterNavBChangesItAndPushAuditions) {
    wavex_ui::InputEvent e{};
    e.type = wavex_ui::InputType::EncoderLeft;
    page->onInput(e);
    EXPECT_NE(State().find("focus=0"), std::string::npos);  // no wrap below the first
    e.type = wavex_ui::InputType::EncoderRight;
    page->onInput(e);
    EXPECT_NE(State().find("focus=1"), std::string::npos);
    e.type = wavex_ui::InputType::ButtonPress;
    e.source_id = static_cast<uint8_t>(wavex_ui::PanelKey::NavBPush);
    page->onInput(e);
    EXPECT_NE(State().find("focus=1"), std::string::npos);
    EXPECT_EQ(page->getSoftkeys()[1].label, "Stop");
    e.type = wavex_ui::InputType::EncoderDown;
    e.delta = 3;
    page->onInput(e);
    Advance(15);
    EXPECT_LT(meta.end_frame, 48000u);
    EXPECT_EQ(meta.start_frame, 0u);
}
TEST_F(SampleEditPageTest, TouchSelectsMarkerTileForTheEncoderWithoutEditing) {
    auto* label = FindLabel(lv_screen_active(), "END");
    ASSERT_NE(label, nullptr);
    wavex_ui::MultiTouchInput touch;
    ASSERT_TRUE(touch.init(lv_display_get_default()));
    wavex_ui::TouchContact point{1, Centre(label)};
    touch.update(&point, 1);
    touch.update(nullptr, 0);
    touch.deinit();
    EXPECT_NE(State().find("focus=1"), std::string::npos);
    EXPECT_EQ(edits, 0u);
}
TEST_F(SampleEditPageTest, LoopHandleRemainsDraggableUntilRelease) {
    auto* label = FindLabel(lv_screen_active(), "LS");
    ASSERT_NE(label, nullptr);
    auto* handle = lv_obj_get_parent(label);
    wavex_ui::MultiTouchInput touch;
    ASSERT_TRUE(touch.init(lv_display_get_default()));
    wavex_ui::TouchContact point{1, Centre(handle)};
    touch.update(&point, 1);
    point.point.x += 12;
    touch.update(&point, 1);
    Advance(3);
    const uint32_t first = meta.loop_start;
    EXPECT_GT(first, 512u);
    EXPECT_FALSE(lv_obj_has_flag(handle, LV_OBJ_FLAG_HIDDEN));
    point.point.x += 12;
    touch.update(&point, 1);
    Advance(3);
    EXPECT_GT(meta.loop_start, first);
    touch.update(nullptr, 0);
    touch.deinit();
}

TEST_F(SampleEditPageTest, SelectingVisibleTileKeepsItUnderTheFinger) {
    Focus(7);
    Advance(1);
    auto* label = FindLabel(lv_screen_active(), "GAIN");
    ASSERT_NE(label, nullptr);
    const auto before = Centre(label);
    const auto card_before = Centre(lv_obj_get_parent(label));
    wavex_ui::MultiTouchInput touch;
    ASSERT_TRUE(touch.init(lv_display_get_default()));
    wavex_ui::TouchContact point{1, before};
    touch.update(&point, 1);
    Advance(1);
    EXPECT_EQ(Centre(lv_obj_get_parent(label)).x, card_before.x);
    touch.update(nullptr, 0);
    touch.deinit();
    EXPECT_NE(State().find("focus=4"), std::string::npos);
}

TEST_F(SampleEditPageTest, ChannelControlPublishesCompleteEditAndSeamUsesConfirmedRevision) {
    Focus(8);
    Adjust(2);
    EXPECT_EQ(meta.channel_mode, SAMPLE_CH_RIGHT);
    EXPECT_EQ(meta.generation, 4);
    EXPECT_NE(State().find("channelmode=2"), std::string::npos);
    EXPECT_NE(State().find("wavegen=4"), std::string::npos);
    Focus(0);
    page->getSoftkeys()[3].onPress();
    ASSERT_FALSE(requests.empty());
    EXPECT_EQ(requests.back().expected.channel_mode, SAMPLE_CH_RIGHT);
    EXPECT_EQ(requests.back().generation, 4);
}

TEST_F(SampleEditPageTest, DeferredParameterCardsInitializeFromLiveStateAndSurvivePaging) {
    EXPECT_EQ(FindLabel(lv_screen_active(), "GAIN"), nullptr);
    // The bottom-row CHANNEL card (design turn 2e) exists from entry, so its
    // caption is no longer evidence the PAGED card is deferred - the paged
    // card's own value text ("Recorded" et al) is what still only appears
    // once paging reaches it.
    EXPECT_NE(FindLabel(lv_screen_active(), "CHANNEL"), nullptr);
    EXPECT_EQ(FindLabel(lv_screen_active(), "Recorded"), nullptr);
    meta.gain_db_x10 = -120;
    ++meta.generation;
    Advance(5);
    Focus(4);
    Advance(1);
    auto* gain = FindLabel(lv_screen_active(), "GAIN");
    ASSERT_NE(gain, nullptr);
    EXPECT_NE(FindLabel(lv_obj_get_parent(gain), "-12.0 dB"), nullptr);
    Focus(8);
    Adjust(2);
    EXPECT_EQ(meta.channel_mode, SAMPLE_CH_RIGHT);
    // The paged CHANNEL card is now built, and shows the confirmed value.
    EXPECT_NE(FindLabel(lv_screen_active(), "Right"), nullptr);
    Focus(0);
    Focus(4);
    EXPECT_EQ(FindLabel(lv_screen_active(), "GAIN"), gain);
    EXPECT_FALSE(lv_obj_has_flag(lv_obj_get_parent(gain), LV_OBJ_FLAG_HIDDEN));
}

TEST_F(SampleEditPageTest, BottomRowControlsAndEncoderBadgeMatchTheV2Layout) {
    // LOOP and CHANNEL bottom-row cards (design turn 2e): a second,
    // touch-first way to reach loop_enabled_/channel_mode_ through the same
    // sendEdit() path, present from page entry.
    EXPECT_NE(FindLabel(lv_screen_active(), "LOOP"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "CHANNEL"), nullptr);
    // E1-E4 badges follow the encoder SLOT, not the parameter - START is
    // focused by default and sits in slot 0, so it carries E1.
    EXPECT_NE(FindLabel(lv_screen_active(), "E1"), nullptr);
    // Region markers are restyled as tags: the S tag is a small mono-micro
    // label, still present and still the drag target (other tests already
    // cover the drag itself via the LS tag).
    EXPECT_NE(FindLabel(lv_screen_active(), "S"), nullptr);
}

TEST_F(SampleEditPageTest, EncoderCannotShrinkEnabledLoopBelowStreamingMinimum) {
    Focus(2);
    Adjust(100);
    EXPECT_TRUE(meta.loop_enabled);
    EXPECT_GE(meta.loop_end - meta.loop_start, 256u);
    EXPECT_EQ(meta.loop_end, 4096u);
    Focus(3);
    wavex_ui::InputEvent e{};
    e.type = wavex_ui::InputType::EncoderDown;
    e.delta = 100;
    page->onInput(e);
    Advance(12);
    EXPECT_TRUE(meta.loop_enabled);
    EXPECT_GE(meta.loop_end - meta.loop_start, 256u);
}

namespace {
lv_obj_t* FindLoopView(lv_obj_t* root) {
    if (lv_obj_check_type(root, &lv_buttonmatrix_class)) {
        const char* text = lv_buttonmatrix_get_button_text(root, 0);
        if (text && !std::strcmp(text, "Regular"))
            return root;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i)
        if (auto* found = FindLoopView(lv_obj_get_child(root, i)))
            return found;
    return nullptr;
}
}  // namespace
TEST_F(SampleEditPageTest, LoopViewIsExplicitAndDoesNotChangeAudioMetadata) {
    Focus(2);
    Advance(1);
    auto* handle = lv_obj_get_parent(FindLabel(lv_screen_active(), "LS"));
    ASSERT_NE(handle, nullptr);
    EXPECT_FALSE(lv_obj_has_flag(handle, LV_OBJ_FLAG_HIDDEN));
    auto* view = FindLoopView(lv_screen_active());
    ASSERT_NE(view, nullptr);
    lv_buttonmatrix_set_selected_button(view, 1);
    lv_obj_send_event(view, LV_EVENT_VALUE_CHANGED, nullptr);
    Advance(1);
    EXPECT_TRUE(lv_obj_has_flag(handle, LV_OBJ_FLAG_HIDDEN));
    lv_buttonmatrix_set_selected_button(view, 0);
    lv_obj_send_event(view, LV_EVENT_VALUE_CHANGED, nullptr);
    Advance(1);
    EXPECT_FALSE(lv_obj_has_flag(handle, LV_OBJ_FLAG_HIDDEN));
    EXPECT_TRUE(meta.loop_enabled);
    EXPECT_EQ(edits, 0u);
}

TEST_F(SampleEditPageTest, RebootBeforeNextUiTickCannotSendOldEditsToReusedId) {
    Focus(0);
    test_sample_session = {UINT64_C(0x100000002), 2};
    meta.backend_session = test_sample_session.boot;
    // Even current metadata for the reused ID cannot validate the old selection.
    const auto before = meta.start_frame;
    Adjust(3);
    EXPECT_EQ(edits, 0u);
    EXPECT_EQ(meta.start_frame, before);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 0);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::UINavigator::instance().push(page);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::setCurrentSampleId(meta.sample_id);
    wavex_ui::UINavigator::instance().push(page);
    Focus(0);
    Adjust(1);
    EXPECT_EQ(edits, 1u);
}
TEST_F(SampleEditPageTest, MissingMetadataRetiresPendingSeamAndDisablesEditing) {
    Focus(3);
    page->getSoftkeys()[3].onPress();
    ASSERT_EQ(requests.size(), 1u);
    meta.backend_session = 0;
    Advance(2);
    EXPECT_NE(State().find("seampending=0"), std::string::npos);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    const auto prior_edits = edits;
    Adjust(1);
    EXPECT_EQ(edits, prior_edits);
}

TEST_F(SampleEditPageTest, LinkExpiryDuringMarkerDragCannotFlushOnReleaseOrExit) {
    auto* label = FindLabel(lv_screen_active(), "LS");
    ASSERT_NE(label, nullptr);
    wavex_ui::MultiTouchInput touch;
    ASSERT_TRUE(touch.init(lv_display_get_default()));
    wavex_ui::TouchContact point{1, Centre(lv_obj_get_parent(label))};
    touch.update(&point, 1);
    point.point.x += 20;
    touch.update(&point, 1);
    test_sample_session = {0, 2};
    const auto before = edits;
    touch.update(nullptr, 0);
    touch.deinit();
    Advance(3);
    EXPECT_EQ(edits, before);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 0);
    wavex_ui::UINavigator::instance().pop();
    EXPECT_EQ(edits, before);
    test_sample_session = {1, 3};  // Same backend returns; old selection stays retired.
    wavex_ui::UINavigator::instance().push(page);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
// Pairs are gone; the normal row holds the common actions and Shift only Reset.
TEST_F(SampleEditPageTest, RowsHoldNoPairsAndShiftOnlyResets) {
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Select...");
    EXPECT_EQ(keys[1].label, "Audition");
    EXPECT_EQ(keys[2].label, "Loop Off");  // the fixture loops
    EXPECT_EQ(keys[3].label, "Snap");
    EXPECT_EQ(keys[4].label, "Save as...");
    EXPECT_EQ(keys[5].label, "Save");
    for (const auto& key: keys) {
        EXPECT_NE(key.label, "Zoom -");
        EXPECT_NE(key.label, "Zoom +");
        EXPECT_NE(key.label, "< Param");
        EXPECT_NE(key.label, "Param >");
    }
    const auto shifted = page->getShiftedSoftkeys();
    for (size_t i = 0; i < 5; ++i)
        EXPECT_TRUE(shifted[i].label.empty());
    EXPECT_EQ(shifted[5].label, "Reset");
}

// ZOOM is the last parameter: NAV_B zooms in (clockwise) and out.
TEST_F(SampleEditPageTest, ZoomIsAParameterNavBChanges) {
    Focus(9);
    Adjust(1);
    EXPECT_NE(FindLabel(lv_screen_active(), "ZOOM"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "1:2"), nullptr);
    wavex_ui::InputEvent down{};
    down.type = wavex_ui::InputType::EncoderDown;
    page->onInput(down);
    Advance(1);
    EXPECT_NE(FindLabel(lv_screen_active(), "1:1"), nullptr);
}

TEST_F(SampleEditPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// Stage 8b: a ROM waveform has no card file to overwrite. Save is disabled with the
// reason; Save As (a copy on the card) stays available.
TEST_F(SampleEditPageTest, RomWaveformCannotBeSavedOverButSaveAsStaysAvailable) {
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);  // a card sample saves as usual
    wavex_ui::UINavigator::instance().pop();
    std::strcpy(meta.name, "rom:/saw/o4");
    wavex_ui::UINavigator::instance().push(page);
    Advance(2);
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[5].label, "Save");
    EXPECT_FALSE(keys[5].enabled);
    EXPECT_NE(keys[5].why.find("read-only"), std::string::npos);
    EXPECT_EQ(keys[4].label, "Save as...");
    EXPECT_TRUE(keys[4].enabled);
}
