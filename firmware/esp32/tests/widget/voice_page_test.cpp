// Voice editor page (Stage 7a): addresses the cursor Voice, not a (Track, layer).
#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_voice_page.h"

#include <cstring>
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
        Clear();
        wavex_ui::setCurrentTrack(0);
        wavex_ui::followCurrentTrack();
    }
    void TearDown() override {
        if (page)
            wavex_ui::UINavigator::instance().pop();
        page.reset();
    }
    void Open() {
        page = wavex_ui::createVoicePage();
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
bool inter_mcu_get_voice_edit(VoiceEditSyncMessage*) {
    return false;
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

// Browse mode owns Voice browsing and import (Stage 7b): the editor has no Browse
// softkey on any stage. (The tab strip's Browse button is gone from the page itself;
// its width is no longer reserved, which the layout tests of the other stages cover.)
TEST_F(VoicePageTest, HasNoBrowseSoftkeyOnAnyStage) {
    Open();
    Draw(10);
    for (const char* stage: {"Osc", "Env", "Amp", "Filter", "Mod", "LFO"}) {
        const std::string command = std::string("TAB ") + stage;
        page->consoleCommand(command.c_str(), stage_reply, sizeof(stage_reply));
        Draw(3);
        for (const auto& key: page->getSoftkeys())
            EXPECT_NE(key.label, "Browse") << stage;
        for (const auto& key: page->getShiftedSoftkeys())
            EXPECT_NE(key.label, "Browse") << stage;
    }
}
