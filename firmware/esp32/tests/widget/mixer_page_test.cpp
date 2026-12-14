#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/mixer_solo.h"
#include "ui/ui_mixer_page.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 720];
uint32_t tick = 0, flushes = 0;
bool alive = true, respond = true;
WaveX::Protocol::MixStateRequest request;
std::array<WaveX::Protocol::MixStateMessage, 17> targets;
uint16_t solo_mask = 0;
bool meters_fresh = false;
unsigned subscriptions = 0, unsubscriptions = 0;
WaveX::Protocol::MixMetersMessage meters;
std::array<bool, 16> binding_known{};
std::array<WaveX::Protocol::TrackBindingMessage, 16> bindings{};
// Scenes: the Daisy's side of MSG_SCENE_OP / MSG_SCENE_STATUS.
WaveX::Protocol::SceneStatusMessage scene_status;
std::vector<WaveX::Protocol::SceneOpMessage> scene_mutations;
uint32_t scene_read_id = 0;
bool scene_respond = true, scene_fail_send = false;
uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    ++flushes;
    lv_display_flush_ready(d);
}
unsigned Index(uint8_t track) {
    return track == 0xff ? 16u : track;
}
void Collect(lv_obj_t* root, const lv_obj_class_t* type, std::vector<lv_obj_t*>& out) {
    if (lv_obj_check_type(root, type))
        out.push_back(root);
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i)
        Collect(lv_obj_get_child(root, static_cast<int32_t>(i)), type, out);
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
class MixerPageTest : public ::testing::Test {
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
            wavex_ui::UINavigator::instance().push(std::make_shared<EmptyPage>());
            initialized = true;
        }
        alive = respond = true;
        meters_fresh = false;
        subscriptions = unsubscriptions = 0;
        targets = {};
        request = {};
        binding_known = {};
        bindings = {};
        scene_status = {};
        scene_mutations.clear();
        scene_respond = true;
        scene_fail_send = false;
        wavex_ui::mixerSolo.Select(0xff);
        wavex_ui::setCurrentTrack(0);
        page_ = std::make_shared<wavex_ui::UIMixerPage>();
        wavex_ui::UINavigator::instance().push(page_);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(int count = 20) {
        for (int i = 0; i < count; ++i) {
            tick += 50;
            lv_timer_handler();
            lv_refr_now(nullptr);
        }
    }
    bool Command(const char* command) {
        char out[256];
        return page_->consoleCommand(command, out, sizeof(out));
    }
    // A shifted-row key by index; the row is what the bar shows while Shift is latched.
    void Shifted(unsigned key) {
        const auto keys = page_->getShiftedSoftkeys();
        ASSERT_TRUE(keys[key].enabled) << keys[key].label;
        ASSERT_TRUE(keys[key].onPress);
        keys[key].onPress();
        Advance(1);
    }
    // A normal-row key by index.
    void Key(unsigned key) {
        const auto keys = page_->getSoftkeys();
        ASSERT_TRUE(keys[key].enabled) << keys[key].label;
        ASSERT_TRUE(keys[key].onPress);
        keys[key].onPress();
        Advance(1);
    }
    void Scenes() { ASSERT_TRUE(Command("SCENES")); }
    std::shared_ptr<wavex_ui::UIMixerPage> page_;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_request_mix_state(const WaveX::Protocol::MixStateRequest& r) {
    request = r;
    return 0;
}
bool inter_mcu_get_mix_state(WaveX::Protocol::MixStateMessage* out) {
    if (!respond || !request.request_id)
        return false;
    *out = targets[Index(request.track)];
    out->request_id = request.request_id;
    out->track = request.track;
    out->valid = 1;
    return true;
}
esp_err_t inter_mcu_request_track_binding(uint8_t) {
    return ESP_OK;
}
esp_err_t inter_mcu_send_scene_op(const WaveX::Protocol::SceneOpMessage& request) {
    using namespace WaveX::Protocol;
    if (scene_fail_send)
        return -1;
    scene_read_id = request.request_id;
    if (request.op != SCENE_GET) {
        scene_mutations.push_back(request);
        scene_status.busy = 1;
        scene_status.active_request_id = request.request_id;
    }
    return ESP_OK;
}
bool inter_mcu_get_scene_status(WaveX::Protocol::SceneStatusMessage* out) {
    if (!scene_respond)
        return false;
    *out = scene_status;
    out->request_id = scene_read_id;
    return true;
}
// Matches tests/widget/stubs/inter_mcu.h's declaration (no max_age_ms
// parameter - the same two-argument form sample_picker_page_test.cpp and
// play_page_test.cpp already stub).
bool inter_mcu_get_track_binding(uint8_t track, WaveX::Protocol::TrackBindingMessage* out) {
    if (track >= 16 || !binding_known[track])
        return false;
    *out = bindings[track];
    return true;
}
esp_err_t inter_mcu_send_mix_op(uint8_t op, uint8_t track, uint16_t value) {
    using namespace WaveX::Protocol;
    if (op == MIX_OP_SUB_METERS)
        ++subscriptions;
    else if (op == MIX_OP_UNSUB_METERS)
        ++unsubscriptions;
    else if (op == MIX_OP_SET_SOLO_MASK)
        solo_mask = value;
    else if (op == MIX_OP_SET_GAIN || op == MIX_OP_SET_MASTER)
        targets[Index(track)].gain = value;
    else if (op == MIX_OP_SET_PAN)
        targets[Index(track)].pan = value;
    else if (op == MIX_OP_SET_MUTE)
        targets[Index(track)].mute = static_cast<uint8_t>(value);
    return 0;
}
TEST_F(MixerPageTest, LayoutHasNineFadersAndControlsRequireFreshReadback) {
    std::vector<lv_obj_t*> faders;
    Collect(page_->root(), &lv_slider_class, faders);
    ASSERT_EQ(faders.size(), 9u);
    EXPECT_FALSE(Command("LEVEL 5000"));
    Advance();
    // Tracks 1-8 / Tracks 9-16 paging now lives in the header, not a softkey.
    // The Track halves are softkey 1 (the header strip belongs to Play mode's tabs).
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Tracks 9-16");
    std::vector<lv_obj_t*> buttons;
    Collect(page_->root(), &lv_button_class, buttons);
    int ms_buttons = 0;
    for (auto* button: buttons) {
        lv_obj_update_layout(button);
        lv_area_t box;
        lv_obj_get_coords(button, &box);
        if (lv_area_get_height(&box) == 52)
            ++ms_buttons;
    }
    EXPECT_EQ(ms_buttons, 16);  // Mute + Solo for each of the 8 Track strips
    if (const char* path = std::getenv("WAVEX_MIXER_PREVIEW")) {
        FILE* image = std::fopen(path, "wb");
        ASSERT_NE(image, nullptr);
        std::fprintf(image, "P6\n1280 720\n255\n");
        for (uint16_t pixel: pixels) {
            const unsigned char rgb[] = {
                static_cast<unsigned char>(((pixel >> 11) & 31) * 255 / 31),
                static_cast<unsigned char>(((pixel >> 5) & 63) * 255 / 63),
                static_cast<unsigned char>((pixel & 31) * 255 / 31)};
            std::fwrite(rgb, 1, sizeof(rgb), image);
        }
        EXPECT_EQ(std::fclose(image), 0);
    }
    lv_obj_update_layout(page_->root());
    lv_area_t bounds;
    lv_obj_get_coords(page_->root(), &bounds);
    for (auto* fader: faders) {
        lv_area_t box;
        lv_obj_get_coords(fader, &box);
        EXPECT_GE(lv_area_get_width(&box), 44);
        EXPECT_GE(box.x1, bounds.x1);
        EXPECT_LE(box.x2, bounds.x2);
        EXPECT_GE(box.y1, bounds.y1);
        EXPECT_LE(box.y2, bounds.y2);
        EXPECT_FALSE(lv_obj_has_state(fader, LV_STATE_DISABLED));
    }
    ASSERT_TRUE(Command("SELECT 0"));  // master
    ASSERT_TRUE(Command("LEVEL 5400"));
    EXPECT_EQ(targets[16].gain, 5400);
    EXPECT_FALSE(Command("LEVEL 5300"));  // wait for this edit's readback
    Advance();
    EXPECT_TRUE(Command("LEVEL 5300"));
    respond = false;
    Advance(50);
    EXPECT_FALSE(Command("LEVEL 5200"));
    alive = false;
    Advance();
    for (auto* fader: faders)
        EXPECT_TRUE(lv_obj_has_state(fader, LV_STATE_DISABLED));
}
TEST_F(MixerPageTest, PagingPreservesTrackIdentityAndSoloDoesNotOverwriteMutes) {
    Advance();
    ASSERT_TRUE(Command("MUTE 1"));
    Advance();
    ASSERT_TRUE(Command("SOLO 1"));
    EXPECT_EQ(solo_mask, 1);
    EXPECT_TRUE(wavex_ui::mixerSolo.Contains(0));
    EXPECT_EQ(targets[0].mute, 1);
    ASSERT_TRUE(Command("SELECT 16"));
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 15);
    // Crossing halves via a console SELECT still keeps the half softkey in sync.
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Tracks 1-8");
    EXPECT_FALSE(Command("LEVEL 5400"));
    Advance();
    ASSERT_TRUE(Command("LEVEL 5400"));
    EXPECT_EQ(targets[15].gain, 5400);
    EXPECT_EQ(targets[0].gain, 6000);
    ASSERT_TRUE(Command("SOLO 1"));
    EXPECT_EQ(solo_mask, 0x8000);
    EXPECT_EQ(targets[0].mute, 1);
}
TEST_F(MixerPageTest, UnchangedMixerSnapshotsDoNotRedrawAndExitDeletesTimer) {
    Advance(40);
    flushes = 0;
    Advance(20);
    EXPECT_EQ(flushes, 0u);
    wavex_ui::UINavigator::instance().pop();
    request = {};
    Advance(20);
    EXPECT_EQ(request.request_id, 0u);
}

bool inter_mcu_get_mix_meters(WaveX::Protocol::MixMetersMessage* out) {
    *out = meters;
    return meters_fresh;
}
TEST_F(MixerPageTest, MetersRenewWhileVisibleAndClearStaleLevels) {
    meters_fresh = true;
    meters = {};
    meters.peak[0] = 100;
    Advance(30);
    EXPECT_GE(subscriptions, 2u);
    std::vector<lv_obj_t*> bars;
    Collect(page_->root(), &lv_bar_class, bars);
    ASSERT_EQ(bars.size(), 8u);
    EXPECT_EQ(lv_bar_get_value(bars[0]), 100);
    EXPECT_EQ(lv_bar_get_value(bars[7]), 0);
    meters_fresh = false;
    Advance();
    EXPECT_EQ(lv_bar_get_value(bars[0]), 0);
    wavex_ui::UINavigator::instance().pop();
    EXPECT_EQ(unsubscriptions, 1u);
    const auto previous = subscriptions;
    Advance(30);
    EXPECT_EQ(subscriptions, previous);
}

esp_err_t inter_mcu_send_project_op(const WaveX::Protocol::ProjectOpMessage&) {
    return ESP_OK;
}
TEST_F(MixerPageTest, ShowsKnownVoiceBindingAndFallsBackWhenUnbound) {
    binding_known[0] = true;
    std::strncpy(bindings[0].name, "Kit A", sizeof(bindings[0].name) - 1);
    Advance();
    std::vector<lv_obj_t*> labels;
    Collect(page_->root(), &lv_label_class, labels);
    bool found_bound = false, found_empty = false;
    for (auto* label: labels) {
        const char* text = lv_label_get_text(label);
        if (!std::strcmp(text, "Kit A"))
            found_bound = true;
        if (!std::strcmp(text, "Empty"))
            found_empty = true;
    }
    EXPECT_TRUE(found_bound);  // Track 1's binding is cheap to show
    EXPECT_TRUE(found_empty);  // an unbound Track says so honestly
}
TEST_F(MixerPageTest, ClearSolosOnlyEnabledWhileASoloIsActiveAndSendsAnEmptyMask) {
    auto softkeys = page_->getSoftkeys();
    EXPECT_FALSE(softkeys[2].enabled);
    Advance();
    ASSERT_TRUE(Command("MUTE 1"));
    Advance();
    ASSERT_TRUE(Command("SOLO 1"));
    EXPECT_TRUE(wavex_ui::mixerSolo.Active());
    softkeys = page_->getSoftkeys();
    ASSERT_TRUE(softkeys[2].enabled);
    softkeys[2].onPress();
    EXPECT_EQ(solo_mask, 0u);
    EXPECT_FALSE(wavex_ui::mixerSolo.Active());
}

// There is no Back softkey: Back is the BACK key and the header icon (decision 18).
TEST_F(MixerPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page_->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page_->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

TEST_F(MixerPageTest, HalfSoftkeyTogglesTheTracksShown) {
    Advance();
    auto keys = page_->getSoftkeys();
    ASSERT_TRUE(keys[0].enabled);
    keys[0].onPress();
    Advance(2);
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Tracks 1-8");
    page_->getSoftkeys()[0].onPress();
    Advance(2);
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Tracks 9-16");
}

// Scenes are Mixer snapshots (decision 20). The Scenes key opens a view with Mixer (0), Recall
// (1) and Store (5); Clear... is the one Shift key; no < Slot / Slot > keys exist.
TEST_F(MixerPageTest, SceneKeysLiveInTheScenesViewAndClearOnItsShiftRow) {
    Advance();
    auto keys = page_->getSoftkeys();
    EXPECT_EQ(keys[3].label, "Scenes");
    for (const auto& key: keys) {
        EXPECT_NE(key.label, "Store");
        EXPECT_NE(key.label, "< Slot");
    }
    for (const auto& key: page_->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());  // nothing rare outside the Scenes view
    Key(3);
    keys = page_->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Mixer");
    EXPECT_EQ(keys[1].label, "Recall");
    EXPECT_EQ(keys[5].label, "Store");
    EXPECT_TRUE(keys[5].enabled);
    EXPECT_FALSE(keys[1].enabled);  // an empty slot has nothing to recall
    for (unsigned i: {2u, 3u, 4u})
        EXPECT_TRUE(keys[i].label.empty()) << i;
    const auto shifted = page_->getShiftedSoftkeys();
    EXPECT_EQ(shifted[4].label, "Clear...");
    EXPECT_FALSE(shifted[4].enabled);
    for (unsigned i: {0u, 1u, 2u, 3u, 5u})
        EXPECT_TRUE(shifted[i].label.empty()) << i;
    Key(0);  // back to the strips
    EXPECT_EQ(page_->getSoftkeys()[3].label, "Scenes");
}

TEST_F(MixerPageTest, StoreWaitsForTheCorrelatedCompletionAndEnablesRecall) {
    using namespace WaveX::Protocol;
    Advance();
    Scenes();
    Key(5);
    ASSERT_EQ(scene_mutations.size(), 1u);
    EXPECT_EQ(scene_mutations[0].op, SCENE_STORE);
    EXPECT_EQ(scene_mutations[0].slot, 0);
    EXPECT_STREQ(scene_mutations[0].name, "Scene 1");
    EXPECT_FALSE(page_->getSoftkeys()[5].enabled);  // in flight
    scene_status.busy = 0;
    scene_status.active_request_id = 0;
    scene_status.completed_request_id = scene_mutations[0].request_id + 200;  // someone else's
    scene_status.completed_op = SCENE_STORE;
    Advance(6);
    EXPECT_FALSE(page_->getSoftkeys()[5].enabled);
    scene_status.completed_request_id = scene_mutations[0].request_id;
    scene_status.used_mask = 1;
    std::strcpy(scene_status.names[0], "Scene 1");
    Advance(6);
    EXPECT_TRUE(page_->getSoftkeys()[5].enabled);
    EXPECT_TRUE(page_->getSoftkeys()[1].enabled);
    EXPECT_TRUE(page_->getShiftedSoftkeys()[4].enabled);
}

// A replace or clear is a prompt on the normal row (Cancel 0, Confirm 5, empty Shift row);
// choosing another slot disarms it.
TEST_F(MixerPageTest, ReplaceAndClearAreAPromptAndChangingSlotDisarms) {
    using namespace WaveX::Protocol;
    scene_status.used_mask = 3;
    std::strcpy(scene_status.names[0], "Night");
    std::strcpy(scene_status.names[1], "Day");
    Advance(20);  // the next status read (every 500 ms) brings the used mask in
    Scenes();
    Key(5);
    EXPECT_TRUE(scene_mutations.empty());
    auto keys = page_->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[5].label, "Confirm store");
    for (const auto& key: page_->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    page_->onInput({wavex_ui::InputType::EncoderRight});  // slot 2
    Advance(1);
    EXPECT_EQ(page_->getSoftkeys()[5].label, "Store");
    Shifted(4);  // Clear...
    EXPECT_TRUE(scene_mutations.empty());
    EXPECT_EQ(page_->getSoftkeys()[5].label, "Confirm clear");
    Key(0);  // Cancel disarms
    EXPECT_EQ(page_->getSoftkeys()[5].label, "Store");
    Shifted(4);
    Key(5);
    ASSERT_EQ(scene_mutations.size(), 1u);
    EXPECT_EQ(scene_mutations[0].op, SCENE_CLEAR);
    EXPECT_EQ(scene_mutations[0].slot, 1);
}

TEST_F(MixerPageTest, ScenesViewEncodersChooseTheSlotAndPushRecalls) {
    using namespace WaveX::Protocol;
    scene_status.used_mask = 4;
    std::strcpy(scene_status.names[2], "Verse");
    Advance(20);
    Scenes();
    page_->onInput({wavex_ui::InputType::EncoderUp});
    page_->onInput({wavex_ui::InputType::EncoderRight});
    char out[256] = {};
    EXPECT_TRUE(page_->consoleState(out, sizeof(out), 0) > 0);
    EXPECT_NE(std::strstr(out, "scene=3"), nullptr) << out;
    EXPECT_NE(std::strstr(out, "mixscenes=1"), nullptr) << out;
    page_->onInput({wavex_ui::InputType::EncoderDown});
    std::memset(out, 0, sizeof(out));
    page_->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "scene=2"), nullptr) << out;
    page_->onInput({wavex_ui::InputType::EncoderUp});  // back to the occupied slot 3
    page_->onInput({wavex_ui::InputType::EncoderClick});
    Advance(1);
    ASSERT_EQ(scene_mutations.size(), 1u);
    EXPECT_EQ(scene_mutations[0].op, SCENE_RECALL);
    EXPECT_EQ(scene_mutations[0].slot, 2);
}

// The strips view: NAV_A chooses the strip (Tracks, then Master), NAV_B changes the focused
// level, a push moves focus to pan; there are no Level/Pan -/+ keys.
TEST_F(MixerPageTest, NavAChoosesTheStripNavBChangesLevelAndPushFocusesPan) {
    using wavex_ui::InputType;
    Advance();
    for (const auto& key: page_->getSoftkeys()) {
        EXPECT_NE(key.label, "Level -");
        EXPECT_NE(key.label, "Level +");
        EXPECT_NE(key.label, "Pan -");
        EXPECT_NE(key.label, "Pan +");
    }
    EXPECT_EQ(page_->getSoftkeys()[5].label, "Master");
    const auto level = targets[0].gain;
    page_->onInput({InputType::EncoderUp});
    EXPECT_EQ(targets[0].gain, level + 50);
    Advance();
    page_->onInput({InputType::EncoderRight});
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 1);
    EXPECT_EQ(targets[0].gain, level + 50);  // NAV_A never changes a value
    page_->onInput({InputType::EncoderLeft});
    page_->onInput({InputType::EncoderLeft});  // wraps to Master
    char out[256] = {};
    page_->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "mixtrack=0"), nullptr) << out;
    page_->onInput({InputType::EncoderRight});  // Track 1 again
    Advance();
    const auto pan = targets[0].pan;
    page_->onInput({InputType::EncoderClick});  // push: pan focus
    page_->onInput({InputType::EncoderUp});
    EXPECT_NE(targets[0].pan, pan);
    EXPECT_EQ(targets[0].gain, level + 50);
}

TEST_F(MixerPageTest, RecallWaitsForTheMatchingCompletionAndNeverReplays) {
    using namespace WaveX::Protocol;
    scene_status.used_mask = 1;
    std::strcpy(scene_status.names[0], "Verse");
    Advance(20);
    Scenes();
    Key(1);
    ASSERT_EQ(scene_mutations.size(), 1u);
    EXPECT_EQ(scene_mutations[0].op, SCENE_RECALL);
    // A slow external clock may keep a recall queued beyond 10 s.
    scene_status.queued_scene = 0;
    Advance(120);
    EXPECT_FALSE(page_->getSoftkeys()[1].enabled);
    EXPECT_EQ(scene_mutations.size(), 1u);
    scene_status.busy = 0;
    scene_status.active_request_id = 0;
    scene_status.queued_scene = SCENE_NONE;
    scene_status.completed_request_id = scene_mutations[0].request_id;
    scene_status.completed_op = SCENE_RECALL;
    scene_status.error = SCENE_CANCELLED;
    Advance(20);
    EXPECT_TRUE(page_->getSoftkeys()[1].enabled);
    EXPECT_EQ(scene_mutations.size(), 1u);
}

TEST_F(MixerPageTest, MissingStatusExpiresReadinessAndASendFailureIsNotPending) {
    Advance();
    Scenes();
    scene_respond = false;
    Advance(120);
    EXPECT_FALSE(page_->getSoftkeys()[5].enabled);
    scene_respond = true;
    scene_status = {};
    Advance(6);
    EXPECT_TRUE(page_->getSoftkeys()[5].enabled);
    scene_fail_send = true;
    page_->getSoftkeys()[5].onPress();
    EXPECT_TRUE(scene_mutations.empty());
    EXPECT_TRUE(page_->getSoftkeys()[5].enabled);
}
