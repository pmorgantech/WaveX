// Pad Sound page: NAV_A chooses the pad, NAV_B changes the focused field, a push auditions,
// and the softkey row no longer carries a pad pair.
#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/input_event.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pad_sound_page.h"
#include "ui_theme.h"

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

uint16_t pixels[1280 * 720];
uint32_t g_tick = 0;
VoicePadSoundSyncMessage g_state;
int g_auditions = 0;
uint8_t g_last_pad = 0xFF;

uint32_t Tick() {
    return g_tick;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(d);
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

class PadSoundPageTest : public ::testing::Test {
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
        g_state = {};
        g_state.valid = 1;
        g_state.sample_id = 1;
        g_state.revision = 1;
        g_auditions = 0;
        wavex_ui::CursorObject voice;
        voice.slot = 9;
        voice.id = 77;
        std::snprintf(voice.name, sizeof(voice.name), "Kit");
        wavex_ui::setCurrentVoice(voice);
        page_ = wavex_ui::createPadSoundPage(0);
        wavex_ui::UINavigator::instance().push(page_);
        Advance();
    }
    void TearDown() override {
        wavex_ui::UINavigator::instance().pop();
        page_.reset();
    }
    void Advance(int count = 20) {
        for (int i = 0; i < count; ++i) {
            g_tick += 50;
            lv_timer_handler();
            lv_refr_now(nullptr);
        }
    }
    void Turn(wavex_ui::InputType type, int count = 1) {
        for (int i = 0; i < count; ++i) {
            wavex_ui::InputEvent event{type};
            event.delta = 1;
            page_->onInput(event);
        }
        Advance();
    }
    int Field(const char* key) {
        char out[1024] = {};
        page_->consoleState(out, sizeof(out), 0);
        const std::string state = out;
        const auto pos = state.find(std::string(" ") + key + "=");
        return pos == std::string::npos ? -1
                                        : std::atoi(state.c_str() + pos + std::strlen(key) + 2);
    }
    std::vector<std::string> Labels() {
        std::vector<std::string> out;
        for (const auto& key: page_->getSoftkeys())
            out.push_back(key.label);
        return out;
    }
    std::shared_ptr<wavex_ui::UIPage> page_;
};

}  // namespace

bool inter_mcu_backend_link_alive() {
    return true;
}
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    *out = TrackBindingMessage{};
    out->track = track;
    out->preset_slot = 2;
    out->preset_id = 200;
    out->pool_slot = 9;
    out->voice_id = 77;
    out->ref_count = 1;
    out->ref_voices[0] = 9;
    return true;
}
esp_err_t inter_mcu_send_pad_sound(const VoicePadSoundOpMessage& r) {
    g_state.request_id = r.request_id;
    g_state.voice = r.voice;
    g_state.voice_id = r.voice_id;
    g_state.pad = r.pad;
    g_last_pad = r.pad;
    if (r.op != PAD_SOUND_GET && r.op != PAD_SOUND_INHERIT) {
        switch (r.op - PAD_SOUND_CUTOFF) {
            case 0:
                g_state.cutoff_hz = r.value;
                break;
            case 3:
                g_state.sustain = r.value;
                break;
            default:
                break;
        }
        g_state.own = 1;
        g_state.completed_request_id = r.request_id;
    }
    return ESP_OK;
}
bool inter_mcu_get_pad_sound(VoicePadSoundSyncMessage* out) {
    if (!g_state.request_id)
        return false;
    *out = g_state;
    return true;
}
void inter_mcu_retire_notes(WaveX::Comm::NoteSource) {}
esp_err_t inter_mcu_audition_note(uint8_t, uint8_t, uint8_t, WaveX::Comm::NoteSource) {
    ++g_auditions;
    return ESP_OK;
}

TEST_F(PadSoundPageTest, SoftkeysCarryNoPadPair) {
    EXPECT_EQ(Labels(), (std::vector<std::string>{"", "Audition", "Inherit", "", "", ""}));
}

TEST_F(PadSoundPageTest, NavATurnChoosesThePadAndStopsAtTheEnds) {
    EXPECT_EQ(Field("soundpad"), 1);
    Turn(wavex_ui::InputType::EncoderRight, 3);
    EXPECT_EQ(Field("soundpad"), 4);
    EXPECT_EQ(g_last_pad, 3);
    Turn(wavex_ui::InputType::EncoderLeft, 9);
    EXPECT_EQ(Field("soundpad"), 1);
    Turn(wavex_ui::InputType::EncoderRight, 40);
    EXPECT_EQ(Field("soundpad"), 16);
}

TEST_F(PadSoundPageTest, NavBTurnChangesTheFocusedFieldAndATapMovesTheFocus) {
    ASSERT_EQ(Field("soundfocus"), 0);
    ASSERT_EQ(Field("cutoff"), 20000);
    Turn(wavex_ui::InputType::EncoderDown);  // cutoff steps by 100 above 1 kHz
    EXPECT_EQ(Field("cutoff"), 19900);

    // Tap the SUSTAIN card (the fourth field).
    lv_obj_send_event(lv_obj_get_child(page_->root(), 3), LV_EVENT_CLICKED, nullptr);
    EXPECT_EQ(Field("soundfocus"), 3);
    Turn(wavex_ui::InputType::EncoderUp);  // sustain steps by 10 (one percent)
    EXPECT_EQ(Field("sustain"), 810);
    EXPECT_EQ(Field("cutoff"), 19900);
    EXPECT_EQ(Field("soundpad"), 1);  // NAV_B never moves the pad
}

TEST_F(PadSoundPageTest, EitherEncoderPushAuditionsThePad) {
    for (const auto key: {wavex_ui::PanelKey::NavAPush, wavex_ui::PanelKey::NavBPush}) {
        wavex_ui::InputEvent event{wavex_ui::InputType::ButtonPress};
        event.source_id = static_cast<uint8_t>(key);
        page_->onInput(event);
    }
    EXPECT_EQ(g_auditions, 2);
}
