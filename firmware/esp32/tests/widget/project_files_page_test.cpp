#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/mixer_solo.h"
#include "ui/ui_navigator.h"
#include "ui/ui_project_files_page.h"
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
ProjectStatusMessage status;
std::vector<ProjectOpMessage> mutations;
// The saved-Project list page is stubbed: the tests see how it was asked for and answer it.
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
class ProjectFilesPageTest : public ::testing::Test {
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
        page = std::make_shared<wavex_ui::UIProjectFilesPage>();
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
    // Load opens the saved-Project list; choosing `name` there returns to this page.
    void Load(const char* name = "Night") {
        const unsigned before = list_pushes;
        Press(2);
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
    std::shared_ptr<wavex_ui::UIProjectFilesPage> page;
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
esp_err_t inter_mcu_send_project_op(const ProjectOpMessage& request) {
    read_id = request.request_id;
    if (request.op != PROJECT_GET) {
        mutations.push_back(request);
        status.busy = 1;
        status.active_request_id = request.request_id;
        status.active_op = request.op;
    }
    return ESP_OK;
}
bool inter_mcu_get_project_status(ProjectStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = read_id;
    return true;
}
TEST_F(ProjectFilesPageTest, LoadAndNewRequireConfirmationAndCancelSendsNothing) {
    lv_refr_now(nullptr);
    if (const char* path = std::getenv("WAVEX_PROJECT_PREVIEW")) {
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
    Name();
    Load();
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(page->getSoftkeys()[0].label, "Cancel");
    Press(0);
    EXPECT_TRUE(mutations.empty());
    Press(3);  // New
    EXPECT_TRUE(mutations.empty());
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, PROJECT_NEW);
    EXPECT_EQ(mutations[0].flags, 0);  // nothing unsaved, nothing to discard
}
TEST_F(ProjectFilesPageTest, LongJobAndReconnectPollWithoutReplayingMutation) {
    Name();
    Press(1);  // Save as...
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, PROJECT_SAVE_COPY);
    const auto id = mutations[0].request_id;
    Advance(300);
    EXPECT_EQ(mutations.size(), 1u);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    alive = false;
    Advance(3);
    alive = true;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    EXPECT_EQ(mutations.size(), 1u);
    status.busy = 0;
    status.active_request_id = 0;
    status.active_op = PROJECT_GET;
    status.completed_request_id = id;
    status.completed_op = PROJECT_SAVE_COPY;
    status.progress = 100;
    std::strcpy(status.name, "Night");
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[1].enabled);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(ProjectFilesPageTest, StaleStatusDisablesActionsAndExitDeletesItsTimer) {
    EXPECT_TRUE(page->getSoftkeys()[1].enabled);
    respond = false;
    Advance(20);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    const auto before = read_id;
    wavex_ui::UINavigator::instance().pop();
    Advance(20);
    EXPECT_EQ(read_id, before);
    // Restore a page so fixture teardown balances the navigator stack.
    wavex_ui::UINavigator::instance().push(page);
}
namespace {
// Finish the request the page sent last, as the Daisy would.
void Complete(uint8_t error, uint8_t dirty_after = 0, const char* name = nullptr) {
    ASSERT_FALSE(mutations.empty());
    const auto& request = mutations.back();
    status.busy = 0;
    status.active_request_id = 0;
    status.active_op = PROJECT_GET;
    status.completed_request_id = request.request_id;
    status.completed_op = request.op;
    status.error = error;
    status.dirty = dirty_after;
    status.progress = error == PROJECT_OK ? 100 : 0;
    if (name)
        std::strcpy(status.name, name);
}
}  // namespace
// Stage 7c: Load and New ask Save / Discard / Cancel when the Daisy reports unsaved work.
TEST_F(ProjectFilesPageTest, CleanProjectsLoadAndNewWithoutTheUnsavedQuestion) {
    status.dirty = 0;
    Advance(4);
    Name();
    Load();
    EXPECT_EQ(page->getSoftkeys()[5].label, "Confirm");  // the ordinary confirm, no Discard
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, PROJECT_LOAD);
    EXPECT_EQ(mutations[0].flags, 0);
}
TEST_F(ProjectFilesPageTest, UnsavedChangesAskSaveDiscardOrCancelBeforeLoadOrNew) {
    std::strcpy(status.name, "Night");
    status.dirty = PROJECT_DIRTY_SOUNDS;
    Advance(4);
    Name();
    Load();
    EXPECT_TRUE(mutations.empty());
    auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[1].label, "Discard");
    EXPECT_EQ(keys[5].label, "Save");
    // Cancel changes nothing and sends nothing.
    Press(0);
    EXPECT_TRUE(mutations.empty());
    EXPECT_TRUE(page->getSoftkeys()[0].label.empty());  // no Back softkey (decision 18)
    // Discard sends the Load with the flag the Daisy insists on.
    Load();
    Press(1);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, PROJECT_LOAD);
    EXPECT_EQ(mutations[0].flags, PROJECT_DISCARD_CHANGES);
    EXPECT_STREQ(mutations[0].name, "Night");
    Complete(PROJECT_OK);
    Advance(5);
    // New asks the same question.
    status.dirty = PROJECT_DIRTY_SEQUENCE;
    Advance(4);
    Press(3);
    EXPECT_EQ(mutations.size(), 1u);
    EXPECT_EQ(page->getSoftkeys()[5].label, "Save");
    Press(1);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, PROJECT_NEW);
    EXPECT_EQ(mutations[1].flags, PROJECT_DISCARD_CHANGES);
}
TEST_F(ProjectFilesPageTest, SaveBeforeLoadSavesInPlaceThenLoadsOnlyIfTheSaveSucceeded) {
    std::strcpy(status.name, "Night");
    status.dirty = PROJECT_DIRTY_SOUNDS | PROJECT_DIRTY_SEQUENCE;
    Advance(4);
    std::strcpy(status.name, "Night");
    Load("Other");
    Press(5);  // Save
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, PROJECT_SAVE);
    EXPECT_STREQ(mutations[0].name, "Night");  // the current Project, not the typed name
    EXPECT_EQ(mutations[0].flags, 0);
    // The Load follows once the Save is done.
    Complete(PROJECT_OK, 0);
    Advance(5);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, PROJECT_LOAD);
    EXPECT_STREQ(mutations[1].name, "Other");
    EXPECT_EQ(mutations[1].flags, 0);  // saved, so nothing is discarded
    Complete(PROJECT_OK);
    Advance(5);
    // A Save that fails never loads.
    status.dirty = PROJECT_DIRTY_SOUNDS;
    Advance(4);
    Load();
    Press(5);
    ASSERT_EQ(mutations.size(), 3u);
    EXPECT_EQ(mutations[2].op, PROJECT_SAVE);
    Complete(PROJECT_NO_SPACE, PROJECT_DIRTY_SOUNDS);
    Advance(8);
    EXPECT_EQ(mutations.size(), 3u);
    EXPECT_NE(std::string(page->getSoftkeys()[0].label), "Discard");
    char state[256]{};
    EXPECT_GT(page->consoleState(state, sizeof(state), 0), 0u);
}
TEST_F(ProjectFilesPageTest, AProjectNeverSavedAsksForANameBeforeItIsReplaced) {
    status.name[0] = 0;
    status.dirty = PROJECT_DIRTY_SEQUENCE;
    Advance(4);
    Name();
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);  // no Save without a name
    Load();
    Press(5);  // Save -> Save as
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(page->getSoftkeys()[5].label, "Confirm");  // the name sheet
    char reply[64];
    ASSERT_TRUE(page->consoleCommand("NAME Fresh", reply, sizeof(reply)));
    Press(5);
    Advance(2);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, PROJECT_SAVE_COPY);
    EXPECT_STREQ(mutations[0].name, "Fresh");
    Complete(PROJECT_OK, 0, "Fresh");
    Advance(5);
    ASSERT_EQ(mutations.size(), 2u);
    EXPECT_EQ(mutations[1].op, PROJECT_LOAD);
    EXPECT_STREQ(mutations[1].name, "Night");
    EXPECT_EQ(mutations[1].flags, 0);
}
TEST_F(ProjectFilesPageTest, CancellingTheNameLeavesTheQuestionOpenAndADaisyRefusalAsksAgain) {
    status.dirty = PROJECT_DIRTY_SOUNDS;
    Advance(4);
    Name();
    Load();
    Press(5);  // never saved: name sheet
    ASSERT_EQ(page->getSoftkeys()[0].label, "Cancel");
    Press(0);  // cancel the sheet
    Advance(2);
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(page->getSoftkeys()[1].label, "Discard");  // still asking
    Press(0);                                            // Cancel the question
    EXPECT_TRUE(page->getSoftkeys()[0].label.empty());   // no Back softkey (decision 18)
    // A Load that reaches a Daisy now holding unsaved work is refused and asks again.
    status.dirty = 0;
    Advance(4);
    Load();
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    Complete(PROJECT_UNSAVED, PROJECT_DIRTY_SEQUENCE);
    Advance(5);
    EXPECT_EQ(page->getSoftkeys()[1].label, "Discard");
    Press(0);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(ProjectFilesPageTest, SoundsErrorsAreSaidInPlainWords) {
    Name();
    const struct {
        uint8_t error;
        const char* words;
    } cases[] = {{PROJECT_SOUNDS_MISSING, "sounds.wxb"},
                 {PROJECT_SOUNDS_REFUSED, "older_WaveX_version"},
                 {PROJECT_PARTIAL, "could_not_be_restored"}};
    for (const auto& item: cases) {
        Load();
        Press(5);
        Complete(item.error);
        Advance(5);
        char shown[512]{};
        page->consoleState(shown, sizeof(shown), 0);
        EXPECT_NE(std::strstr(shown, item.words), nullptr) << shown;
        status.busy = 0;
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
TEST_F(ProjectFilesPageTest, NameSheetOpensOnFieldTapAndClosesOnCancel) {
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
    EXPECT_TRUE(page->getSoftkeys()[0].label.empty());  // no Back softkey (decision 18)
}
TEST(MixerSoloReset, ProjectLoadRevisionClearsTheSelectionOnce) {
    wavex_ui::MixerSolo model;
    model.Select(15);
    model.SyncProjectLoad(0);  // unchanged revision keeps the solo
    EXPECT_EQ(model.Mask(), 0x8000);
    model.SyncProjectLoad(1);
    EXPECT_EQ(model.Mask(), 0);
    EXPECT_FALSE(model.Active());
    model.Select(3);
    model.SyncProjectLoad(1);  // already seen: a later selection survives
    EXPECT_EQ(model.Mask(), 8);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(ProjectFilesPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// Save is the main commit (slot 5); Shift would only repeat the row, so it is empty. Cancel is
// slot 0 and Confirm slot 5 in every prompt, and a push on either encoder opens the name.
TEST_F(ProjectFilesPageTest, SaveIsTheCommitKeyAndShiftAndPromptsFollowTheConventions) {
    std::strcpy(status.name, "Night");
    Advance(4);
    auto keys = page->getSoftkeys();
    EXPECT_TRUE(keys[0].label.empty());
    EXPECT_EQ(keys[1].label, "Save as...");
    EXPECT_EQ(keys[2].label, "Load");
    EXPECT_EQ(keys[3].label, "New");
    EXPECT_TRUE(keys[4].label.empty());
    EXPECT_EQ(keys[5].label, "Save");
    EXPECT_EQ(keys[5].role, wavex_ui::SoftkeyRole::Primary);
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    Name();
    Load();  // Load: Cancel 0, Confirm 5, nothing between
    keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[5].label, "Confirm");
    for (unsigned i = 1; i < 5; ++i)
        EXPECT_TRUE(keys[i].label.empty()) << i;
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    Press(0);
}

TEST_F(ProjectFilesPageTest, EitherEncoderPushOpensTheNameSheet) {
    for (auto key: {wavex_ui::PanelKey::NavAPush, wavex_ui::PanelKey::NavBPush}) {
        EXPECT_NE(page->getSoftkeys()[5].label, "Confirm");
        wavex_ui::InputEvent push{};
        push.type = wavex_ui::InputType::ButtonPress;
        push.source_id = static_cast<uint8_t>(key);
        page->onInput(push);
        Advance(2);
        EXPECT_EQ(page->getSoftkeys()[5].label, "Confirm") << "name sheet";
        EXPECT_EQ(page->getSoftkeys()[0].label, "Cancel");
        page->getSoftkeys()[0].onPress();  // Cancel the sheet
        Advance(2);
    }
}

// Load opens the saved-Project list (never a typed name); the list is the Projects folder and
// only its choice, not the typed field, is what gets loaded.
TEST_F(ProjectFilesPageTest, LoadOpensTheSavedProjectListAndLoadsTheChosenFile) {
    status.dirty = 0;
    Advance(4);
    Name();  // a typed name is for Save as and is ignored by Load
    Press(2);
    EXPECT_EQ(list_pushes, 1u);
    EXPECT_STREQ(list_config.folder, "/wavex/projects");
    EXPECT_STREQ(list_config.extension, ".wxp");
    EXPECT_EQ(list_config.filter, BrowseFilter::Projects);
    EXPECT_TRUE(mutations.empty());  // choosing is not loading
    list_pick("Chosen");
    wavex_ui::UINavigator::instance().pop();
    Advance(5);
    EXPECT_TRUE(mutations.empty());  // the usual confirm still comes first
    auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[5].label, "Confirm");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, PROJECT_LOAD);
    EXPECT_STREQ(mutations[0].name, "Chosen");
}
TEST_F(ProjectFilesPageTest, LeavingTheListWithoutAChoiceSendsNothing) {
    Press(2);
    ASSERT_EQ(list_pushes, 1u);
    wavex_ui::UINavigator::instance().pop();  // Cancel
    Advance(30);
    EXPECT_TRUE(mutations.empty());
    EXPECT_TRUE(page->getSoftkeys()[0].label.empty());  // no question left open
    EXPECT_EQ(page->getSoftkeys()[2].label, "Load");
}
TEST_F(ProjectFilesPageTest, ALoadChosenFromTheListStillAsksAboutUnsavedChanges) {
    status.dirty = PROJECT_DIRTY_SEQUENCE;
    Advance(4);
    Load("Chosen");
    EXPECT_TRUE(mutations.empty());
    auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[1].label, "Discard");
    EXPECT_EQ(keys[5].label, "Save");
    Press(1);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, PROJECT_LOAD);
    EXPECT_EQ(mutations[0].flags, PROJECT_DISCARD_CHANGES);
    EXPECT_STREQ(mutations[0].name, "Chosen");
}
TEST_F(ProjectFilesPageTest, LoadIsUnavailableWhileTheAudioEngineIsAway) {
    alive = false;
    Advance(4);
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
}
