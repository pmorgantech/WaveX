#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_voice_tags_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0, read_id = 0, gets = 0;
bool alive = true, respond = true;
VoiceZoneSyncMessage status;
std::vector<VoiceOpMessage> mutations;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
class VoiceTagsPageTest : public ::testing::Test {
   protected:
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
        alive = respond = true;
        status = {};
        status.loaded = 1;
        status.revision = 7;
        mutations.clear();
        gets = 0;
        wavex_ui::setCurrentTrack(0);
        wavex_ui::followCurrentTrack();
        SelectVoice(9, 77);  // unassigned: the Track plays nothing (no binding in this test)
        page = wavex_ui::createVoiceTagsPage();
        wavex_ui::UINavigator::instance().push(page);
        Advance(5);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    static void SelectVoice(uint8_t slot, uint32_t id) {
        wavex_ui::CursorObject voice;
        voice.slot = slot;
        voice.id = id;
        std::snprintf(voice.name, sizeof(voice.name), "Orphan");
        wavex_ui::setCurrentVoice(voice);
    }
    std::string Label() { return lv_label_get_text(lv_obj_get_child(page->root(), -1)); }
    void Advance(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    void Press(unsigned key) {
        const auto keys = page->getSoftkeys();
        ASSERT_TRUE(keys[key].enabled);
        ASSERT_TRUE(keys[key].onPress);
        keys[key].onPress();
        Advance(1);
    }
    std::shared_ptr<wavex_ui::UIPage> page;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
// Track 1 plays the Voice in slot 4 only, so the cursor Voice (slot 9) is unassigned.
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    *out = TrackBindingMessage(track, TRACK_BINDING_PATCH);
    out->ref_count = 1;
    out->ref_voices[0] = 4;
    return true;
}
esp_err_t inter_mcu_send_voice_edit(const VoiceOpMessage& request) {
    read_id = request.request_id;
    status.voice = request.slot;
    status.voice_id = request.voice_id;
    if (request.op != VOICE_OP_GET_PAD_MAP) {
        mutations.push_back(request);
        status.busy = 1;
    } else
        ++gets;
    return ESP_OK;
}
bool inter_mcu_get_voice_map(VoiceZoneSyncMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = read_id;
    return true;
}

TEST_F(VoiceTagsPageTest, MultipleCategoriesWaitForExplicitApplyAndConfirmedReadback) {
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("TAG 0", reply, sizeof(reply)));
    ASSERT_TRUE(page->consoleCommand("TAG 7", reply, sizeof(reply)));
    EXPECT_TRUE(mutations.empty());
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].tags, 0x81);
    EXPECT_EQ(mutations[0].revision, 7u);
    EXPECT_EQ(mutations[0].slot, 9);  // the cursor Voice, not a Track
    EXPECT_EQ(mutations[0].voice_id, 77u);
    EXPECT_EQ(mutations[0].op, VOICE_OP_SET_TAGS);
    EXPECT_NE(Label().find("Not on Track 1 - notes play Track 1's Preset"), std::string::npos);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    status.busy = 0;
    status.tags = 0x81;
    status.revision = 8;
    status.completed_request_id = mutations[0].request_id;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    ASSERT_TRUE(page->consoleCommand("TAG 2", reply, sizeof(reply)));
    Press(4);
    EXPECT_EQ(mutations.size(), 1u);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
}
TEST_F(VoiceTagsPageTest, StaleAndDisconnectedStateCannotAuthorizeEdits) {
    respond = false;
    Advance(20);
    char reply[32];
    EXPECT_FALSE(page->consoleCommand("TAG 0", reply, sizeof(reply)));
    alive = false;
    Advance(3);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    EXPECT_TRUE(mutations.empty());
}

TEST_F(VoiceTagsPageTest, NoCursorVoiceSendsNothingAndSaysSo) {
    wavex_ui::clearCurrentVoice();
    Advance(5);  // the page notices the cursor change
    gets = 0;
    Advance(20);
    EXPECT_EQ(gets, 0u);
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(Label(), "No Voice selected");
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
}
TEST_F(VoiceTagsPageTest, CursorMoveReReadsTheNewVoiceAndStaleEchoIsRejected) {
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("TAG 0", reply, sizeof(reply)));
    SelectVoice(11, 111);
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);  // staged tags belong to the old Voice
    ASSERT_TRUE(page->consoleCommand("TAG 1", reply, sizeof(reply)));
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].slot, 11);
    EXPECT_EQ(mutations[0].voice_id, 111u);
    EXPECT_EQ(mutations[0].tags, 0x02);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(VoiceTagsPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// NAV_A and NAV_B both walk the tags (no < Tag / Tag > keys), and a push toggles the
// focused one; Toggle is the touch equivalent.
TEST_F(VoiceTagsPageTest, BothEncodersWalkTheTagsAndNoKeyRepeatsThem) {
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "");
    EXPECT_EQ(keys[1].label, "");
    EXPECT_EQ(keys[2].label, "");
    EXPECT_EQ(keys[3].label, "Toggle");
    EXPECT_EQ(keys[4].label, "Revert");
    EXPECT_EQ(keys[5].label, "Apply");
    page->onInput({wavex_ui::InputType::EncoderRight});  // tag 1
    page->onInput({wavex_ui::InputType::EncoderDown});   // back to tag 0
    page->onInput({wavex_ui::InputType::EncoderDown});   // wraps to tag 7
    page->onInput({wavex_ui::InputType::EncoderClick});
    char out[256] = "";
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "tags=128"), nullptr) << out;
    page->onInput({wavex_ui::InputType::EncoderUp});  // tag 0
    Press(3);
    out[0] = '\0';
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "tags=129"), nullptr) << out;
}
