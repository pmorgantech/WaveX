#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/multi_touch_input.h"
#include "ui/ui_allocation_page.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

#include <cstdlib>
#include <cstring>
#include <vector>

using namespace WaveX::Protocol;
namespace A = WaveX::Allocation;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0, flushes = 0;
bool alive = true;
AllocationOpMessage last_request{};
A::Policy backend_policy{};
bool backend_inherited = true;
bool backend_dirty = false;
// The Track binding every Track reports: one Preset with these Voice refs.
bool bound = true;
uint8_t bound_voice = 3;
uint32_t bound_voice_id = 30;
uint32_t backend_revision = 1;

uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    ++flushes;
    lv_display_flush_ready(d);
}
void Collect(lv_obj_t* root, const lv_obj_class_t* type, std::vector<lv_obj_t*>& out) {
    if (lv_obj_check_type(root, type))
        out.push_back(root);
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i)
        Collect(lv_obj_get_child(root, static_cast<int32_t>(i)), type, out);
}
lv_obj_t* FindLabel(lv_obj_t* root, const char* text) {
    std::vector<lv_obj_t*> labels;
    Collect(root, &lv_label_class, labels);
    for (auto* label: labels)
        if (!std::strcmp(lv_label_get_text(label), text))
            return label;
    return nullptr;
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Test root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
class AllocationPageTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* display = lv_display_create(UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
            lv_display_set_buffers(
                display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display, Flush);
            wavex_ui::UINavigator::instance().push(std::make_shared<EmptyPage>());
            initialized = true;
        }
        // touch_ is a fresh member every test, so it must be (re)initialised
        // every SetUp() - not just once - or later tests' Tap() calls read a
        // never-created indev and silently do nothing.
        ASSERT_TRUE(touch_.init(lv_display_get_default()));
        alive = true;
        last_request = {};
        backend_policy = {};
        backend_inherited = true;
        backend_dirty = false;
        backend_revision = 1;
        bound = true;
        bound_voice = 3;
        bound_voice_id = 30;
        wavex_ui::setCurrentTrack(0);
        wavex_ui::followCurrentTrack();
        page_ = std::make_shared<wavex_ui::UIAllocationPage>(ALLOC_TRACK);
        wavex_ui::UINavigator::instance().push(page_);
    }
    void TearDown() override {
        touch_.update(nullptr, 0);
        touch_.deinit();
        wavex_ui::UINavigator::instance().pop();
    }
    void Advance(int count = 1) {
        for (int i = 0; i < count; ++i) {
            tick += 50;
            lv_timer_handler();
            lv_refr_now(nullptr);
        }
    }
    void Tap(lv_obj_t* obj, int32_t dx = 0, int32_t dy = 0) {
        lv_obj_update_layout(obj);
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        wavex_ui::TouchContact c{3, {(a.x1 + a.x2) / 2 + dx, (a.y1 + a.y2) / 2 + dy}};
        touch_.update(&c, 1);
        touch_.update(nullptr, 0);
    }
    wavex_ui::MultiTouchInput touch_;
    std::shared_ptr<wavex_ui::UIAllocationPage> page_;
};
}  // namespace

bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_allocation(const AllocationOpMessage& request) {
    last_request = request;
    if (request.op == ALLOC_SET) {
        backend_policy = request.policy;
        backend_inherited = request.inherit;
        backend_dirty = true;
        ++backend_revision;
    } else if (request.op == ALLOC_APPLY || request.op == ALLOC_REVERT) {
        backend_dirty = false;
        ++backend_revision;
    }
    return ESP_OK;
}
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    if (!bound)
        return false;
    *out = TrackBindingMessage{};
    out->track = track;
    out->preset_slot = 1;
    out->preset_id = 10;
    out->pool_slot = bound_voice;
    out->voice_id = bound_voice_id;
    out->ref_count = 1;
    out->ref_voices[0] = bound_voice;
    return true;
}
bool inter_mcu_get_allocation(AllocationSyncMessage* out) {
    if (!last_request.request_id)
        return false;
    *out = AllocationSyncMessage{};
    out->request_id = last_request.request_id;
    out->completed_request_id = last_request.request_id;
    out->revision = backend_revision;
    out->track = last_request.track;
    out->voice = last_request.voice;
    out->voice_id = last_request.voice_id;
    out->valid = 1;
    out->scope = last_request.scope;
    out->dirty = backend_dirty ? 1 : 0;
    out->inherited = backend_inherited ? 1 : 0;
    out->loaded = 1;
    out->sound = backend_policy;
    out->track_policy = backend_policy;
    return true;
}

// Pins the new layout: three segmented fields (SETTINGS FROM, PLAY MODE,
// STEAL FROM) plus one Cycle (NOTE LIMIT: Auto, 1..8 is nine values, too
// many for a segmented well), each meeting the >=64px touch target rule, and
// the badge on the focused field (PLAY MODE, focus_ defaults to 1) lit.
TEST_F(AllocationPageTest, FourCardsUseSegmentedOrCycleControlsWithFullTouchTargets) {
    Advance(6);
    std::vector<lv_obj_t*> matrices, buttons;
    Collect(page_->root(), &lv_buttonmatrix_class, matrices);
    Collect(page_->root(), &lv_button_class, buttons);
    EXPECT_EQ(matrices.size(), 3u);
    EXPECT_EQ(buttons.size(), 1u);
    for (auto* matrix: matrices) {
        lv_obj_update_layout(matrix);
        EXPECT_GE(lv_obj_get_height(matrix), UI_TOUCH_TARGET_MIN);
    }
    lv_obj_update_layout(buttons[0]);
    EXPECT_GE(lv_obj_get_height(buttons[0]), UI_TOUCH_TARGET_MIN);

    lv_obj_t* badge2 = FindLabel(page_->root(), "E2");
    ASSERT_NE(badge2, nullptr);
    EXPECT_TRUE(lv_obj_has_state(badge2, LV_STATE_CHECKED));
    lv_obj_t* badge1 = FindLabel(page_->root(), "E1");
    ASSERT_NE(badge1, nullptr);
    EXPECT_FALSE(lv_obj_has_state(badge1, LV_STATE_CHECKED));
}

TEST_F(AllocationPageTest, UnchangedReadbackProducesZeroFlushesAfterSettling) {
    Advance(6);
    flushes = 0;
    Advance(20);
    EXPECT_EQ(flushes, 0u);
}

TEST_F(AllocationPageTest, PlayModeSegmentPressSendsAllocSetWithRequestedMode) {
    Advance(6);
    ASSERT_EQ(backend_policy.mode, A::PlayMode::Poly);
    std::vector<lv_obj_t*> matrices;
    Collect(page_->root(), &lv_buttonmatrix_class, matrices);
    ASSERT_EQ(matrices.size(), 3u);
    // Card order is SETTINGS FROM, PLAY MODE, NOTE LIMIT (Cycle), STEAL
    // FROM, so the second matrix belongs to PLAY MODE.
    lv_obj_t* mode_matrix = matrices[1];
    lv_obj_update_layout(mode_matrix);
    lv_area_t box;
    lv_obj_get_coords(mode_matrix, &box);
    const int32_t quarter = (box.x2 - box.x1) / 4;
    Tap(mode_matrix, quarter);  // right half: "Mono"
    EXPECT_EQ(last_request.op, ALLOC_SET);
    EXPECT_EQ(backend_policy.mode, A::PlayMode::Mono);
}

TEST_F(AllocationPageTest, VoiceLimitCyclePressSendsAllocSet) {
    Advance(6);
    ASSERT_EQ(backend_policy.limit, 0);
    std::vector<lv_obj_t*> buttons;
    Collect(page_->root(), &lv_button_class, buttons);
    ASSERT_EQ(buttons.size(), 1u);
    Tap(buttons[0]);
    EXPECT_EQ(last_request.op, ALLOC_SET);
    EXPECT_EQ(backend_policy.limit, 1);
}

// Stage 7a: Track scope addresses the Track; Sound scope addresses the cursor Voice.
TEST_F(AllocationPageTest, TrackScopeAddressesTheTrackAndNoVoice) {
    wavex_ui::setCurrentTrack(5);
    page_->onTrackChanged();
    Advance(6);
    EXPECT_EQ(last_request.scope, ALLOC_TRACK);
    EXPECT_EQ(last_request.track, 5);
    EXPECT_EQ(last_request.voice, 0);
    EXPECT_EQ(last_request.voice_id, 0u);
}

TEST_F(AllocationPageTest, SoundScopeAddressesTheCursorVoice) {
    wavex_ui::UINavigator::instance().pop();
    page_ = std::make_shared<wavex_ui::UIAllocationPage>(ALLOC_SOUND);
    wavex_ui::UINavigator::instance().push(page_);
    Advance(6);
    EXPECT_EQ(last_request.scope, ALLOC_SOUND);
    EXPECT_EQ(last_request.track, 0);
    EXPECT_EQ(last_request.voice, 3);
    EXPECT_EQ(last_request.voice_id, 30u);
    EXPECT_EQ(FindLabel(page_->root(), "Not on Track 1 - notes play Track 1's Preset"), nullptr);

    // The cursor moves to a Voice the Track does not play: the page follows it
    // and says notes still play the Track.
    wavex_ui::setCurrentVoice({9, 77, "Unassigned"});
    last_request = {};
    Advance(6);
    EXPECT_EQ(last_request.voice, 9);
    EXPECT_EQ(last_request.voice_id, 77u);
    EXPECT_EQ(last_request.track, 0);
    EXPECT_NE(FindLabel(page_->root(), "Not on Track 1 - notes play Track 1's Preset"), nullptr);
}

TEST_F(AllocationPageTest, SoundScopeWithoutAVoiceSendsNothing) {
    wavex_ui::clearCurrentVoice();
    wavex_ui::UINavigator::instance().pop();
    last_request = {};  // the fixture's Track-scope page already read
    page_ = std::make_shared<wavex_ui::UIAllocationPage>(ALLOC_SOUND);
    wavex_ui::UINavigator::instance().push(page_);
    Advance(6);
    EXPECT_EQ(last_request.request_id, 0u);
    EXPECT_NE(FindLabel(page_->root(), "No Voice selected"), nullptr);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(AllocationPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page_->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page_->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// Stage G: Revert is slot 4 and Apply the main commit in slot 5; Shift is empty.
TEST_F(AllocationPageTest, RevertIsSlotFourAndApplySlotFive) {
    const auto keys = page_->getSoftkeys();
    EXPECT_EQ(keys[4].label, "Revert");
    EXPECT_EQ(keys[5].label, "Apply");
    for (const auto& key: page_->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
}

// NAV_A picks the field, NAV_B changes it, a push moves on to the next field.
TEST_F(AllocationPageTest, NavAPicksTheFieldAndNavBChangesIt) {
    Advance(6);
    char buf[512];
    const auto focus = [&] {
        buf[0] = 0;
        page_->consoleState(buf, sizeof(buf), 0);
        const char* p = std::strstr(buf, "allocfocus=");
        return p ? std::atoi(p + 11) : -1;
    };
    ASSERT_EQ(focus(), 1);
    wavex_ui::InputEvent right{wavex_ui::InputType::EncoderRight};
    page_->onInput(right);
    EXPECT_EQ(focus(), 2);
    ASSERT_EQ(backend_policy.limit, 0);
    wavex_ui::InputEvent up{wavex_ui::InputType::EncoderUp};
    page_->onInput(up);
    EXPECT_EQ(last_request.op, ALLOC_SET);
    EXPECT_EQ(backend_policy.limit, 1);
    wavex_ui::InputEvent click{wavex_ui::InputType::EncoderClick};
    page_->onInput(click);
    EXPECT_EQ(focus(), 3);
}
