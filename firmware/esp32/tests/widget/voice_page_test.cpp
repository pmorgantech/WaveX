// Voice editor page (Stage 7a): addresses the cursor Voice, not a (Track, layer).
#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_voice_page.h"

#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace WaveX::Protocol;
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0;
bool link_alive = true;
std::vector<VoiceEditOpMessage> edit_requests;
std::vector<VoiceOscOpMessage> osc_requests;
std::vector<VoiceLfoOpMessage> lfo_requests;
std::vector<VoiceModOpMessage> mod_requests;
// Every Track reports one Preset whose only Voice is slot 3, id 30.
bool bound = true;
// When set, the Voice edit read is answered with a loaded Voice (default sound).
bool serve_edit = false;
int pickers_opened = 0;
uint8_t picker_current = 0xFF;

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
class VoicePageTest : public ::testing::Test {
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
        link_alive = true;
        bound = true;
        serve_edit = false;
        pickers_opened = 0;
        Clear();
        wavex_ui::setCurrentTrack(0);
        wavex_ui::followCurrentTrack();
    }
    void TearDown() override {
        if (page)
            wavex_ui::UINavigator::instance().pop();
        page.reset();
    }
    void Open(wavex_ui::UIVoicePage::Stage stage = wavex_ui::UIVoicePage::Stage::Oscillator) {
        page = wavex_ui::createVoiceStagePage(stage);
        wavex_ui::UINavigator::instance().push(page);
        Draw(3);
    }
    void Draw(int count = 1) {
        for (int i = 0; i < count; ++i) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    static void Clear() {
        edit_requests.clear();
        osc_requests.clear();
        lfo_requests.clear();
        mod_requests.clear();
    }
    static size_t Requests() { return edit_requests.size() + osc_requests.size(); }
    std::string Context() const { return page->contextLine(); }
};
char stage_reply[64];
const char* kHint = "Not on Track 1 - notes play Track 1's Preset";
}  // namespace

namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
std::shared_ptr<UIPage> createKeyMapPage() {
    return nullptr;
}
std::shared_ptr<UIPage> createSampleMapPage() {
    return nullptr;
}
std::shared_ptr<UIPage> createGlobalLfoPage() {
    return nullptr;
}
std::shared_ptr<UIPage> createAllocationPage(uint8_t) {
    return nullptr;
}
std::shared_ptr<UIPage> createPlaybackPickerPage(uint8_t current, std::function<bool(uint8_t)>) {
    ++pickers_opened;
    picker_current = current;
    return std::make_shared<EmptyPage>();
}
std::shared_ptr<UIPage> createVoiceTagsPage() {
    return std::make_shared<EmptyPage>();
}
}  // namespace wavex_ui

bool inter_mcu_backend_link_alive() {
    return link_alive;
}
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    if (!bound)
        return false;
    *out = TrackBindingMessage{};
    out->track = track;
    out->preset_slot = 1;
    out->preset_id = 10;
    out->pool_slot = 3;
    out->voice_id = 30;
    std::strcpy(out->voice_name, "Home");
    out->ref_count = 1;
    out->ref_voices[0] = 3;
    return true;
}
esp_err_t inter_mcu_send_voice_edit(const VoiceEditOpMessage& request) {
    edit_requests.push_back(request);
    return ESP_OK;
}
esp_err_t inter_mcu_send_oscillator(const VoiceOscOpMessage& request) {
    osc_requests.push_back(request);
    return ESP_OK;
}
esp_err_t inter_mcu_send_voice_lfo(const VoiceLfoOpMessage& request) {
    lfo_requests.push_back(request);
    return ESP_OK;
}
esp_err_t inter_mcu_send_modulator(const VoiceModOpMessage& request) {
    mod_requests.push_back(request);
    return ESP_OK;
}
bool inter_mcu_get_voice_edit(VoiceEditSyncMessage* out) {
    if (!serve_edit || edit_requests.empty())
        return false;
    const auto& last = edit_requests.back();
    *out = VoiceEditSyncMessage{};
    out->request_id = last.request_id;
    out->revision = 1;
    out->voice = last.voice;
    out->voice_id = last.voice_id;
    out->valid = 1;
    return true;
}
bool inter_mcu_get_oscillator(VoiceOscSyncMessage*) {
    return false;
}
bool inter_mcu_get_voice_lfo(VoiceLfoSyncMessage*) {
    return false;
}
bool inter_mcu_get_modulator(VoiceModSyncMessage*) {
    return false;
}

TEST_F(VoicePageTest, AddressesTheTracksFirstVoiceByDefaultWithoutAHint) {
    Open();
    ASSERT_FALSE(edit_requests.empty());
    ASSERT_FALSE(osc_requests.empty());
    EXPECT_EQ(edit_requests.back().voice, 3);
    EXPECT_EQ(edit_requests.back().voice_id, 30u);
    EXPECT_EQ(osc_requests.back().voice, 3);
    EXPECT_EQ(osc_requests.back().voice_id, 30u);
    EXPECT_NE(Context().find("V4 Home / Track 1"), std::string::npos) << Context();
    EXPECT_EQ(Context().find(kHint), std::string::npos) << Context();
}

// A Voice outside the Track's Preset (here an unassigned one) is fully editable:
// every request names exactly that Voice, and the page says notes play the Track.
TEST_F(VoicePageTest, AddressesAnUnassignedCursorVoiceAndShowsTheHint) {
    wavex_ui::setCurrentVoice({9, 77, "Loose"});
    Open();
    ASSERT_FALSE(edit_requests.empty());
    ASSERT_FALSE(osc_requests.empty());
    for (const auto& r: edit_requests) {
        EXPECT_EQ(r.voice, 9);
        EXPECT_EQ(r.voice_id, 77u);
    }
    for (const auto& r: osc_requests) {
        EXPECT_EQ(r.voice, 9);
        EXPECT_EQ(r.voice_id, 77u);
    }
    EXPECT_NE(Context().find("V10 Loose / Track 1"), std::string::npos) << Context();
    EXPECT_NE(Context().find(kHint), std::string::npos) << Context();
}

TEST_F(VoicePageTest, FollowsTheCursorWhenItMoves) {
    Open();
    Clear();
    wavex_ui::setCurrentVoice({9, 77, "Loose"});
    Draw(3);
    ASSERT_FALSE(edit_requests.empty());
    EXPECT_EQ(edit_requests.back().voice, 9);
    EXPECT_EQ(edit_requests.back().voice_id, 77u);
    EXPECT_NE(Context().find(kHint), std::string::npos) << Context();
    // The cursor goes back to a Voice the Track plays: re-addressed, hint gone.
    wavex_ui::followCurrentTrack();
    Clear();
    Draw(3);
    ASSERT_FALSE(edit_requests.empty());
    EXPECT_EQ(edit_requests.back().voice, 3);
    EXPECT_EQ(edit_requests.back().voice_id, 30u);
    EXPECT_EQ(Context().find(kHint), std::string::npos) << Context();
}

TEST_F(VoicePageTest, NoCursorVoiceSelectsNothingAndSendsNothing) {
    wavex_ui::clearCurrentVoice();
    Open();
    Draw(10);
    EXPECT_EQ(Requests(), 0u);
    EXPECT_TRUE(lfo_requests.empty());
    EXPECT_TRUE(mod_requests.empty());
    EXPECT_EQ(Context(), "No Voice selected");
}

TEST_F(VoicePageTest, ConsoleStateNamesTheVoice) {
    wavex_ui::setCurrentVoice({9, 77, "Loose"});
    Open();
    char out[512] = "";
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "voice=9"), nullptr) << out;
    EXPECT_NE(std::strstr(out, "voiceid=77"), nullptr) << out;
}

// Voice mode owns Voice browsing and import (Voices tab): the editor has no Browse
// softkey on any stage. Each stage is its own page now (a tab of Voice mode), so this opens
// them one at a time.
TEST_F(VoicePageTest, HasNoBrowseOrBackSoftkeyOnAnyStage) {
    using Stage = wavex_ui::UIVoicePage::Stage;
    for (Stage stage:
         {Stage::Oscillator, Stage::Envelopes, Stage::Amp, Stage::Filter, Stage::Mod, Stage::Lfo}) {
        Open(stage);
        Draw(10);
        for (const auto& key: page->getSoftkeys()) {
            EXPECT_NE(key.label, "Browse") << int(stage);
            EXPECT_NE(key.label, "Back") << int(stage);
        }
        for (const auto& key: page->getShiftedSoftkeys()) {
            EXPECT_NE(key.label, "Browse") << int(stage);
            EXPECT_NE(key.label, "Back") << int(stage);
            // The stage tabs are the mode's (TAB_PREV / TAB_NEXT), not softkeys.
            EXPECT_NE(key.label, "< Stage") << int(stage);
            EXPECT_NE(key.label, "Stage >") << int(stage);
        }
        wavex_ui::UINavigator::instance().pop();
        page.reset();
    }
}

// A walk over every object of every stage page finds no "Browse" label and ends: the
// first version of this check (Stage 7b) hung the test binary. Bounded, so a cycle in
// the tree fails here instead of hanging.
static size_t CountLabels(lv_obj_t* obj, const char* text, size_t& visited) {
    if (++visited > 20000)
        return 0;
    size_t found =
        lv_obj_check_type(obj, &lv_label_class) && !std::strcmp(lv_label_get_text(obj), text) ? 1
                                                                                              : 0;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        found += CountLabels(lv_obj_get_child(obj, static_cast<int32_t>(i)), text, visited);
    return found;
}
TEST_F(VoicePageTest, AWalkOfEveryStagePageEndsAndFindsNoBrowseLabel) {
    using Stage = wavex_ui::UIVoicePage::Stage;
    for (Stage stage:
         {Stage::Oscillator, Stage::Envelopes, Stage::Amp, Stage::Filter, Stage::Mod, Stage::Lfo}) {
        Open(stage);
        Draw(10);
        size_t visited = 0;
        EXPECT_EQ(CountLabels(lv_screen_active(), "Browse", visited), 0u) << int(stage);
        EXPECT_GT(visited, 10u) << int(stage);
        EXPECT_LE(visited, 20000u) << int(stage);
        RecordProperty(("objects_" + std::to_string(int(stage))).c_str(),
                       static_cast<int>(visited));
        wavex_ui::UINavigator::instance().pop();
        page.reset();
    }
}

// A stage page shows exactly its own stage: the console says which, and the editors of
// the other stages are not built.
TEST_F(VoicePageTest, EachStagePageShowsItsOwnStage) {
    using Stage = wavex_ui::UIVoicePage::Stage;
    const std::pair<Stage, const char*> stages[] = {{Stage::Oscillator, "Osc"},
                                                    {Stage::Envelopes, "Env"},
                                                    {Stage::Amp, "Amp"},
                                                    {Stage::Filter, "Filter"},
                                                    {Stage::Mod, "Mod"},
                                                    {Stage::Lfo, "LFO"}};
    for (const auto& [stage, name]: stages) {
        Open(stage);
        char out[512] = "";
        page->consoleState(out, sizeof(out), 0);
        const std::string expected = std::string("stage=") + name;
        EXPECT_NE(std::strstr(out, expected.c_str()), nullptr) << out;
        wavex_ui::UINavigator::instance().pop();
        page.reset();
    }
}

// NAV_A (Left/Right) walks the parameters and NAV_B (Up/Down) changes the focused value;
// neither moves between stages and there is no Edit key.
TEST_F(VoicePageTest, NavAWalksParametersAndNavBChangesTheFocusedValue) {
    serve_edit = true;
    Open(wavex_ui::UIVoicePage::Stage::Amp);
    Draw(3);
    char out[512] = "";
    page->consoleState(out, sizeof(out), 0);
    ASSERT_NE(std::strstr(out, "editready=1"), nullptr) << out;
    ASSERT_NE(std::strstr(out, "instgain=1000"), nullptr) << out;
    ASSERT_NE(std::strstr(out, "instpan=500"), nullptr) << out;
    // The focus starts on LEVEL; NAV_B changes it.
    page->onInput({wavex_ui::InputType::EncoderUp});
    out[0] = '\0';
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "instgain=1010"), nullptr) << out;
    EXPECT_NE(std::strstr(out, "instpan=500"), nullptr) << out;
    // NAV_A moves to PAN; a NAV_B turn then changes PAN and leaves LEVEL alone.
    page->onInput({wavex_ui::InputType::EncoderRight});
    page->onInput({wavex_ui::InputType::EncoderDown});
    out[0] = '\0';
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "instgain=1010"), nullptr) << out;
    EXPECT_NE(std::strstr(out, "instpan=490"), nullptr) << out;
    EXPECT_NE(std::strstr(out, "stage=Amp"), nullptr) << out;
}

// NAV_A reaches the ENV row and NAV_B changes the envelope; the pane says which.
TEST_F(VoicePageTest, TheEnvRowSelectsTheEnvelopeWithNavB) {
    Open(wavex_ui::UIVoicePage::Stage::Envelopes);
    char out[512] = "";
    page->consoleState(out, sizeof(out), 0);
    ASSERT_NE(std::strstr(out, "env=1"), nullptr) << out;
    size_t visited = 0;
    EXPECT_EQ(CountLabels(lv_screen_active(), "ENV 1 OF 3", visited), 1u);
    page->onInput({wavex_ui::InputType::EncoderUp});
    out[0] = '\0';
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "env=2"), nullptr) << out;
    visited = 0;
    EXPECT_EQ(CountLabels(lv_screen_active(), "ENV 2 OF 3", visited), 1u);
    // The list stops at its ends.
    page->onInput({wavex_ui::InputType::EncoderUp});
    page->onInput({wavex_ui::InputType::EncoderUp});
    out[0] = '\0';
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "env=3"), nullptr) << out;
    // NAV_A leaves the selector for ATTACK; NAV_B then no longer changes the envelope.
    page->onInput({wavex_ui::InputType::EncoderRight});
    page->onInput({wavex_ui::InputType::EncoderDown});
    out[0] = '\0';
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "env=3"), nullptr) << out;
}

// Slot 0 Key Map, 4 Revert, 5 Apply on every stage; slots 1-3 are the stage's actions.
// Nothing is left for the Shift row.
TEST_F(VoicePageTest, TheNormalRowIsUniformAndTheShiftedRowIsEmpty) {
    using Stage = wavex_ui::UIVoicePage::Stage;
    struct Case {
        Stage stage;
        const char* keys[6];
    };
    const Case cases[] = {
        {Stage::Oscillator,
         {"Key Map", "Sample Map", "Playback...", "Polyphony", "Revert", "Apply"}},
        {Stage::Envelopes, {"Key Map", "Polyphony", "", "Mod", "Revert", "Apply"}},
        {Stage::Amp, {"Key Map", "Polyphony", "", "", "Revert", "Apply"}},
        {Stage::Filter, {"Key Map", "Polyphony", "", "", "Revert", "Apply"}},
        {Stage::Mod, {"Key Map", "Polyphony", "", "Clear", "Revert", "Apply"}},
        {Stage::Lfo, {"Key Map", "Polyphony", "", "Global LFO", "Revert", "Apply"}},
    };
    for (const auto& c: cases) {
        Open(c.stage);
        Draw(3);
        const auto keys = page->getSoftkeys();
        for (size_t i = 0; i < keys.size(); ++i)
            EXPECT_EQ(keys[i].label, c.keys[i]) << int(c.stage) << " slot " << i;
        for (const auto& key: page->getShiftedSoftkeys())
            EXPECT_TRUE(key.label.empty()) << int(c.stage) << " " << key.label;
        wavex_ui::UINavigator::instance().pop();
        page.reset();
    }
}

// Playback... needs an editable oscillator; with nothing read yet it is disabled, and a
// push on the Osc stage opens nothing.
TEST_F(VoicePageTest, PlaybackIsDisabledUntilTheOscillatorIsReadAndPushOpensNothingElsewhere) {
    Open();
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    page->onInput({wavex_ui::InputType::EncoderClick});
    EXPECT_EQ(pickers_opened, 0);
    wavex_ui::UINavigator::instance().pop();
    page.reset();
    Open(wavex_ui::UIVoicePage::Stage::Amp);
    page->onInput({wavex_ui::InputType::EncoderClick});
    EXPECT_EQ(pickers_opened, 0);
}

// HIL bug 5: the tab host keeps the LFO page across tab visits and re-enters it; the selected
// LFO belongs to the Voice, so LFO 2 must still be selected after a round trip to Amp.
TEST_F(VoicePageTest, TheSelectedLfoSurvivesALeaveAndReturnOnTheSameVoice) {
    Open(wavex_ui::UIVoicePage::Stage::Lfo);
    char reply[32] = "", out[512] = "";
    ASSERT_TRUE(page->consoleCommand("LFO 2", reply, sizeof(reply)));
    page->consoleState(out, sizeof(out), 0);
    ASSERT_NE(std::strstr(out, "lfo=2"), nullptr) << out;

    auto& nav = wavex_ui::UINavigator::instance();
    nav.pop();  // another tab takes the stage; the host still holds this page
    nav.push(page);
    Draw(3);
    out[0] = '\0';
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "lfo=2"), nullptr) << out;
}

// HIL: Env 3 selected on the Env tab must still be Env 3 after a round trip to Mod.
TEST_F(VoicePageTest, TheSelectedEnvelopeSurvivesALeaveAndReturnOnTheSameVoice) {
    Open(wavex_ui::UIVoicePage::Stage::Envelopes);
    char reply[32] = "", out[512] = "";
    ASSERT_TRUE(page->consoleCommand("ENV 3", reply, sizeof(reply)));
    page->consoleState(out, sizeof(out), 0);
    ASSERT_NE(std::strstr(out, "env=3"), nullptr) << out;

    auto& nav = wavex_ui::UINavigator::instance();
    nav.pop();
    nav.push(page);
    Draw(3);
    out[0] = '\0';
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "env=3"), nullptr) << out;
}

TEST_F(VoicePageTest, ADifferentVoiceStartsOnLfoOne) {
    Open(wavex_ui::UIVoicePage::Stage::Lfo);
    char reply[32] = "", out[512] = "";
    ASSERT_TRUE(page->consoleCommand("LFO 2", reply, sizeof(reply)));
    auto& nav = wavex_ui::UINavigator::instance();
    nav.pop();
    wavex_ui::CursorObject other;
    other.slot = 9;
    other.id = 90;
    wavex_ui::setCurrentVoice(other);
    nav.push(page);
    Draw(3);
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "lfo=1"), nullptr) << out;
}
