#include "ui/input_dispatcher.h"

#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/display_manager.h"
#include "ui/transport_control.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

#include <climits>
#include <deque>
#include <vector>

using namespace wavex_ui;

namespace {
using namespace WaveX::Protocol;
// State behind the transport stubs (the global PLAY_STOP key).
std::vector<SeqTransportMessage> transport_sent;
std::vector<SeqPatternRequestMessage> page_requests;
std::vector<SeqSlotEditMessage> slot_edits;
bool link_alive = true;
bool transport_playing = false;
bool slot_page_ready = false;
SeqSlotPageMessage slot_page;
std::deque<InputEvent> queue;
size_t capacity = 0;
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
class ControlsPage : public UIPage {
   public:
    const char* name() const override { return "Controls"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    void onInput(const InputEvent& event) override { events.push_back(event.steps()); }
    EncoderBindings encoderBindings() override {
        EncoderBindings result{};
        for (uint8_t i = 0; i < result.size(); ++i) {
            result[i].owner = this;
            result[i].parameter = i;
            result[i].coarse_step = 1;
            result[i].enabled = true;
            result[i].onSteps = [](void* owner, uint8_t index, int steps) {
                auto& page = *static_cast<ControlsPage*>(owner);
                page.pots[index] += steps;
                page.pot_track = getCurrentTrack();
            };
        }
        return result;
    }
    std::vector<int> events;
    std::array<int, 4> pots{};
    uint8_t pot_track = 0;
};
class InputDispatcherTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            auto* display = lv_display_create(UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
            lv_display_set_buffers(
                display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t*, uint8_t*) {
                lv_display_flush_ready(d);
            });
            UINavigator::instance().push(std::make_shared<ControlsPage>());
            initialized = true;
        }
        queue.clear();
        setCurrentTrack(0);
        transport_sent.clear();
        page_requests.clear();
        slot_edits.clear();
        link_alive = true;
        transport_playing = false;
        slot_page_ready = false;
        resetTransportControl();
        page = std::make_shared<ControlsPage>();
        UINavigator::instance().push(page);
        input.setActiveContext(std::make_shared<UIContext>(
            "test", [](const InputEvent& evt) { UINavigator::instance().active()->onInput(evt); }));
    }
    void TearDown() override {
        queue.clear();
        input.setActiveContext(nullptr);
        UINavigator::instance().pop();
    }
    void FillQueue() {
        for (unsigned i = 0; i < 64; ++i)
            ASSERT_TRUE(input.post(InputEvent{InputType::TouchMove}));
        ASSERT_EQ(queue.size(), 64u);
    }
    InputDispatcher& input = InputDispatcher::instance();
    std::shared_ptr<ControlsPage> page;
};
}  // namespace

QueueHandle_t xQueueCreate(size_t length, size_t item_size) {
    EXPECT_EQ(item_size, sizeof(InputEvent));
    capacity = length;
    return &queue;
}
BaseType_t xQueueSend(QueueHandle_t, const void* value, TickType_t) {
    if (queue.size() == capacity)
        return 0;
    queue.push_back(*static_cast<const InputEvent*>(value));
    return pdTRUE;
}
BaseType_t xQueueSendFromISR(QueueHandle_t q, const void* value, BaseType_t*) {
    return xQueueSend(q, value, 0);
}
BaseType_t xQueueReceive(QueueHandle_t, void* out, TickType_t) {
    if (queue.empty())
        return 0;
    *static_cast<InputEvent*>(out) = queue.front();
    queue.pop_front();
    return pdTRUE;
}
int inter_mcu_request_track_binding(uint8_t) {
    return 0;
}
bool inter_mcu_backend_link_alive() {
    return link_alive;
}
esp_err_t inter_mcu_send_seq_transport(const SeqTransportMessage& message) {
    transport_sent.push_back(message);
    return ESP_OK;
}
bool inter_mcu_get_seq_playhead(SeqPlayheadMessage* out) {
    *out = SeqPlayheadMessage{};
    out->playing = transport_playing ? 1 : 0;
    return true;
}
bool inter_mcu_get_seq_slot_page(SeqSlotPageMessage* out) {
    if (slot_page_ready)
        *out = slot_page;
    return slot_page_ready;
}
esp_err_t inter_mcu_send_seq_slot_edit(const SeqSlotEditMessage& message) {
    slot_edits.push_back(message);
    return ESP_OK;
}
esp_err_t inter_mcu_request_seq_slot_page(const SeqPatternRequestMessage& request) {
    page_requests.push_back(request);
    return ESP_OK;
}
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui

TEST_F(InputDispatcherTest, FullQueueCannotDiscardRepeatedEncodersOrFourPots) {
    FillQueue();
    const auto drops = input.droppedEvents();
    const auto activity = DisplayManager::instance().activity_count;
    input.processPolled(5, 9, {1, -2, 3, -4});
    input.processPolled(-3, -5, {-2, 4, -6, 8});
    EXPECT_EQ(page->events, (std::vector<int>{5, 2, -3, -1}));
    EXPECT_EQ(page->pots, (std::array<int, 4>{-1, 2, -3, 4}));
    EXPECT_EQ(input.droppedEvents(), drops);
    EXPECT_EQ(DisplayManager::instance().activity_count, activity + 12);
    EXPECT_EQ(queue.size(), 64u);
    input.processAll();
    page->events.clear();
    input.processPolled(0, 0, {});
    EXPECT_TRUE(page->events.empty());  // Draining cannot replay accepted motion.
}

TEST_F(InputDispatcherTest, OlderNavigationIsAppliedBeforePolledMovement) {
    auto next = std::make_shared<ControlsPage>();
    UINavigator::instance().push(next);
    InputEvent back{InputType::KeyPress};
    back.source_id = static_cast<uint8_t>(PanelKey::Back);
    InputEvent track{InputType::KeyPress};
    track.source_id = static_cast<uint8_t>(PanelKey::TrackNext);
    ASSERT_TRUE(input.post(back));
    ASSERT_TRUE(input.post(track));
    input.processAll();
    input.processPolled(-4, 4, {2, 0, 0, 0});
    EXPECT_EQ(page->events, (std::vector<int>{-4, 1}));
    EXPECT_EQ(page->pots[0], 2);
    EXPECT_EQ(page->pot_track, 1);
    EXPECT_TRUE(next->events.empty());
    EXPECT_EQ(next->pots[0], 0);
}

TEST_F(InputDispatcherTest, FractionalDetentsSurviveReversalWithoutExtraSteps) {
    input.processPolled(0, 3, {});
    input.processPolled(0, -2, {});
    EXPECT_TRUE(page->events.empty());
    input.processPolled(0, -5, {});
    input.processPolled(0, 4, {});
    EXPECT_EQ(page->events, (std::vector<int>{-1, 1}));
}

TEST_F(InputDispatcherTest, ExtremeCountsSaturateWithoutChangingDirectionOrReplaying) {
    const auto drops = input.droppedEvents();
    input.processPolled(INT32_MIN, INT32_MAX, {INT16_MIN, INT16_MAX, 0, 0});
    EXPECT_EQ(page->events, (std::vector<int>{-INT16_MAX, INT16_MAX}));
    EXPECT_EQ(page->pots[0], -INT16_MAX);
    EXPECT_EQ(page->pots[1], INT16_MAX);
    EXPECT_EQ(input.droppedEvents(), drops + 3);
    page->events.clear();
    input.processPolled(0, -3, {});  // Retire only the fractional remainder.
    EXPECT_TRUE(page->events.empty());
}

namespace {
InputEvent keyPress(PanelKey key) {
    InputEvent event{InputType::KeyPress};
    event.source_id = static_cast<uint8_t>(key);
    return event;
}
void provideSettings(
    uint32_t request_id, uint16_t tempo, uint8_t clock, uint8_t mode, uint8_t read_only = 0) {
    slot_page = SeqSlotPageMessage{};
    slot_page.epoch = 1;
    slot_page.pattern = 5;
    slot_page.read_only = read_only;
    slot_page.page.request_id = request_id;
    slot_page.page.valid = 1;
    slot_page.page.tempo_bpm_x100 = tempo;
    slot_page.page.clock_source = clock;
    slot_page.page.input_mode = mode;
    slot_page.page.quantize = 2;
    slot_page_ready = true;
}
}  // namespace

TEST_F(InputDispatcherTest, PlayStopStartsTransportFromAnyPageAndIsNotForwarded) {
    provideSettings(77, 9500, SEQ_CLOCK_INTERNAL, SEQ_INPUT_STEP_RECORD);
    ASSERT_TRUE(input.post(keyPress(PanelKey::PlayStop)));
    input.processAll();  // a pass that sees the Daisy's settings, then the key
    ASSERT_EQ(transport_sent.size(), 1u);
    EXPECT_EQ(transport_sent[0].command, SEQ_TRANSPORT_PLAY);
    EXPECT_EQ(transport_sent[0].tempo_bpm_x100, 9500);
    EXPECT_EQ(transport_sent[0].input_mode, SEQ_INPUT_STEP_RECORD);
    EXPECT_EQ(transport_sent[0].quantize, 2);
    EXPECT_TRUE(page_requests.empty());
    EXPECT_TRUE(page->events.empty());  // the key never reached the page
}

TEST_F(InputDispatcherTest, PlayStopStopsAPlayingTransportWithoutSettings) {
    transport_playing = true;
    ASSERT_TRUE(input.post(keyPress(PanelKey::PlayStop)));
    input.processAll();
    ASSERT_EQ(transport_sent.size(), 1u);
    EXPECT_EQ(transport_sent[0].command, SEQ_TRANSPORT_STOP);
    EXPECT_TRUE(page_requests.empty());
}

TEST_F(InputDispatcherTest, PlayStopWaitsForSettingsWhenNoneAreKnown) {
    ASSERT_TRUE(input.post(keyPress(PanelKey::PlayStop)));
    input.processAll();
    EXPECT_TRUE(transport_sent.empty());
    ASSERT_EQ(page_requests.size(), 1u);
    EXPECT_TRUE(transportPlayPending());
    provideSettings(page_requests[0].request_id, 10100, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY);
    input.processAll();
    ASSERT_EQ(transport_sent.size(), 1u);
    EXPECT_EQ(transport_sent[0].command, SEQ_TRANSPORT_PLAY);
    EXPECT_EQ(transport_sent[0].tempo_bpm_x100, 10100);
    EXPECT_EQ(transport_sent[0].clock_source, SEQ_CLOCK_MIDI);
    EXPECT_FALSE(transportPlayPending());
}

TEST_F(InputDispatcherTest, PlayStopDoesNothingWithTheLinkDown) {
    link_alive = false;
    ASSERT_TRUE(input.post(keyPress(PanelKey::PlayStop)));
    input.processAll();
    EXPECT_TRUE(transport_sent.empty());
    EXPECT_TRUE(page_requests.empty());
    EXPECT_TRUE(page->events.empty());
}

// REC is global sequencer record (decision 15): the Notes page's two messages, from any
// page, and never forwarded to the page.
TEST_F(InputDispatcherTest, RecArmsLiveRecordOnTheCurrentTrackFromAnyPage) {
    setCurrentTrack(6);
    provideSettings(88, 9000, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY);
    ASSERT_TRUE(input.post(keyPress(PanelKey::Rec)));
    input.processAll();
    ASSERT_EQ(slot_edits.size(), 1u);
    EXPECT_EQ(slot_edits[0].edit.op, SEQ_OP_RECORD_TARGET);
    EXPECT_EQ(slot_edits[0].edit.track, 6);  // the current Track, not Track 1
    EXPECT_EQ(slot_edits[0].epoch, 1u);      // scoped to the Pattern the settings came from
    EXPECT_EQ(slot_edits[0].pattern, 5);
    ASSERT_EQ(transport_sent.size(), 1u);
    EXPECT_EQ(transport_sent[0].command, SEQ_TRANSPORT_CONFIGURE);
    EXPECT_EQ(transport_sent[0].input_mode, SEQ_INPUT_LIVE_RECORD);
    EXPECT_EQ(transport_sent[0].tempo_bpm_x100, 9000);
    EXPECT_TRUE(recordArmed());         // the REC LED follows at once
    EXPECT_TRUE(page->events.empty());  // the key never reached the page
}

TEST_F(InputDispatcherTest, RecDisarmsARecordModeAndLeavesTheTransportAlone) {
    provideSettings(89, 12000, SEQ_CLOCK_INTERNAL, SEQ_INPUT_STEP_RECORD);
    transport_playing = true;
    ASSERT_TRUE(input.post(keyPress(PanelKey::Rec)));
    input.processAll();
    EXPECT_TRUE(slot_edits.empty());  // nothing to retarget when disarming
    ASSERT_EQ(transport_sent.size(), 1u);
    EXPECT_EQ(transport_sent[0].command, SEQ_TRANSPORT_CONFIGURE);  // not STOP
    EXPECT_EQ(transport_sent[0].input_mode, SEQ_INPUT_PLAY);
    EXPECT_FALSE(recordArmed());
}

TEST_F(InputDispatcherTest, RecPressedTwiceArmsThenDisarms) {
    provideSettings(90, 12000, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY);
    ASSERT_TRUE(input.post(keyPress(PanelKey::Rec)));
    input.processAll();
    ASSERT_TRUE(input.post(keyPress(PanelKey::Rec)));
    input.processAll();
    ASSERT_EQ(transport_sent.size(), 2u);
    EXPECT_EQ(transport_sent[0].input_mode, SEQ_INPUT_LIVE_RECORD);
    EXPECT_EQ(transport_sent[1].input_mode, SEQ_INPUT_PLAY);
    EXPECT_FALSE(recordArmed());
}

TEST_F(InputDispatcherTest, RecWaitsForSettingsWhenNoneAreKnown) {
    setCurrentTrack(2);
    ASSERT_TRUE(input.post(keyPress(PanelKey::Rec)));
    input.processAll();
    EXPECT_TRUE(transport_sent.empty());
    ASSERT_EQ(page_requests.size(), 1u);
    EXPECT_TRUE(transportRecordPending());
    EXPECT_FALSE(transportPlayPending());
    provideSettings(page_requests[0].request_id, 10100, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY);
    input.processAll();
    ASSERT_EQ(slot_edits.size(), 1u);
    EXPECT_EQ(slot_edits[0].edit.track, 2);
    ASSERT_EQ(transport_sent.size(), 1u);
    EXPECT_EQ(transport_sent[0].input_mode, SEQ_INPUT_LIVE_RECORD);
    EXPECT_EQ(transport_sent[0].clock_source, SEQ_CLOCK_MIDI);
    EXPECT_FALSE(transportRecordPending());
}

TEST_F(InputDispatcherTest, RecIsRefusedWhileASongPlaysAndWithTheLinkDown) {
    provideSettings(91, 12000, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 1);
    ASSERT_TRUE(input.post(keyPress(PanelKey::Rec)));
    input.processAll();
    EXPECT_TRUE(slot_edits.empty());
    EXPECT_TRUE(transport_sent.empty());
    EXPECT_FALSE(recordArmed());

    resetTransportControl();
    link_alive = false;
    ASSERT_TRUE(input.post(keyPress(PanelKey::Rec)));
    input.processAll();
    EXPECT_TRUE(slot_edits.empty());
    EXPECT_TRUE(transport_sent.empty());
    EXPECT_TRUE(page_requests.empty());
    EXPECT_TRUE(page->events.empty());  // still not forwarded
}

TEST_F(InputDispatcherTest, PlayStopAndRecDoNotDisturbEachOther) {
    provideSettings(92, 9500, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY);
    ASSERT_TRUE(input.post(keyPress(PanelKey::Rec)));
    ASSERT_TRUE(input.post(keyPress(PanelKey::PlayStop)));
    input.processAll();
    ASSERT_EQ(transport_sent.size(), 2u);
    EXPECT_EQ(transport_sent[0].command, SEQ_TRANSPORT_CONFIGURE);
    EXPECT_EQ(transport_sent[1].command, SEQ_TRANSPORT_PLAY);
    EXPECT_EQ(transport_sent[1].input_mode, SEQ_INPUT_LIVE_RECORD);  // PLAY keeps the armed mode
}

TEST_F(InputDispatcherTest, PadKeysStillGoToThePage) {
    ASSERT_TRUE(input.post(keyPress(PanelKey::Pad1)));
    input.processAll();
    EXPECT_EQ(page->events.size(), 1u);
}
