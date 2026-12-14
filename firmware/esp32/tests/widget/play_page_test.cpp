#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_play_page.h"

#include <vector>
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0;
WaveX::Protocol::VoiceArpSyncMessage arp_reply;
bool respond_arp = true;
std::vector<WaveX::Protocol::VoiceArpOpMessage> arp_sets;
std::vector<uint8_t> on_notes, off_notes;
std::vector<uint8_t> on_tracks, off_tracks;
esp_err_t on_result = ESP_OK, off_result = ESP_OK;
bool link_alive = true, respond_controls = true;
std::vector<WaveX::Protocol::ControlChangeMessage> controls;
WaveX::Protocol::VoiceEditSyncMessage filter_reply;
WaveX::Protocol::VoiceModSyncMessage envelope_reply;
std::vector<WaveX::Protocol::VoiceEditOpMessage> edit_requests;
std::vector<WaveX::Protocol::VoiceModOpMessage> mod_requests;
// Each Track's first Voice: slot 10 + Track, id 500 + Track, unless unbound.
bool bound_voices = true;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}
lv_obj_t* FindType(lv_obj_t* obj, const lv_obj_class_t* type) {
    if (lv_obj_check_type(obj, type))
        return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (auto* found = FindType(lv_obj_get_child(obj, i), type))
            return found;
    return nullptr;
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t*) override {}
};
class PlayPageTest : public ::testing::Test {
   protected:
    std::shared_ptr<wavex_ui::UIPage> page;
    lv_obj_t* tabs = nullptr;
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
        on_result = off_result = ESP_OK;
        link_alive = respond_controls = true;
        controls.clear();
        edit_requests.clear();
        mod_requests.clear();
        bound_voices = true;
        arp_reply = {};
        arp_reply.revision = arp_reply.valid = 1;
        respond_arp = true;
        arp_sets.clear();
        filter_reply = {};
        envelope_reply = {};
        on_notes.clear();
        off_notes.clear();
        on_tracks.clear();
        off_tracks.clear();
        wavex_ui::setCurrentTrack(0);
        wavex_ui::UIPlayPage::setRememberedKeysSurface(false);
        page = wavex_ui::createPlayPage();
        wavex_ui::UINavigator::instance().push(page);
        Draw();
        tabs = FindType(lv_screen_active(), &lv_tabview_class);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Draw() {
        ticks += 100;
        lv_timer_handler();
    }
    void Select(unsigned tab) {
        lv_tabview_set_active(tabs, tab, LV_ANIM_OFF);
        lv_obj_send_event(tabs, LV_EVENT_VALUE_CHANGED, nullptr);
        Draw();
    }
};
}  // namespace
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
bool inter_mcu_backend_link_alive() {
    return link_alive;
}
bool inter_mcu_get_track_binding(uint8_t track, WaveX::Protocol::TrackBindingMessage* out) {
    if (!bound_voices)
        return false;
    *out = WaveX::Protocol::TrackBindingMessage{};
    out->track = track;
    out->pool_slot = static_cast<uint8_t>(10 + track);
    out->voice_id = 500u + track;
    return true;
}
esp_err_t inter_mcu_request_track_binding(uint8_t) {
    return ESP_OK;
}
bool inter_mcu_get_sample_meta(uint16_t, WaveX::Protocol::SampleMetadata*) {
    return false;
}
esp_err_t inter_mcu_send_control_change(uint8_t parameter, uint8_t track, uint16_t value) {
    controls.emplace_back(parameter, track, value);
    return ESP_OK;
}
esp_err_t inter_mcu_send_note_on_track(uint8_t note, uint8_t, uint8_t track) {
    on_notes.push_back(note);
    on_tracks.push_back(track);
    return on_result;
}
esp_err_t inter_mcu_send_note_off_track(uint8_t note, uint8_t track) {
    off_notes.push_back(note);
    off_tracks.push_back(track);
    return off_result;
}
TEST_F(PlayPageTest, DeferredKeysBuildOnceAndTabSwitchReleasesHeldNotes) {
    ASSERT_NE(tabs, nullptr);
    auto* keys = lv_obj_get_child(lv_tabview_get_content(tabs), 1);
    EXPECT_EQ(lv_obj_get_child_count(keys), 0u);
    // Transpose before Keys exists: NAV_A twice reaches OCTAVE, NAV_B steps it.
    page->onInput({wavex_ui::InputType::EncoderLeft});
    page->onInput({wavex_ui::InputType::EncoderLeft});
    page->onInput({wavex_ui::InputType::EncoderUp});
    Select(1);
    const auto count = lv_obj_get_child_count(keys);
    EXPECT_GE(count, 25u);
    auto* key = FindType(keys, &lv_button_class);
    ASSERT_NE(key, nullptr);
    lv_obj_send_event(key, LV_EVENT_PRESSED, nullptr);
    ASSERT_EQ(on_notes.size(), 1u);
    EXPECT_EQ(on_notes.front(), 60);  // The piano keeps its own C4 root.
    Select(0);
    EXPECT_EQ(off_notes, on_notes);
    Select(1);
    EXPECT_EQ(lv_obj_get_child_count(keys), count);
    EXPECT_TRUE(lv_obj_is_valid(key));
    lv_obj_send_event(key, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(key, LV_EVENT_RELEASED, nullptr);
    EXPECT_EQ(on_notes.size(), 2u);
    EXPECT_EQ(off_notes, on_notes);
}

TEST_F(PlayPageTest, ReleaseRetainsTrackAcrossSelectionChange) {
    Select(1);
    auto* key = FindType(lv_obj_get_child(lv_tabview_get_content(tabs), 1), &lv_button_class);
    ASSERT_NE(key, nullptr);
    lv_obj_send_event(key, LV_EVENT_PRESSED, nullptr);
    wavex_ui::setCurrentTrack(1);
    page->onTrackChanged();
    lv_obj_send_event(key, LV_EVENT_RELEASED, nullptr);
    EXPECT_EQ(on_tracks, std::vector<uint8_t>({0}));
    EXPECT_EQ(off_tracks, on_tracks);
    EXPECT_EQ(off_notes, on_notes);
}

TEST_F(PlayPageTest, AllOffRetriesRejectedRelease) {
    Select(1);
    auto* key = FindType(lv_obj_get_child(lv_tabview_get_content(tabs), 1), &lv_button_class);
    lv_obj_send_event(key, LV_EVENT_PRESSED, nullptr);
    off_result = -1;
    lv_obj_send_event(key, LV_EVENT_RELEASED, nullptr);
    off_result = ESP_OK;
    page->getSoftkeys()[4].onPress();  // All Off, on the normal row
    EXPECT_EQ(off_notes.size(), 2u);
}
TEST_F(PlayPageTest, RejectedPressDoesNotBecomeHeld) {
    Select(1);
    auto* key = FindType(lv_obj_get_child(lv_tabview_get_content(tabs), 1), &lv_button_class);
    on_result = -1;
    lv_obj_send_event(key, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(key, LV_EVENT_RELEASED, nullptr);
    EXPECT_TRUE(off_notes.empty());
    on_result = ESP_OK;
    lv_obj_send_event(key, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(key, LV_EVENT_RELEASED, nullptr);
    EXPECT_EQ(off_notes.size(), 1u);
}

esp_err_t inter_mcu_send_voice_edit(const WaveX::Protocol::VoiceEditOpMessage& request) {
    edit_requests.push_back(request);
    filter_reply = {};
    filter_reply.request_id = request.request_id;
    filter_reply.voice = request.voice;
    filter_reply.voice_id = request.voice_id;
    filter_reply.valid = 1;
    filter_reply.sound.cutoff_hz = request.voice != 10 ? 2000.f : 200.f;
    return ESP_OK;
}
esp_err_t inter_mcu_send_modulator(const WaveX::Protocol::VoiceModOpMessage& request) {
    mod_requests.push_back(request);
    envelope_reply = {};
    envelope_reply.request_id = request.request_id;
    envelope_reply.voice = request.voice;
    envelope_reply.voice_id = request.voice_id;
    envelope_reply.valid = 1;
    return ESP_OK;
}
bool inter_mcu_get_voice_edit(WaveX::Protocol::VoiceEditSyncMessage* out) {
    if (!respond_controls)
        return false;
    *out = filter_reply;
    return true;
}
bool inter_mcu_get_modulator(WaveX::Protocol::VoiceModSyncMessage* out) {
    if (!respond_controls)
        return false;
    *out = envelope_reply;
    return true;
}
TEST_F(PlayPageTest, FirstControlStepUsesBackendValueAndTrackChangeWaitsForReadback) {
    page->onInput({wavex_ui::InputType::EncoderUp});
    ASSERT_EQ(controls.size(), 1u);
    EXPECT_NEAR(controls.back().value, 21845 + 1023, 1);
    wavex_ui::setCurrentTrack(1);
    page->onTrackChanged();
    page->onInput({wavex_ui::InputType::EncoderUp});
    EXPECT_EQ(controls.size(), 1u);
    Draw();
    page->onInput({wavex_ui::InputType::EncoderUp});
    ASSERT_EQ(controls.size(), 2u);
    EXPECT_EQ(controls.back().channel, 1);
    EXPECT_NEAR(controls.back().value, 43690 + 1023, 1);
}
// Stage 7a: the live knob values are read from the Track's own first Voice (its
// binding), never from the editor cursor.
TEST_F(PlayPageTest, KnobReadsAddressTheTracksFirstVoiceNotTheCursor) {
    wavex_ui::setCurrentVoice({40, 900, "Cursor"});
    wavex_ui::setCurrentTrack(1);
    page->onTrackChanged();
    Draw();
    Draw();
    ASSERT_FALSE(edit_requests.empty());
    ASSERT_FALSE(mod_requests.empty());
    for (const auto& request: edit_requests) {
        EXPECT_NE(request.voice, 40);
        EXPECT_NE(request.voice_id, 900u);
    }
    EXPECT_EQ(edit_requests.back().voice, 11);
    EXPECT_EQ(edit_requests.back().voice_id, 501u);
    EXPECT_EQ(mod_requests.back().voice, 11);
    EXPECT_EQ(mod_requests.back().voice_id, 501u);
}
TEST_F(PlayPageTest, UnboundTrackRequestsNothingAndKnobsStayUnavailable) {
    bound_voices = false;
    edit_requests.clear();
    mod_requests.clear();
    wavex_ui::setCurrentTrack(2);
    page->onTrackChanged();
    Draw();
    Draw();
    EXPECT_TRUE(edit_requests.empty());
    EXPECT_TRUE(mod_requests.empty());
    page->onInput({wavex_ui::InputType::EncoderUp});
    EXPECT_TRUE(controls.empty());
}
TEST_F(PlayPageTest, ReadbackForAReusedVoiceSlotIsIgnored) {
    respond_controls = false;
    wavex_ui::setCurrentTrack(1);
    page->onTrackChanged();
    Draw();
    ASSERT_FALSE(edit_requests.empty());
    filter_reply.voice_id += 1;  // the slot now holds another Voice
    respond_controls = true;
    Draw();
    page->onInput({wavex_ui::InputType::EncoderUp});
    EXPECT_TRUE(controls.empty());
}
TEST_F(PlayPageTest, MissingAndDisconnectedReadbackCannotAuthorizeEdits) {
    respond_controls = false;
    wavex_ui::setCurrentTrack(1);
    page->onTrackChanged();
    page->onInput({wavex_ui::InputType::EncoderUp});
    EXPECT_TRUE(controls.empty());
    link_alive = false;
    Draw();
    page->onInput({wavex_ui::InputType::EncoderUp});
    EXPECT_TRUE(controls.empty());
}

TEST_F(PlayPageTest, RangeFollowsActiveSurfaceWithoutTransposingNotes) {
    EXPECT_EQ(std::string(page->contextLine()).find("C2-D#3 /"), 0u);
    Select(1);
    EXPECT_EQ(std::string(page->contextLine()).find("C4-C6 /"), 0u);
    Select(0);
    EXPECT_EQ(std::string(page->contextLine()).find("C2-D#3 /"), 0u);
}

esp_err_t inter_mcu_send_voice_arp(const WaveX::Protocol::VoiceArpOpMessage& request) {
    if (request.op == WaveX::Protocol::VOICE_ARP_SET)
        arp_sets.push_back(request);
    if (!respond_arp)
        return ESP_OK;
    arp_reply.request_id = request.request_id;
    arp_reply.track = request.track;
    if (request.op == WaveX::Protocol::VOICE_ARP_SET) {
        arp_reply.completed_request_id = request.request_id;
        arp_reply.value = request.value;
        ++arp_reply.revision;
    }
    return ESP_OK;
}
bool inter_mcu_get_voice_arp(WaveX::Protocol::VoiceArpSyncMessage* out) {
    *out = arp_reply;
    return respond_arp;
}
// Play mode has two tabs over this page (decision 19): Perform (pads and keys, swapped by
// softkey 1) and Arp. The Arp view builds the arp body and leaves Perform's surfaces alone.
TEST_F(PlayPageTest, ArpIsItsOwnViewAndTogglingKeepsPadsAndKeysPlayable) {
    char reply[80];
    ASSERT_TRUE(page->consoleCommand("ARP 0 1", reply, sizeof(reply)));
    Draw();
    ASSERT_EQ(arp_sets.size(), 1u);
    EXPECT_TRUE(arp_sets.back().value.enabled);
    Select(1);
    auto* key = FindType(lv_obj_get_child(lv_tabview_get_content(tabs), 1), &lv_button_class);
    lv_obj_send_event(key, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(key, LV_EVENT_RELEASED, nullptr);
    EXPECT_EQ(on_notes.size(), 1u);
    EXPECT_EQ(off_notes, on_notes);
    Select(0);
    page->getSoftkeys()[1].onPress();
    Draw();
    EXPECT_FALSE(arp_sets.back().value.enabled);

    // The Arp tab: the same page in its Arp view.
    wavex_ui::UINavigator::instance().pop();
    page = wavex_ui::createArpPage();
    wavex_ui::UINavigator::instance().push(page);
    Draw();
    tabs = FindType(lv_screen_active(), &lv_tabview_class);
    auto* arp = lv_obj_get_child(lv_tabview_get_content(tabs), 2);
    const auto count = lv_obj_get_child_count(arp);
    EXPECT_GE(count, 8u);
    page->encoderBindings()[1].onSteps(page.get(), 1, 1);
    Draw();
    EXPECT_EQ(arp_sets.back().value.mode, 1);
    EXPECT_EQ(lv_obj_get_child_count(arp), count);
}

// Perform's softkey 1 swaps Pads and Keys (it was the in-page tab bar); the Arp view has no
// such key. Neither has a Back softkey (decision 18).
TEST_F(PlayPageTest, PerformHasAPadsKeysToggleAndNeitherViewHasABackSoftkey) {
    auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Keys");
    ASSERT_TRUE(keys[0].onPress);
    keys[0].onPress();
    Draw();
    EXPECT_EQ(page->getSoftkeys()[0].label, "Pads");
    page->getSoftkeys()[0].onPress();
    Draw();
    EXPECT_EQ(page->getSoftkeys()[0].label, "Keys");
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    wavex_ui::UINavigator::instance().pop();
    page = wavex_ui::createArpPage();
    wavex_ui::UINavigator::instance().push(page);
    Draw();
    for (const auto& key: page->getSoftkeys()) {
        EXPECT_NE(key.label, "Back");
        EXPECT_NE(key.label, "Pads");
        EXPECT_NE(key.label, "Keys");
    }
    EXPECT_TRUE(page->getSoftkeys()[0].label.empty());
}

TEST_F(PlayPageTest, StaleReadbackAndReconnectCannotEditAnotherTrack) {
    const auto old_reply = arp_reply;
    respond_arp = false;
    wavex_ui::setCurrentTrack(7);
    page->onTrackChanged();
    arp_reply = old_reply;
    respond_arp = true;
    Draw();
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    Draw();
    Draw();  // fresh correlated GET for Track 8
    Draw();  // accept its response on the next service tick
    ASSERT_TRUE(page->getSoftkeys()[1].enabled);
    page->getSoftkeys()[1].onPress();
    Draw();
    ASSERT_FALSE(arp_sets.empty());
    EXPECT_EQ(arp_sets.back().track, 7);
    link_alive = false;
    Draw();
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    link_alive = true;
    Draw();
    Draw();
    EXPECT_TRUE(page->getSoftkeys()[1].enabled);
}

TEST_F(PlayPageTest, ArpTimeoutRecoversThroughReadWithoutReplayingMutation) {
    char reply[32];
    respond_arp = false;
    ASSERT_TRUE(page->consoleCommand("ARP 0 1", reply, sizeof(reply)));
    ASSERT_EQ(arp_sets.size(), 1u);
    EXPECT_FALSE(page->canLeave());
    ticks += 5100;
    Draw();
    EXPECT_TRUE(page->canLeave());
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    respond_arp = true;
    for (int i = 0; i < 5; ++i)
        Draw();
    EXPECT_TRUE(page->getSoftkeys()[1].enabled);
    EXPECT_EQ(arp_sets.size(), 1u);
}

// Navigation conventions (2026-12-13): NAV_A selects the field, NAV_B changes it. Neither
// Value -/+, < Param / Param > nor the transpose pairs exist.
TEST_F(PlayPageTest, NavASelectsTheFieldAndNavBChangesIt) {
    Draw();
    Draw();
    // Cutoff is selected: NAV_A does not change its value ...
    page->onInput({wavex_ui::InputType::EncoderRight});
    page->onInput({wavex_ui::InputType::EncoderRight});
    EXPECT_TRUE(controls.empty());
    // ... one event moves one field (now ATTACK), and NAV_B sends its value.
    page->onInput({wavex_ui::InputType::EncoderUp});
    ASSERT_EQ(controls.size(), 1u);
    EXPECT_EQ(controls.back().parameter, WaveX::Protocol::PARAM_ENVELOPE_ATTACK);
    Draw();
    Draw();                                              // the edit's readback unlocks the group
    page->onInput({wavex_ui::InputType::EncoderRight});  // DECAY
    page->onInput({wavex_ui::InputType::EncoderUp});
    ASSERT_EQ(controls.size(), 2u);
    EXPECT_EQ(controls.back().parameter, WaveX::Protocol::PARAM_ENVELOPE_DECAY);
}

TEST_F(PlayPageTest, NavAWalksTrackOctaveAndSemiAndNavBChangesTheTranspose) {
    using wavex_ui::InputType;
    for (int i = 0; i < 6; ++i)
        page->onInput({InputType::EncoderRight});  // TRACK
    page->onInput({InputType::EncoderUp});
    EXPECT_EQ(wavex_ui::getCurrentTrack(), 1);
    page->onInput({InputType::EncoderRight});  // OCTAVE: pads start on the first kit pad
    auto* pad = FindType(lv_obj_get_child(lv_tabview_get_content(tabs), 0), &lv_button_class);
    ASSERT_NE(pad, nullptr);
    lv_obj_send_event(pad, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(pad, LV_EVENT_RELEASED, nullptr);
    const int base = on_notes.back();
    page->onInput({InputType::EncoderUp});
    lv_obj_send_event(pad, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(pad, LV_EVENT_RELEASED, nullptr);
    EXPECT_EQ(on_notes.back(), base + 12);
    page->onInput({InputType::EncoderRight});  // SEMI
    page->onInput({InputType::EncoderDown});
    lv_obj_send_event(pad, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(pad, LV_EVENT_RELEASED, nullptr);
    EXPECT_EQ(on_notes.back(), base + 11);
}

TEST_F(PlayPageTest, PerformKeysHaveNoPairsAndAllOffStaysOnTheNormalRow) {
    const auto keys = page->getSoftkeys();
    for (const auto& key: keys) {
        for (const char* gone:
             {"< Param", "Param >", "Value -", "Value +", "Oct -", "Oct +", "Semi -", "Semi +"})
            EXPECT_NE(key.label, gone);
    }
    EXPECT_EQ(keys[0].label, "Keys");
    EXPECT_EQ(keys[1].label, "Arp On");
    EXPECT_EQ(keys[4].label, "All Off");
    EXPECT_EQ(keys[5].label, "Latch On");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    // One press releases a held pad.
    auto* pad = FindType(lv_obj_get_child(lv_tabview_get_content(tabs), 0), &lv_button_class);
    page->getSoftkeys()[5].onPress();  // Latch On: the pad stays down after release
    lv_obj_send_event(pad, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(pad, LV_EVENT_RELEASED, nullptr);
    EXPECT_TRUE(off_notes.empty());
    page->getSoftkeys()[4].onPress();
    EXPECT_EQ(off_notes, on_notes);
}

TEST_F(PlayPageTest, ArpViewEncodersSelectAndChangeAndPushFlipsOnOffFields) {
    using wavex_ui::InputType;
    wavex_ui::UINavigator::instance().pop();
    page = wavex_ui::createArpPage();
    wavex_ui::UINavigator::instance().push(page);
    Draw();
    Draw();
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[5].label, "Arp On");
    for (unsigned i = 0; i < 5; ++i)
        EXPECT_TRUE(keys[i].label.empty()) << i;
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    // ENABLE is selected; a push turns it on.
    page->onInput({InputType::ButtonPress, static_cast<uint8_t>(wavex_ui::PanelKey::NavBPush)});
    Draw();
    ASSERT_FALSE(arp_sets.empty());
    EXPECT_TRUE(arp_sets.back().value.enabled);
    // NAV_A moves to MODE, NAV_B changes it.
    page->onInput({InputType::EncoderRight});
    page->onInput({InputType::EncoderUp});
    Draw();
    EXPECT_EQ(arp_sets.back().value.mode, 1);
}
