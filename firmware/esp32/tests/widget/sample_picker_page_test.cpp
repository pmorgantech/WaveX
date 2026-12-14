#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_sample.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pad_map_page.h"
#include "ui/ui_sample_manager_page.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
// The Manager's Edit softkey opens the Sample editor; a marker page stands in for it.
class EditMarker : public UIPage {
   public:
    const char* name() const override { return "Sample edit"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
unsigned sample_editors_opened = 0;
// The Memory view's New Voice opens the Pad Map / Key Map "New" flow on the sample.
unsigned new_voices = 0;
bool new_voice_keyboard = false;
uint16_t new_voice_sample = 0;
std::shared_ptr<UIPage> createSampleAssignmentPage(uint16_t sample) {
    ++new_voices;
    new_voice_keyboard = true;
    new_voice_sample = sample;
    return std::make_shared<EditMarker>();
}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 720];
std::array<SampleMetadata, 10> samples;
uint16_t first = 0, requested = 0;
unsigned mutations = 0;
bool alive = true, removed = false, deliver = true;
uint32_t ticks = 0, revision = 1;
TrackBindingMessage binding{};
bool binding_ready = false;
esp_err_t select_result = ESP_OK;
uint16_t selected_sample = 0;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}
class Root : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
class SamplePickerTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* display = lv_display_create(1280, 720);
            lv_display_set_buffers(
                display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display, Flush);
            wavex_ui::UINavigator::instance().push(std::make_shared<Root>());
            initialized = true;
        }
        for (unsigned i = 0; i < samples.size(); ++i) {
            samples[i] = {};
            samples[i].sample_id = static_cast<uint16_t>(i + 1);
            samples[i].flags = SAMPLE_META_RESIDENT;
            samples[i].sample_rate = 48000;
            samples[i].total_frames = 48000;
            samples[i].end_frame = 48000;
            samples[i].channels = 1;
            samples[i].bits_per_sample = 16;
            std::snprintf(samples[i].name, sizeof(samples[i].name), "sample-%u.wav", i + 1);
        }
        first = requested = 0;
        mutations = 0;
        binding = {};
        binding.track = 4;
        binding_ready = false;
        select_result = ESP_OK;
        test_sample_session = {1, 1};
        removed = false;
        alive = deliver = true;
        wavex_ui::setCurrentSampleId(9);
        wavex_ui::setCurrentTrack(4);
        page = std::make_shared<wavex_ui::UISampleManagerPage>(true);
        wavex_ui::UINavigator::instance().push(page);
    }
    void TearDown() override {
        if (wavex_ui::UINavigator::instance().active() == page)
            wavex_ui::UINavigator::instance().pop();
        EXPECT_EQ(mutations, 0u);
        EXPECT_EQ(wavex_ui::getCurrentTrack(), 4u);
    }
    void Press(unsigned i) {
        auto keys = page->getSoftkeys();
        ASSERT_TRUE(keys[i].onPress);
        keys[i].onPress();
    }
    void Next() { page->onInput({wavex_ui::InputType::EncoderRight}); }
    std::shared_ptr<wavex_ui::UISampleManagerPage> page;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
bool inter_mcu_get_sample_meta(uint16_t id, SampleMetadata* out) {
    if (removed || id == 0 || id > samples.size())
        return false;
    *out = samples[id - 1];
    return true;
}
size_t inter_mcu_get_sample_meta_page(SampleMetadata* out,
                                      size_t cap,
                                      uint16_t* total,
                                      uint16_t* start) {
    *total = static_cast<uint16_t>(samples.size());
    *start = first;
    const auto count = std::min(cap, samples.size() - first);
    std::copy_n(samples.begin() + first, count, out);
    return count;
}
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    if (!binding_ready || track != binding.track)
        return false;
    *out = binding;
    return true;
}
esp_err_t inter_mcu_request_track_binding(uint8_t) {
    return ESP_OK;
}
esp_err_t inter_mcu_request_sample_meta_page(uint16_t start, uint8_t) {
    requested = start;
    if (deliver)
        first = start;
    return ESP_OK;
}
esp_err_t inter_mcu_request_sample_mem_status() {
    return ESP_OK;
}
uint32_t inter_mcu_sample_pool_revision() {
    return 1;
}
uint32_t inter_mcu_sample_cache_revision() {
    return revision;
}
esp_err_t inter_mcu_send_sample_select(uint16_t sample, uint8_t) {
    ++mutations;
    selected_sample = sample;
    return select_result;
}
esp_err_t inter_mcu_send_sample_unload(uint16_t) {
    ++mutations;
    return ESP_OK;
}
unsigned auditions = 0, stops = 0;
uint16_t audition_id = 0;
esp_err_t inter_mcu_send_sample_audition(uint16_t id) {
    ++auditions;
    audition_id = id;
    return ESP_OK;
}
esp_err_t inter_mcu_send_sample_stop_req() {
    ++stops;
    return ESP_OK;
}
TEST_F(SamplePickerTest, CancelPreservesSelectionAndHasNoDestructiveActions) {
    auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[5].label, "Select");
    EXPECT_FALSE(keys[1].onPress);
    EXPECT_FALSE(keys[3].onPress);
    EXPECT_FALSE(keys[4].onPress);
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    Next();
    Press(0);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 9u);
}
TEST_F(SamplePickerTest, SelectReturnsToEditorWithoutAssigningATrack) {
    Next();
    Press(5);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 2u);
    EXPECT_NE(wavex_ui::UINavigator::instance().active(), page);
}
TEST_F(SamplePickerTest, RemovedAndDisconnectedSamplesCannotBeSelected) {
    removed = true;
    Press(5);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 9u);
    removed = false;
    alive = false;
    Press(5);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 9u);
}
TEST_F(SamplePickerTest, InFlightPageCannotSelectAnOldRow) {
    for (unsigned i = 0; i < 7; ++i)
        Next();
    deliver = false;
    Next();
    ASSERT_EQ(requested, 8u);
    Press(5);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 9u);
    first = requested;
    ++revision;
    ticks += 300;
    lv_timer_handler();
    Next();
    Press(5);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 10u);
}

// The Memory view of Sample -> Samples (decision 19): Edit · New Voice · Unload · Audition,
// with slot 0 left to the tab's Memory / Card toggle. There is no Assign and no Back.
class MemoryViewTest : public SamplePickerTest {
   protected:
    void SetUp() override {
        SamplePickerTest::SetUp();
        wavex_ui::UINavigator::instance().pop();  // the picker page from the base fixture
        auto& nav = wavex_ui::UINavigator::instance();
        nav.setModeFactory(wavex_ui::UiMode::Sample, [] {
            ++mode_opens;
            return std::make_shared<wavex_ui::EditMarker>();
        });
        mode_opens = 0;
        wavex_ui::sample_editors_opened = wavex_ui::new_voices = 0;
        auditions = stops = 0;
        manager = std::make_shared<wavex_ui::UISampleManagerPage>();
        nav.push(manager);
        for (int i = 0; i < 40; ++i) {
            ticks += 50;
            lv_timer_handler();
        }
    }
    void TearDown() override {
        // The base fixture expects its picker on top; give it one.
        auto& nav = wavex_ui::UINavigator::instance();
        if (nav.active() == manager)
            nav.pop();
        page = std::make_shared<wavex_ui::UISampleManagerPage>(true);
        nav.push(page);
        SamplePickerTest::TearDown();
    }
    static inline unsigned mode_opens = 0;
    // Play on keys, or its Replace prompt's commit once the prompt owns the row.
    void PlayKey() {
        const auto keys = manager->getSoftkeys();
        (keys[5].label.empty() ? keys[1] : keys[5]).onPress();
    }
    std::shared_ptr<wavex_ui::UISampleManagerPage> manager;
};

TEST_F(MemoryViewTest, SoftkeysPrioritizePlayingAndVoiceAssignment) {
    const auto keys = manager->getSoftkeys();
    EXPECT_TRUE(keys[0].label.empty());  // the Samples tab's toggle goes here
    EXPECT_EQ(keys[1].label, "Play on keys");
    EXPECT_EQ(keys[2].label, "To Voice");
    EXPECT_EQ(keys[3].label, "Edit");
    EXPECT_EQ(keys[4].label, "Audition");
    for (const auto& key: keys) {
        EXPECT_NE(key.label, "Back");
        EXPECT_NE(key.label, "Assign");
    }
    for (const auto& key: manager->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
    // Encoders walk, so there is no Previous / Next anywhere; Shift holds Unload and Refresh.
    const auto shifted = manager->getShiftedSoftkeys();
    EXPECT_EQ(shifted[3].label, "Unload");
    EXPECT_EQ(shifted[5].label, "Refresh");
    EXPECT_TRUE(shifted[1].label.empty());
    EXPECT_TRUE(shifted[2].label.empty());
}

// Either encoder push opens the row.
TEST_F(MemoryViewTest, EitherPushEdits) {
    wavex_ui::setCurrentSampleId(0);
    wavex_ui::InputEvent push{};
    push.type = wavex_ui::InputType::ButtonPress;
    push.source_id = static_cast<uint8_t>(wavex_ui::PanelKey::NavBPush);
    manager->onInput(push);
    EXPECT_EQ(mode_opens, 1u);
}

TEST_F(MemoryViewTest, EditSetsTheSampleCursorAndOpensSampleEdit) {
    EXPECT_TRUE(manager->canEdit());
    wavex_ui::setCurrentSampleId(0);
    manager->getSoftkeys()[3].onPress();
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 1u);
    EXPECT_EQ(mode_opens, 1u);
    EXPECT_STREQ(wavex_ui::UINavigator::instance().active()->name(), "Sample edit");
    EXPECT_EQ(wavex_ui::UINavigator::instance().activeMode(), wavex_ui::UiMode::Sample);
}

// Select on the list is EDIT: nothing else on this page claims it.
TEST_F(MemoryViewTest, SelectIsEditAndMovesNothingElse) {
    manager->onInput({wavex_ui::InputType::EncoderRight});  // focus sample 2
    wavex_ui::setCurrentSampleId(0);
    wavex_ui::InputEvent select{};
    select.type = wavex_ui::InputType::ButtonPress;
    select.source_id = static_cast<uint8_t>(wavex_ui::PanelKey::NavAPush);
    manager->onInput(select);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 2u);
    EXPECT_EQ(mode_opens, 1u);
    EXPECT_EQ(mutations, 0u);
}

TEST_F(MemoryViewTest, ToVoiceOpensTheFocusedSampleWithKeysAsTheDefault) {
    manager->getSoftkeys()[2].onPress();
    EXPECT_EQ(wavex_ui::new_voices, 1u);
    EXPECT_TRUE(wavex_ui::new_voice_keyboard);
    EXPECT_EQ(wavex_ui::new_voice_sample, 1u);
    wavex_ui::UINavigator::instance().pop();
}

TEST_F(MemoryViewTest, UnloadAndAuditionActOnTheFocusedSample) {
    manager->getShiftedSoftkeys()[3].onPress();
    EXPECT_EQ(mutations, 1u);
    mutations = 0;  // the base fixture forbids mutations; this test made one on purpose
    manager->getSoftkeys()[4].onPress();
    EXPECT_EQ(auditions, 1u);
    EXPECT_EQ(audition_id, 1u);
    EXPECT_EQ(manager->getSoftkeys()[4].label, "Stop");
    manager->getSoftkeys()[4].onPress();
    EXPECT_EQ(stops, 1u);
    EXPECT_EQ(manager->getSoftkeys()[4].label, "Audition");
}

// A sample with no file on the card - a recorded take, a rendered edit - is marked.
TEST_F(MemoryViewTest, SamplesWithoutAFileOnTheCardAreMarkedUnsaved) {
    char out[512] = {};
    manager->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "focusunsaved=1"), nullptr) << out;  // "sample-1.wav": no path
    std::snprintf(samples[0].name, sizeof(samples[0].name), "/wavex/samples/kick.wav");
    ++revision;
    for (int i = 0; i < 8; ++i) {
        ticks += 300;
        lv_timer_handler();
    }
    std::memset(out, 0, sizeof(out));
    manager->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "focusunsaved=0"), nullptr) << out;
}

TEST_F(MemoryViewTest, PlayOnKeysBindsOnceAndWaitsForBackendConfirmation) {
    binding_ready = true;
    binding.state = TRACK_BINDING_EMPTY;
    PlayKey();
    EXPECT_EQ(mutations, 1u);
    EXPECT_EQ(selected_sample, 1);
    EXPECT_FALSE(manager->canLeave());
    PlayKey();
    EXPECT_EQ(mutations, 1u);
    ticks += 6000;
    lv_timer_handler();
    EXPECT_TRUE(manager->canLeave());
    EXPECT_EQ(mutations, 1u);  // timeout never replays the bind
    mutations = 0;
}
TEST_F(MemoryViewTest, OccupiedTrackRequiresExplicitReplacementAndCancelDoesNothing) {
    binding_ready = true;
    binding.state = TRACK_BINDING_PATCH;
    binding.voice_id = 100;
    binding.preset_id = 200;
    PlayKey();
    EXPECT_EQ(mutations, 0u);
    EXPECT_EQ(manager->getSoftkeys()[5].label, "Replace T5");  // commit in slot 5
    EXPECT_EQ(manager->getSoftkeys()[0].label, "Cancel");      // the prompt owns slot 0
    for (const auto& key: manager->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    manager->getSoftkeys()[0].onPress();
    EXPECT_EQ(mutations, 0u);
    PlayKey();
    PlayKey();
    EXPECT_EQ(mutations, 1u);
    ticks += 6000;
    lv_timer_handler();
    mutations = 0;
}
TEST_F(MemoryViewTest, ReplacementRefusesChangedBindingOrSessionAndUnplayableSample) {
    binding_ready = true;
    binding.state = TRACK_BINDING_PATCH;
    binding.voice_id = 100;
    PlayKey();
    binding.voice_id = 101;
    PlayKey();
    EXPECT_EQ(mutations, 0u);
    PlayKey();
    ++test_sample_session.epoch;
    PlayKey();
    EXPECT_EQ(mutations, 0u);
    samples[0].bits_per_sample = 24;
    PlayKey();
    EXPECT_EQ(mutations, 0u);
}
TEST_F(MemoryViewTest, FailedBindUnlocksPageWithoutClaimingSuccess) {
    binding_ready = true;
    binding.state = TRACK_BINDING_EMPTY;
    select_result = -1;
    PlayKey();
    EXPECT_TRUE(manager->canLeave());
    EXPECT_EQ(manager->getSoftkeys()[1].label, "Play on keys");
    EXPECT_EQ(mutations, 1u);
    mutations = 0;
}

TEST_F(MemoryViewTest, ConfirmedBindingOpensPlayKeysAndFailedReadbackDoesNot) {
    auto& nav = wavex_ui::UINavigator::instance();
    nav.setModeFactory(wavex_ui::UiMode::Play,
                       [] { return std::make_shared<wavex_ui::EditMarker>(); });
    binding_ready = true;
    binding.state = TRACK_BINDING_EMPTY;
    PlayKey();
    ticks += 300;
    lv_timer_handler();
    EXPECT_EQ(nav.active(), manager);
    binding.state = TRACK_BINDING_SAMPLE;
    binding.sample_id = selected_sample;
    binding.voice_id = 11;
    binding.preset_id = 12;
    ticks += 300;
    lv_timer_handler();
    EXPECT_EQ(nav.activeMode(), wavex_ui::UiMode::Play);
    EXPECT_NE(nav.active(), manager);
    EXPECT_EQ(wavex_ui::getCurrentSampleId(), 1);
    mutations = 0;
}
