#include <gtest/gtest.h>

#include "ui/ui_navigator.h"
#include "ui/ui_playback_picker_page.h"

#include "audio/sample_playback.hpp"
#include <cstring>
#include <string>
#include <vector>

namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0;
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
std::vector<uint8_t> used;
bool accept = true;
bool Shows(lv_obj_t* obj, const char* text) {
    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN))
        return false;
    if (lv_obj_check_type(obj, &lv_label_class) && std::strstr(lv_label_get_text(obj), text))
        return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (Shows(lv_obj_get_child(obj, static_cast<int32_t>(i)), text))
            return true;
    return false;
}
class PlaybackPickerTest : public ::testing::Test {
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
        used.clear();
        accept = true;
    }
    void TearDown() override {
        if (open_)
            wavex_ui::UINavigator::instance().pop();
    }
    void Open(uint8_t current) {
        page = wavex_ui::createPlaybackPickerPage(current, [](uint8_t value) {
            used.push_back(value);
            return accept;
        });
        wavex_ui::UINavigator::instance().push(page);
        open_ = true;
        Advance(2);
    }
    void Advance(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    int Pick() {
        char out[128] = "";
        page->consoleState(out, sizeof(out), 0);
        int pick = -1;
        const char* at = std::strstr(out, "pick=");
        if (at)
            pick = std::atoi(at + 5);
        return pick;
    }
    std::string State() {
        char out[128] = "";
        page->consoleState(out, sizeof(out), 0);
        return out;
    }
    std::shared_ptr<wavex_ui::UIPage> page;
    bool open_ = false;
};
}  // namespace

TEST_F(PlaybackPickerTest, StartsOnTheCurrentModeAndSaysWhatItIs) {
    Open(3);
    EXPECT_EQ(Pick(), 3);
    EXPECT_NE(State().find("pickcur=3"), std::string::npos) << State();
    EXPECT_TRUE(Shows(page->root(), "EII"));
    EXPECT_TRUE(Shows(page->root(), "Up to 2 notes at once"));
    EXPECT_STREQ(page->name(), "Playback");
}

TEST_F(PlaybackPickerTest, EveryEncoderTurnWalksTheListAndItStopsAtBothEnds) {
    Open(0);
    page->onInput({wavex_ui::InputType::EncoderLeft});
    page->onInput({wavex_ui::InputType::EncoderDown});
    EXPECT_EQ(Pick(), 0);
    page->onInput({wavex_ui::InputType::EncoderRight});
    EXPECT_EQ(Pick(), 1);
    page->onInput({wavex_ui::InputType::EncoderUp});
    EXPECT_EQ(Pick(), 2);
    for (int i = 0; i < 20; ++i)
        page->onInput({wavex_ui::InputType::EncoderRight});
    EXPECT_EQ(Pick(), WaveX::Audio::Playback::Last);
    EXPECT_TRUE(Shows(page->root(), "DSS-1 6-bit"));
}

TEST_F(PlaybackPickerTest, PushUsesTheSelectedModeAndPops) {
    Open(0);
    for (int i = 0; i < 6; ++i)
        page->onInput({wavex_ui::InputType::EncoderRight});
    page->onInput({wavex_ui::InputType::EncoderClick});
    ASSERT_EQ(used.size(), 1u);
    EXPECT_EQ(used[0], 6);  // DSS-1 8-bit
    EXPECT_NE(wavex_ui::UINavigator::instance().active(), page);
    open_ = false;
}

TEST_F(PlaybackPickerTest, ARefusedUseStaysOpenAndSaysTheVoiceIsBusy) {
    accept = false;
    Open(1);
    page->getSoftkeys()[5].onPress();
    ASSERT_EQ(used.size(), 1u);
    EXPECT_EQ(used[0], 1);
    EXPECT_TRUE(Shows(page->root(), "Voice is busy"));
    page->onInput({wavex_ui::InputType::EncoderRight});
    EXPECT_FALSE(Shows(page->root(), "Voice is busy"));
}

TEST_F(PlaybackPickerTest, SoftkeysAreCancelAndUseAndShiftIsEmpty) {
    Open(0);
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[5].label, "Use");
    EXPECT_EQ(keys[5].role, wavex_ui::SoftkeyRole::Primary);
    for (int i = 1; i < 5; ++i)
        EXPECT_TRUE(keys[static_cast<size_t>(i)].label.empty());
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    keys[0].onPress();
    EXPECT_TRUE(used.empty());
    open_ = false;
}
