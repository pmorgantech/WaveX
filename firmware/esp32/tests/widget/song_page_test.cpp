#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/mixer_solo.h"
#include "ui/ui_navigator.h"
#include "ui/ui_song_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
std::shared_ptr<UIPage> createPatternSlotsPage() {
    return {};
}
std::shared_ptr<UIPage> createProjectFilesPage() {
    return {};
}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 720];
uint32_t ticks = 0, read_id = 0, flushes = 0;
bool alive = true, respond = true;
SeqSongStatusMessage status;
std::vector<SeqSongOpMessage> mutations;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    ++flushes;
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
class SongPageTest : public ::testing::Test {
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
        status = {};
        mutations.clear();
        page = std::make_shared<wavex_ui::UISongPage>();
        wavex_ui::UINavigator::instance().push(page);
        Advance(5);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    void Name() {
        char reply[64];
        ASSERT_TRUE(page->consoleCommand("NAME Night", reply, sizeof(reply)));
    }
    void Press(unsigned key) {
        const auto keys = page->getSoftkeys();
        ASSERT_TRUE(keys[key].enabled);
        ASSERT_TRUE(keys[key].onPress);
        keys[key].onPress();
        Advance(1);
    }
    std::shared_ptr<wavex_ui::UISongPage> page;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_seq_song_op(const SeqSongOpMessage& request) {
    read_id = request.request_id;
    status.song = request.song;
    if (request.op != SEQ_SONG_GET) {
        mutations.push_back(request);
        status.busy = 1;
        status.active_request_id = request.request_id;
    }
    return ESP_OK;
}
std::vector<SeqSlotOpMessage> slot_ops;
esp_err_t inter_mcu_send_seq_slot_op(const SeqSlotOpMessage& request) {
    slot_ops.push_back(request);
    return ESP_OK;
}
bool inter_mcu_get_seq_song_status(SeqSongStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = read_id;
    return true;
}

TEST_F(SongPageTest, CreateAndPlaybackWaitForMatchingResults) {
    Name();
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SEQ_SONG_CREATE);
    EXPECT_STREQ(mutations[0].name, "Night");
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = mutations[0].request_id;
    status.completed_op = SEQ_SONG_CREATE;
    status.used = 1;
    status.length = 1;
    std::strcpy(status.name, "Night");
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
    Press(3);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, SEQ_SONG_PLAY);
    status.completed_request_id = mutations[1].request_id;
    status.completed_op = SEQ_SONG_PLAY;
    status.playing_song = 0;
    status.playing_repeat = 1;
    Advance(200);
    EXPECT_EQ(mutations.size(), 2u);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    EXPECT_STREQ(page->getSoftkeys()[3].label.c_str(), "Stop");
    Press(3);
    ASSERT_EQ(mutations.size(), 3u);
    EXPECT_EQ(mutations[2].op, SEQ_SONG_STOP);
}
TEST_F(SongPageTest, ArrangeReferenceRepeatsAndReorderWithStagedEdits) {
    status.used = 1;
    status.length = 2;
    std::strcpy(status.name, "Night");
    Advance(5);
    char reply[64];
    ASSERT_TRUE(page->consoleCommand("FIELD 1", reply, sizeof(reply)));
    page->onInput({wavex_ui::InputType::EncoderUp});
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SEQ_SONG_SET_ENTRY);
    EXPECT_EQ(mutations[0].pattern, 1);
    EXPECT_EQ(mutations[0].entry, 0);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = mutations[0].request_id;
    status.completed_op = SEQ_SONG_SET_ENTRY;
    status.entries[0].pattern = 1;
    Advance(5);
    const auto shifted = page->getShiftedSoftkeys();
    ASSERT_TRUE(shifted[3].enabled);
    shifted[3].onPress();
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, SEQ_SONG_MOVE);
    EXPECT_EQ(mutations[1].destination, 1);
}
TEST_F(SongPageTest, StaleReadbackAndReentryDoNotPermitEdits) {
    status.used = 1;
    status.length = 1;
    Advance(5);
    respond = false;
    Advance(20);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    const auto before = read_id;
    wavex_ui::UINavigator::instance().pop();
    Advance(20);
    EXPECT_EQ(read_id, before);
    wavex_ui::UINavigator::instance().push(page);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
}
TEST_F(SongPageTest, Preview) {
    status.used = 1;
    status.length = 8;
    std::strcpy(status.name, "Night drive");
    for (uint8_t i = 0; i < status.length; ++i)
        status.entries[i] = {static_cast<uint8_t>(i % 3), static_cast<uint8_t>(i + 1)};
    status.playing_song = 0;
    status.playing_entry = 1;
    status.playing_repeat = 2;
    status.busy = 1;
    status.active_request_id = 99;
    Advance(5);
    lv_refr_now(nullptr);
    if (const char* path = std::getenv("WAVEX_SONG_PREVIEW")) {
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
}

namespace {
lv_obj_t* FindType(lv_obj_t* obj, const lv_obj_class_t* type) {
    if (lv_obj_check_type(obj, type))
        return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (auto* found = FindType(lv_obj_get_child(obj, i), type))
            return found;
    return nullptr;
}
lv_obj_t* FindNameField(lv_obj_t* root) {
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) {
        auto* child = lv_obj_get_child(root, i);
        if (lv_obj_check_type(child, &lv_label_class) &&
            lv_obj_has_flag(child, LV_OBJ_FLAG_CLICKABLE))
            return child;
    }
    return nullptr;
}
}  // namespace
TEST_F(SongPageTest, NameSheetOpensOnFieldTapAndClosesOnCancel) {
    auto* field = FindNameField(page->root());
    ASSERT_NE(field, nullptr);
    EXPECT_EQ(FindType(page->root(), &lv_keyboard_class), nullptr);
    lv_obj_send_event(field, LV_EVENT_CLICKED, nullptr);
    auto* keyboard = FindType(page->root(), &lv_keyboard_class);
    ASSERT_NE(keyboard, nullptr);
    EXPECT_EQ(page->getSoftkeys()[0].label, "Cancel");
    EXPECT_EQ(page->getSoftkeys()[5].label, "Confirm");
    lv_obj_send_event(keyboard, LV_EVENT_CANCEL, nullptr);
    Advance(1);  // the sheet's cancel is deferred through lv_async_call
    EXPECT_EQ(FindType(page->root(), &lv_keyboard_class), nullptr);
}
TEST_F(SongPageTest, IdenticalStatusPollingDoesNotRepaint) {
    status.used = 1;
    status.length = 1;
    std::strcpy(status.name, "Steady");
    Advance(20);
    const auto before = flushes;
    Advance(30);
    EXPECT_EQ(flushes, before);
}

// EDIT on a Song: the focused section's Pattern becomes the working one (SEQ_SLOT_SELECT,
// as the Patterns tab does) and Sequence -> Steps opens (decision 17).
TEST_F(SongPageTest, EditSelectsTheSectionPatternAndOpensSteps) {
    EXPECT_FALSE(page->canEdit());  // no Song yet
    status.used = 1;
    status.length = 2;
    status.active_pattern = 3;
    status.entries[0].pattern = 0;
    status.entries[0].repeats = 1;
    status.entries[1].pattern = 5;
    status.entries[1].repeats = 2;
    std::strcpy(status.name, "Night");
    Advance(6);
    ASSERT_TRUE(page->canEdit());
    unsigned opened = 0;
    wavex_ui::UINavigator::instance().setModeFactory(wavex_ui::UiMode::Sequence, [&opened] {
        ++opened;
        return std::make_shared<EmptyPage>();
    });
    slot_ops.clear();
    // The section showing is the first, whose Pattern is not the working one yet.
    EXPECT_TRUE(page->onEdit());
    ASSERT_EQ(slot_ops.size(), 1u);
    EXPECT_EQ(slot_ops[0].op, SEQ_SLOT_SELECT);
    EXPECT_EQ(slot_ops[0].slot, 0);
    EXPECT_EQ(opened, 1u);
    EXPECT_EQ(wavex_ui::UINavigator::instance().activeMode(), wavex_ui::UiMode::Sequence);
    // Put the test's page back for TearDown.
    wavex_ui::UINavigator::instance().push(page);
}

TEST_F(SongPageTest, NoBackSoftkeyAndRevertOnlyWhileDraftIsDirty) {
    status.used = 1;
    status.length = 1;
    status.entries[0].repeats = 1;
    std::strcpy(status.name, "Night");
    Advance(6);
    EXPECT_EQ(page->getSoftkeys()[0].label, "Patterns");
    EXPECT_EQ(page->getSoftkeys()[4].label, "Loop On");
    char reply[64];
    ASSERT_TRUE(page->consoleCommand("FIELD 1", reply, sizeof(reply)));
    page->onInput({wavex_ui::InputType::EncoderUp});  // stage a Pattern edit
    EXPECT_EQ(page->getSoftkeys()[4].label, "Revert");
    EXPECT_EQ(page->getSoftkeys()[5].label, "Apply");
    // Revert is never on the Shift row as well.
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Revert");
    page->getSoftkeys()[4].onPress();
    EXPECT_EQ(page->getSoftkeys()[4].label, "Loop On");
}

// Stage G rows: Shift holds Rename, Move up/down and Project; NAV_A walks sections,
// NAV_B changes the focused field or pages sections.
TEST_F(SongPageTest, ShiftRowAndEncoderRoles) {
    status.used = 1;
    status.length = 8;
    std::strcpy(status.name, "Night");
    Advance(6);
    const auto shifted = page->getShiftedSoftkeys();
    EXPECT_EQ(shifted[1].label, "Rename");
    EXPECT_EQ(shifted[2].label, "Move up");
    EXPECT_EQ(shifted[3].label, "Move down");
    EXPECT_EQ(shifted[4].label, "Project");
    EXPECT_TRUE(shifted[0].label.empty());
    EXPECT_TRUE(shifted[5].label.empty());
    const auto section = [&] {
        char out[256];
        page->consoleState(out, sizeof(out), 0);
        return std::atoi(std::strstr(out, "section=") + 8);
    };
    ASSERT_EQ(section(), 1);
    page->onInput({wavex_ui::InputType::EncoderRight});
    EXPECT_EQ(section(), 2);
    page->onInput({wavex_ui::InputType::EncoderUp});  // Section field: a page of six
    EXPECT_EQ(section(), 8);
    page->onInput({wavex_ui::InputType::EncoderLeft});
    EXPECT_EQ(section(), 7);
    // A push of NAV_B moves to the Pattern field, so NAV_B now stages an edit.
    page->onInput(
        {wavex_ui::InputType::ButtonPress, static_cast<uint8_t>(wavex_ui::PanelKey::NavBPush)});
    page->onInput({wavex_ui::InputType::EncoderUp});
    EXPECT_EQ(page->getSoftkeys()[4].label, "Revert");
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(SongPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}
