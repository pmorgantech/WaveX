#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pattern_files_page.h"
#include "ui/ui_saved_file_list_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 720];
uint32_t ticks = 0, read_id = 0;
bool alive = true, respond = true;
SeqFileStatusMessage status;
std::vector<SeqFileOpMessage> mutations;
// The saved-Pattern list page is stubbed: the tests see how it was asked for and answer it.
std::function<void(const char*)> list_pick;
wavex_ui::SavedFileListConfig list_config{};
unsigned list_pushes = 0;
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
class PatternFilesPageTest : public ::testing::Test {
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
        list_pick = nullptr;
        list_pushes = 0;
        page = std::make_shared<wavex_ui::UIPatternFilesPage>();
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
    void Complete(uint8_t op) {
        status.busy = 0;
        status.completed_request_id = mutations.back().request_id;
        status.completed_op = op;
        Advance(5);
    }
    // Load opens the saved-Pattern list; choosing `name` there returns to this page.
    void Load(const char* name = "Night") {
        const unsigned before = list_pushes;
        Press(1);
        ASSERT_EQ(list_pushes, before + 1);
        list_pick(name);
        wavex_ui::UINavigator::instance().pop();
        Advance(5);
    }
    void Press(unsigned key) {
        const auto keys = page->getSoftkeys();
        ASSERT_TRUE(keys[key].enabled);
        ASSERT_TRUE(keys[key].onPress);
        keys[key].onPress();
        Advance(1);
    }
    std::shared_ptr<wavex_ui::UIPatternFilesPage> page;
};
}  // namespace
namespace wavex_ui {
std::shared_ptr<UIPage> createSavedFileListPage(const SavedFileListConfig& config,
                                                std::function<void(const char*)> selected,
                                                uint32_t&) {
    list_config = config;
    list_pick = std::move(selected);
    ++list_pushes;
    return std::make_shared<EmptyPage>();
}
}  // namespace wavex_ui
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_seq_file_op(const SeqFileOpMessage& request) {
    read_id = request.request_id;
    if (request.op != SEQ_FILE_GET) {
        mutations.push_back(request);
        status.busy = 1;
        status.active_request_id = request.request_id;
    }
    return ESP_OK;
}
bool inter_mcu_get_seq_file_status(SeqFileStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = read_id;
    return true;
}
// Save copy is the main commit (slot 5); Load and New are the actions. Shift would only repeat
// the row, so it is empty, and each prompt is Cancel 0 / Confirm 5.
TEST_F(PatternFilesPageTest, SaveCopyIsTheCommitKeyAndShiftAndPromptsFollowTheConventions) {
    Name();
    auto keys = page->getSoftkeys();
    EXPECT_TRUE(keys[0].label.empty());
    EXPECT_EQ(keys[1].label, "Load");
    EXPECT_EQ(keys[2].label, "New");
    EXPECT_TRUE(keys[3].label.empty());
    EXPECT_TRUE(keys[4].label.empty());
    EXPECT_EQ(keys[5].label, "Save copy");
    EXPECT_EQ(keys[5].role, wavex_ui::SoftkeyRole::Primary);
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    for (const auto& key: keys)
        EXPECT_NE(key.label, "Back");
    Load();  // Load asks first
    EXPECT_TRUE(mutations.empty());
    keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[5].label, "Confirm");
    for (unsigned i = 1; i < 5; ++i)
        EXPECT_TRUE(keys[i].label.empty()) << i;
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    Press(0);
    EXPECT_TRUE(mutations.empty());
    Load();
    Press(5);  // Confirm
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SEQ_FILE_LOAD);
    EXPECT_STREQ(mutations[0].name, "Night");
    Complete(SEQ_FILE_LOAD);
    Press(5);  // Save copy needs no confirmation
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, SEQ_FILE_SAVE_COPY);
}

TEST_F(PatternFilesPageTest, NewAsksFirstAndEitherEncoderPushOpensTheNameSheet) {
    Press(2);  // New
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(page->getSoftkeys()[5].label, "Confirm");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SEQ_FILE_NEW);
    Complete(SEQ_FILE_NEW);
    for (auto key: {wavex_ui::PanelKey::NavAPush, wavex_ui::PanelKey::NavBPush}) {
        wavex_ui::InputEvent push{};
        push.type = wavex_ui::InputType::ButtonPress;
        push.source_id = static_cast<uint8_t>(key);
        page->onInput(push);
        Advance(2);
        EXPECT_EQ(page->getSoftkeys()[5].label, "Confirm") << "name sheet";
        EXPECT_EQ(page->getSoftkeys()[0].label, "Cancel");
        page->getSoftkeys()[0].onPress();  // Cancel the sheet
        Advance(2);
        EXPECT_EQ(page->getSoftkeys()[5].label, "Save copy");
    }
}

// Load opens the saved-Pattern list (never a typed name); only its choice is loaded.
TEST_F(PatternFilesPageTest, LoadOpensTheSavedPatternListAndLoadsTheChosenFile) {
    Name();  // a typed name is for Save copy and is ignored by Load
    Press(1);
    EXPECT_EQ(list_pushes, 1u);
    EXPECT_STREQ(list_config.folder, "/wavex/patterns");
    EXPECT_STREQ(list_config.extension, ".wxpat");
    EXPECT_EQ(list_config.filter, BrowseFilter::Patterns);
    EXPECT_TRUE(mutations.empty());
    list_pick("Chosen");
    wavex_ui::UINavigator::instance().pop();
    Advance(5);
    EXPECT_TRUE(mutations.empty());  // the usual confirm still comes first
    EXPECT_EQ(page->getSoftkeys()[0].label, "Cancel");
    EXPECT_EQ(page->getSoftkeys()[5].label, "Confirm");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SEQ_FILE_LOAD);
    EXPECT_STREQ(mutations[0].name, "Chosen");
}
TEST_F(PatternFilesPageTest, LeavingTheListWithoutAChoiceSendsNothing) {
    Press(1);
    ASSERT_EQ(list_pushes, 1u);
    wavex_ui::UINavigator::instance().pop();  // Cancel
    Advance(30);
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(page->getSoftkeys()[5].label, "Save copy");
}
TEST_F(PatternFilesPageTest, LoadIsUnavailableWhileTheAudioEngineIsAway) {
    alive = false;
    Advance(4);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
}
