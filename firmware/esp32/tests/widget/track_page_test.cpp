#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_track_page.h"
#include "ui_theme.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
// The page pushes these through factory functions on softkey press; the tests
// below only press Assign (to see which page it asks for) and Polyphony, so a
// stub that links is enough for the rest (stub inter_mcu_*/factory functions in
// the test TU, as mixer_page_test.cpp does for inter_mcu_*).
unsigned presets_opened = 0;
unsigned allocation_scope = 0xFF;
bool presets_for_track = false;
std::shared_ptr<UIPage> createPresetsPage(bool from_track) {
    ++presets_opened;
    presets_for_track = from_track;
    return {};
}
std::shared_ptr<UIPage> createAllocationPage(uint8_t scope) {
    allocation_scope = scope;
    return {};
}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 720];
uint32_t ticks = 0, flushes = 0;
bool alive = true, respond = true;
TrackStateRequest track_request;
std::array<TrackStateMessage, 16> track_states;
unsigned mix_calls = 0;  // Track setup does not touch Track mix state (Stage 7b)
std::array<TrackBindingMessage, 16> bindings;
std::array<bool, 16> bindings_known{};
std::array<uint32_t, 16> binding_request_count{};
unsigned subscriptions = 0, unsubscriptions = 0;
bool meters_fresh = false;
MixMetersMessage meters;
uint32_t Tick() {
    return ticks;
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
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Test root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
class TrackPageTest : public ::testing::Test {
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
        track_states = {};
        bindings = {};
        bindings_known = {};
        binding_request_count = {};
        track_request = {};
        mix_calls = 0;
        wavex_ui::allocation_scope = 0xFF;
        meters = {};
        wavex_ui::setCurrentTrack(0);
        wavex_ui::followCurrentTrack();
        page_ = std::make_shared<wavex_ui::UITrackPage>();
        wavex_ui::UINavigator::instance().push(page_);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(int count = 20) {
        for (int i = 0; i < count; ++i) {
            ticks += 50;
            lv_timer_handler();
            lv_refr_now(nullptr);
        }
    }
    bool Command(const char* command) {
        char out[256];
        return page_->consoleCommand(command, out, sizeof(out));
    }
    std::shared_ptr<wavex_ui::UITrackPage> page_;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_request_track_state(const TrackStateRequest& r) {
    track_request = r;
    return ESP_OK;
}
bool inter_mcu_get_track_state(TrackStateMessage* out) {
    if (!respond || !track_request.request_id)
        return false;
    *out = track_states[track_request.track];
    out->request_id = track_request.request_id;
    out->track = track_request.track;
    out->valid = 1;
    return true;
}
esp_err_t inter_mcu_send_track_op(uint8_t op, uint8_t track, uint16_t value) {
    if (op == TRACK_OP_SET_MIDI_IN)
        track_states[track].midi_in = static_cast<uint8_t>(value);
    else if (op == TRACK_OP_SET_PROGRAM_CHANGE)
        track_states[track].program_change = static_cast<uint8_t>(value);
    return ESP_OK;
}
esp_err_t inter_mcu_request_mix_state(const MixStateRequest&) {
    ++mix_calls;
    return ESP_OK;
}
bool inter_mcu_get_mix_state(MixStateMessage*) {
    ++mix_calls;
    return false;
}
esp_err_t inter_mcu_set_track_mix(const MixOpMessage&) {
    ++mix_calls;
    return ESP_OK;
}
esp_err_t inter_mcu_send_mix_op(uint8_t op, uint8_t, uint16_t) {
    if (op == MIX_OP_SUB_METERS)
        ++subscriptions;
    else if (op == MIX_OP_UNSUB_METERS)
        ++unsubscriptions;
    return ESP_OK;
}
bool inter_mcu_get_mix_meters(MixMetersMessage* out) {
    *out = meters;
    return meters_fresh;
}
esp_err_t inter_mcu_request_track_binding(uint8_t track) {
    if (track == 0xff) {
        for (auto& known: bindings_known)
            known = true;
        return ESP_OK;
    }
    if (track >= 16)
        return ESP_OK;
    ++binding_request_count[track];
    bindings_known[track] = true;  // simulates the backend's reply landing
    return ESP_OK;
}
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    if (track >= 16 || !bindings_known[track])
        return false;
    *out = bindings[track];
    return true;
}
TEST_F(TrackPageTest, LayoutHasSixteenTrackCardsAndSelectingMovesFocus) {
    ASSERT_GE(lv_obj_get_child_count(page_->root()), 16u);
    std::array<lv_obj_t*, 16> cards{};
    for (uint8_t i = 0; i < 16; ++i)
        cards[i] = lv_obj_get_child(page_->root(), i);
    lv_obj_update_layout(page_->root());
    lv_area_t bounds;
    lv_obj_get_coords(page_->root(), &bounds);
    for (auto* card: cards) {
        lv_area_t box;
        lv_obj_get_coords(card, &box);
        EXPECT_GE(lv_area_get_height(&box), 64);
        EXPECT_GE(box.x1, bounds.x1);
        EXPECT_LE(box.x2, bounds.x2);
        EXPECT_GE(box.y1, bounds.y1);
    }
    Advance();
    EXPECT_TRUE(lv_obj_has_state(cards[0], LV_STATE_CHECKED));
    for (uint8_t i = 1; i < 16; ++i)
        EXPECT_FALSE(lv_obj_has_state(cards[i], LV_STATE_CHECKED));
    ASSERT_TRUE(Command("SELECT 3"));
    Advance();
    EXPECT_FALSE(lv_obj_has_state(cards[0], LV_STATE_CHECKED));
    EXPECT_TRUE(lv_obj_has_state(cards[2], LV_STATE_CHECKED));
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 2);
}
TEST_F(TrackPageTest, BindingRoundRobinCoversEveryCardWithinTwoSeconds) {
    std::strncpy(bindings[5].name, "Sub bass", sizeof(bindings[5].name) - 1);
    bindings[5].state = TRACK_BINDING_SAMPLE;
    // Round robin is one request per 100ms tick over 16 tracks; give it two
    // full sweeps (40 ticks * 50ms Advance() step = 2000ms) so every card,
    // including track 5, gets requested at least once.
    Advance(40);
    for (uint8_t i = 0; i < 16; ++i)
        EXPECT_GE(binding_request_count[i], 1u) << "track " << static_cast<int>(i);
    // The 6th card's voice label should now read the bound name.
    // Cell child order (onEnter): number(0), meter(1), inst(2), info(3).
    lv_obj_t* inst = lv_obj_get_child(lv_obj_get_child(page_->root(), 5), 2);
    ASSERT_NE(inst, nullptr);
    EXPECT_STREQ(lv_label_get_text(inst), "Sub bass");
}
TEST_F(TrackPageTest, MeterLeaseSubscribesDrawsPeaksAndUnsubscribesOnExit) {
    meters_fresh = true;
    meters.peak[0] = 120;
    Advance(30);
    EXPECT_GE(subscriptions, 1u);
    std::vector<lv_obj_t*> bars;
    Collect(page_->root(), &lv_bar_class, bars);
    ASSERT_EQ(bars.size(), 16u);
    EXPECT_EQ(lv_bar_get_value(bars[0]), 120);
    EXPECT_EQ(lv_bar_get_value(bars[1]), 0);
    wavex_ui::UINavigator::instance().pop();
    EXPECT_EQ(unsubscriptions, 1u);
}
// NAV_A chooses MIDI IN or Program Change, NAV_B changes it, a push moves on.
TEST_F(TrackPageTest, NavAChoosesTheControlAndNavBChangesIt) {
    Advance(40);
    using wavex_ui::InputEvent;
    using wavex_ui::InputType;
    page_->onInput(InputEvent{InputType::EncoderRight, 0});  // Program Change
    page_->onInput(InputEvent{InputType::EncoderUp, 0});     // on
    Advance();
    EXPECT_EQ(track_states[0].program_change, 1);
    page_->onInput(InputEvent{InputType::EncoderLeft, 0});  // MIDI IN
    const auto before = track_states[0].midi_in;
    page_->onInput(InputEvent{InputType::EncoderDown, 0});
    Advance();
    EXPECT_NE(track_states[0].midi_in, before);
    page_->onInput(InputEvent{InputType::EncoderClick, 0});  // next control
    page_->onInput(InputEvent{InputType::EncoderDown, 0});   // Program Change off
    Advance();
    EXPECT_EQ(track_states[0].program_change, 0);
}

TEST_F(TrackPageTest, UnchangedReadbackDoesNotRedrawAndAdjustPathsWork) {
    Advance(40);
    flushes = 0;
    Advance(20);
    EXPECT_EQ(flushes, 0u);

    ASSERT_TRUE(Command("MIDI 3"));
    Advance();
    EXPECT_EQ(track_states[0].midi_in, 3);
    ASSERT_TRUE(Command("PROGRAM 1"));
    Advance();
    EXPECT_EQ(track_states[0].program_change, 1);
    // Level, pan and mute are the Mixer's: this page neither edits nor reads them.
    EXPECT_FALSE(Command("LEVEL 5000"));
    EXPECT_FALSE(Command("PAN 40000"));
    EXPECT_FALSE(Command("MUTE 1"));
    Advance(40);
    EXPECT_EQ(mix_calls, 0u);
}
TEST_F(TrackPageTest, SoftkeysAreTrackSetupOnlyAndConsoleStateKeysAreTrimmed) {
    Advance();
    EXPECT_STREQ(page_->name(), "Track setup");
    auto keys = page_->getSoftkeys();
    ASSERT_EQ(keys.size(), 6u);
    EXPECT_TRUE(keys[0].label.empty());  // no Back softkey (decision 18)
    EXPECT_EQ(keys[5].label, "Assign...");
    EXPECT_EQ(keys[5].role, wavex_ui::SoftkeyRole::Primary);
    EXPECT_EQ(keys[1].label, "Polyphony");
    EXPECT_EQ(keys[2].label, "Program On");
    EXPECT_TRUE(keys[3].label.empty());
    EXPECT_TRUE(keys[4].label.empty());
    for (const auto& k: page_->getShiftedSoftkeys())
        EXPECT_TRUE(k.label.empty());
    // A Track plays a Preset: Assign opens Preset selection, not the Voice browser.
    wavex_ui::presets_opened = 0;
    ASSERT_TRUE(keys[5].enabled);
    keys[5].onPress();
    EXPECT_EQ(wavex_ui::presets_opened, 1u);
    EXPECT_TRUE(wavex_ui::presets_for_track);
    // The poly override is the Track's own, not the Voice's.
    keys[1].onPress();
    EXPECT_EQ(wavex_ui::allocation_scope, static_cast<unsigned>(ALLOC_TRACK));
    // Program Change is a softkey as well as a card.
    ASSERT_TRUE(keys[2].enabled);
    keys[2].onPress();
    Advance();
    EXPECT_EQ(track_states[0].program_change, 1);
    EXPECT_EQ(page_->getSoftkeys()[2].label, "Program Off");
    for (const auto& k: keys)
        EXPECT_NE(k.role, wavex_ui::SoftkeyRole::Destructive);

    char out[512];
    size_t len = page_->consoleState(out, sizeof(out), 0);
    out[len] = '\0';
    for (const char* key: {"trackready=", "trackfirst=", "trackloaded=", "program=", "midiin="})
        EXPECT_NE(std::strstr(out, key), nullptr) << key;
    for (const char* key: {"mixready=", "mixgain=", "mixpan=", "mixmute="})
        EXPECT_EQ(std::strstr(out, key), nullptr) << key;  // the Mixer reports these
}

TEST_F(TrackPageTest, DetailRowHoldsMidiProgramChangeAndPresetNotTheMixerControls) {
    lv_obj_update_layout(page_->root());
    std::vector<lv_obj_t*> labels;
    Collect(page_->root(), &lv_label_class, labels);
    auto has = [&](const char* text) {
        for (auto* label: labels)
            if (std::strstr(lv_label_get_text(label), text))
                return true;
        return false;
    };
    EXPECT_TRUE(has("MIDI INPUT"));
    EXPECT_TRUE(has("PROGRAM CHANGE"));
    EXPECT_TRUE(has("PRESET"));
    EXPECT_FALSE(has("LEVEL"));
    EXPECT_FALSE(has("PAN"));
    EXPECT_FALSE(has("MUTE"));
}

TEST_F(TrackPageTest, PresetCardNamesTheSelectedTracksPreset) {
    bindings[0] = TrackBindingMessage(0, TRACK_BINDING_PATCH);
    std::strncpy(bindings[0].name, "Warm Pad", sizeof(bindings[0].name) - 1);
    bindings_known[0] = true;
    Advance();
    std::vector<lv_obj_t*> labels;
    Collect(page_->root(), &lv_label_class, labels);
    unsigned found = 0;
    for (auto* label: labels)
        found += std::strcmp(lv_label_get_text(label), "Warm Pad") == 0;
    EXPECT_EQ(found, 2u);  // the Track's own card, and the PRESET detail card
}

// Selecting the Track that is already current points the cursor back at it (Stage 7a).
TEST_F(TrackPageTest, SelectingTheSameTrackAgainFollowsItsPresetAndFirstVoice) {
    bindings[0] = TrackBindingMessage(0, TRACK_BINDING_PATCH);
    bindings[0].preset_slot = 3;
    bindings[0].preset_id = 33;
    bindings[0].pool_slot = 4;
    bindings[0].voice_id = 44;
    bindings_known[0] = true;
    Advance();
    wavex_ui::CursorObject elsewhere;
    elsewhere.slot = 9;
    elsewhere.id = 77;
    wavex_ui::setCurrentVoice(elsewhere);
    ASSERT_EQ(wavex_ui::getCurrentVoice().slot, 9);
    ASSERT_TRUE(Command("SELECT 1"));  // the current Track
    Advance();
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 0);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 4);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 44u);
    EXPECT_EQ(wavex_ui::getCurrentPreset().slot, 3);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(TrackPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page_->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page_->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// The Track picker (pick mode, UINavigator::openTrackPicker()): the same sixteen cards
// and nothing else. A pick makes the Track current, pops, and tells the page underneath
// as the panel's TRACK_PREV / TRACK_NEXT would; Cancel leaves the Track alone.
namespace {
class CountingRoot : public EmptyPage {
   public:
    void onTrackChanged() override { ++track_changes; }
    int track_changes = 0;
};
class TrackPickerTest : public TrackPageTest {
   protected:
    void SetUp() override {
        TrackPageTest::SetUp();  // the setup page; swap it for a counting root and the picker
        auto& nav = wavex_ui::UINavigator::instance();
        nav.pop();
        root_ = std::make_shared<CountingRoot>();
        nav.push(root_);
        picker_ = std::make_shared<wavex_ui::UITrackPage>(true);
        nav.push(picker_);
        Advance(2);
    }
    void TearDown() override {
        auto& nav = wavex_ui::UINavigator::instance();
        while (nav.canPop())
            nav.pop();
    }
    bool PickerCommand(const char* command) {
        char out[256];
        return picker_->consoleCommand(command, out, sizeof(out));
    }
    std::shared_ptr<CountingRoot> root_;
    std::shared_ptr<wavex_ui::UITrackPage> picker_;
};
}  // namespace

TEST_F(TrackPickerTest, ShowsOnlyTheSixteenCardsWithCancelAndUse) {
    auto& nav = wavex_ui::UINavigator::instance();
    ASSERT_EQ(nav.active(), picker_);
    EXPECT_STREQ(picker_->name(), "Choose Track");
    std::vector<lv_obj_t*> labels;
    Collect(picker_->root(), &lv_label_class, labels);
    auto has = [&](const char* text) {
        for (auto* label: labels)
            if (std::strstr(lv_label_get_text(label), text))
                return true;
        return false;
    };
    EXPECT_FALSE(has("MIDI INPUT"));
    EXPECT_FALSE(has("PROGRAM CHANGE"));
    EXPECT_FALSE(has("PRESET"));
    EXPECT_TRUE(has("Tap a Track"));
    // Sixteen cards, each at least the 64 px touch minimum and taller than setup's
    // (the detail row's room is theirs).
    lv_obj_update_layout(picker_->root());
    unsigned cards = 0;
    for (uint32_t i = 0; i < 16; ++i) {
        lv_area_t box;
        lv_obj_get_coords(lv_obj_get_child(picker_->root(), static_cast<int32_t>(i)), &box);
        EXPECT_GE(lv_area_get_height(&box), 120);
        ++cards;
    }
    EXPECT_EQ(cards, 16u);
    auto keys = picker_->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[5].label, "Use T1");
    EXPECT_EQ(keys[5].role, wavex_ui::SoftkeyRole::Primary);
    for (int i = 1; i < 5; ++i)
        EXPECT_TRUE(keys[i].label.empty());
    EXPECT_FALSE(picker_->canEdit());
    char out[256];
    size_t len = picker_->consoleState(out, sizeof(out), 0);
    out[len] = '\0';
    EXPECT_NE(std::strstr(out, "pick=1"), nullptr);
    EXPECT_NE(std::strstr(out, "pickfocus=0"), nullptr);
}

TEST_F(TrackPickerTest, PickingACardMakesThatTrackCurrentAndReturnsToThePageBelow) {
    auto& nav = wavex_ui::UINavigator::instance();
    ASSERT_TRUE(PickerCommand("SELECT 5"));  // a card tap, by the console
    EXPECT_EQ(nav.active(), picker_);        // deferred past the card's own event
    Advance(2);
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 4);
    EXPECT_EQ(nav.active(), root_);
    EXPECT_EQ(root_->track_changes, 1);
    EXPECT_GE(binding_request_count[4], 1u);
}

TEST_F(TrackPickerTest, TheUseKeyPicksTheFocusedCard) {
    auto& nav = wavex_ui::UINavigator::instance();
    auto keys = picker_->getSoftkeys();
    ASSERT_TRUE(keys[5].enabled);
    keys[5].onPress();
    Advance(2);
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 0);
    EXPECT_EQ(nav.active(), root_);
    EXPECT_EQ(root_->track_changes, 1);  // the same Track again still redraws the page
}

TEST_F(TrackPickerTest, CancelLeavesTheTrackUnchanged) {
    auto& nav = wavex_ui::UINavigator::instance();
    wavex_ui::setCurrentTrack(7);
    picker_->getSoftkeys()[0].onPress();
    Advance(2);
    EXPECT_EQ(nav.active(), root_);
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 7);
    EXPECT_EQ(root_->track_changes, 0);
}

TEST_F(TrackPickerTest, CardsNameWhatEachTrackHoldsAndTheCurrentTrackStaysMarked) {
    std::strncpy(bindings[3].name, "Init Saw", sizeof(bindings[3].name) - 1);
    bindings[3].state = TRACK_BINDING_PATCH;
    Advance(40);
    lv_obj_t* inst = lv_obj_get_child(lv_obj_get_child(picker_->root(), 3), 2);
    ASSERT_NE(inst, nullptr);
    EXPECT_STREQ(lv_label_get_text(inst), "Init Saw");
    // The current Track (0) keeps its accent number and, on entry, the focus ring.
    EXPECT_TRUE(lv_obj_has_state(lv_obj_get_child(picker_->root(), 0), LV_STATE_CHECKED));
    EXPECT_FALSE(lv_obj_has_state(lv_obj_get_child(picker_->root(), 3), LV_STATE_CHECKED));
}

TEST_F(TrackPickerTest, TheEncoderWalksTheCardsAndSelectPicksTheFocusedOne) {
    auto& nav = wavex_ui::UINavigator::instance();
    picker_->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderRight, 0});
    picker_->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderRight, 0});
    Advance(2);
    EXPECT_EQ(picker_->getSoftkeys()[5].label, "Use T3");
    EXPECT_TRUE(lv_obj_has_state(lv_obj_get_child(picker_->root(), 2), LV_STATE_CHECKED));
    EXPECT_FALSE(lv_obj_has_state(lv_obj_get_child(picker_->root(), 0), LV_STATE_CHECKED));
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 0);  // focus is not a pick
    picker_->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderClick, 0});
    Advance(2);
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 2);
    EXPECT_EQ(nav.active(), root_);
}

TEST_F(TrackPickerTest, NavBWalksAWholeRowOfCards) {
    picker_->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderDown, 0});
    picker_->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderUp, 0});
    picker_->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderUp, 0});
    Advance(2);
    EXPECT_EQ(picker_->getSoftkeys()[5].label, "Use T5");
    EXPECT_EQ(picker_->getSoftkeys()[0].label, "Cancel");
    for (int i = 1; i < 5; ++i)
        EXPECT_TRUE(picker_->getSoftkeys()[i].label.empty());
}
