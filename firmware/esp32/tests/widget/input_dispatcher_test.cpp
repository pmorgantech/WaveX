#include "ui/input_dispatcher.h"

#include <gtest/gtest.h>

#include "ui/current_track.h"
#include "ui/display_manager.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

#include <climits>
#include <deque>
#include <vector>

using namespace wavex_ui;

namespace {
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
