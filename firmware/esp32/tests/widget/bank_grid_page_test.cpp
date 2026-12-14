#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/ui_bank_browser_page.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_presets_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
std::function<void(const char*)> bank_browser_selection;
unsigned presets_opened = 0;
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];  // the panel's full landscape height
uint32_t ticks = 0;
bool alive = true;
// The open Bank: Preset names, empty string = empty slot; type and Voice refs.
std::string bank[128];
uint8_t bank_type[128];
uint8_t bank_refs[128];
BankOpMessage query;
BankStatusMessage status;
std::vector<BankOpMessage> mutations;
std::vector<BankImportMessage> imports;
std::vector<BankExportMessage> exports;
BankImportResultMessage result;
bool result_ready = false;
TrackBindingMessage bindings[16];
// Clear all sounds (Stage 8a): the Project status, the Pool counts and the ops sent.
ProjectStatusMessage project_status;
std::vector<ProjectOpMessage> project_ops;
uint8_t voice_count = 0, preset_count = 0;
uint32_t pool_request = 0, preset_request = 0;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(d);
}
void Preview(const char* variable) {
    lv_refr_now(nullptr);
    if (const char* path = std::getenv(variable)) {
        FILE* out = std::fopen(path, "wb");
        ASSERT_NE(out, nullptr);
        std::fprintf(out, "P6\n1280 800\n255\n");
        for (uint16_t p: pixels) {
            unsigned char rgb[] = {static_cast<unsigned char>(((p >> 11) & 31) * 255 / 31),
                                   static_cast<unsigned char>(((p >> 5) & 63) * 255 / 63),
                                   static_cast<unsigned char>((p & 31) * 255 / 31)};
            std::fwrite(rgb, 1, 3, out);
        }
        std::fclose(out);
    }
}
class Root : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
// Completes the mutation the Daisy is working on, as its next status shows.
void Complete(uint8_t error = BANK_OK) {
    status.busy = 0;
    status.completed_request_id = status.active_request_id;
    status.completed_op = status.active_op;
    status.active_request_id = 0;
    status.active_op = BANK_GET;
    status.error = error;
}
class BankGridPageTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* d = lv_display_create(1280, 800);
            lv_display_set_buffers(
                d, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(d, Flush);
            wavex_ui::UINavigator::instance().push(std::make_shared<Root>());
            initialized = true;
        }
        alive = true;
        for (auto& name: bank)
            name.clear();
        std::memset(bank_type, 0, sizeof(bank_type));
        std::memset(bank_refs, 0, sizeof(bank_refs));
        bank[0] = "Kick 909";
        bank_type[0] = PRESET_TYPE_DRUM;
        bank_refs[0] = 1;
        bank[1] = "Snare tight";
        bank_type[1] = PRESET_TYPE_DRUM;
        bank_refs[1] = 2;
        bank[2] = "Hat closed";
        bank_type[2] = PRESET_TYPE_DRUM;
        bank_refs[2] = 1;
        bank[4] = "Rhodes";
        bank_refs[4] = 3;
        bank[17] = "Strings";
        bank_refs[17] = 2;
        status = {};
        status.loaded = 1;
        status.revision = 7;
        status.presets = 5;
        status.voices = 7;
        std::strcpy(status.name, "Gig set");
        mutations.clear();
        imports.clear();
        exports.clear();
        result = {};
        result_ready = false;
        for (uint8_t t = 0; t < 16; ++t) {
            bindings[t] = TrackBindingMessage(t, TRACK_BINDING_EMPTY);
        }
        // Track 2 plays Preset slot 5, Track 7 slot 1: Replace names them.
        bindings[1] = TrackBindingMessage(1, TRACK_BINDING_PATCH);
        std::strcpy(bindings[1].name, "Grand piano");
        bindings[1].preset_slot = 4;
        bindings[1].preset_id = 41;
        bindings[1].preset_revision = 2;
        bindings[6] = TrackBindingMessage(6, TRACK_BINDING_PATCH);
        std::strcpy(bindings[6].name, "Old kick");
        bindings[6].preset_slot = 0;
        bindings[6].preset_id = 40;
        bindings[6].preset_revision = 1;
        bindings[9] = TrackBindingMessage(9, TRACK_BINDING_PATCH);
        std::strcpy(bindings[9].name, "Orphan pad");
        bindings[9].preset_slot = 60;  // a slot the Bank has no Preset for
        bindings[9].preset_id = 42;
        bindings[9].preset_revision = 1;
        project_status = {};
        project_ops.clear();
        voice_count = 12;
        preset_count = 9;
        pool_request = preset_request = 0;
        wavex_ui::clearCurrentPreset();
        wavex_ui::clearCurrentVoice();
        wavex_ui::presets_opened = 0;
        page = std::make_shared<wavex_ui::UIBankGridPage>();
        wavex_ui::UINavigator::instance().push(page);
        Advance(30);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    void Press(unsigned i, bool shifted = false) {
        auto keys = shifted ? page->getShiftedSoftkeys() : page->getSoftkeys();
        ASSERT_TRUE(keys[i].enabled) << keys[i].label << ": " << keys[i].why;
        ASSERT_TRUE(keys[i].onPress);
        keys[i].onPress();
        Advance(1);
    }
    void Select(unsigned slot) {
        char reply[16];
        char command[16];
        std::snprintf(command, sizeof(command), "SELECT %u", slot);
        ASSERT_TRUE(page->consoleCommand(command, reply, sizeof(reply)));
    }
    std::string State() {
        char out[512];
        const size_t n = page->consoleState(out, sizeof(out), 0);
        return std::string(out, n);
    }
    std::shared_ptr<wavex_ui::UIBankGridPage> page;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_bank_op(const BankOpMessage& request) {
    query = request;
    if (request.op != BANK_GET) {
        mutations.push_back(request);
        status.busy = 1;
        status.active_request_id = request.request_id;
        status.active_op = request.op;
    }
    status.slot = request.slot;
    return ESP_OK;
}
bool inter_mcu_get_bank_status(BankStatusMessage* out) {
    *out = status;
    out->request_id = query.request_id;
    out->slot = query.slot;
    out->occupied = !bank[query.slot].empty();
    std::snprintf(out->preset, sizeof(out->preset), "%s", bank[query.slot].c_str());
    out->preset_type = bank_type[query.slot];
    out->preset_refs = bank_refs[query.slot];
    return true;
}
esp_err_t inter_mcu_send_project_op(const ProjectOpMessage& request) {
    project_ops.push_back(request);
    if (request.op == PROJECT_GET)
        project_status.request_id = request.request_id;
    return ESP_OK;
}
bool inter_mcu_get_project_status(ProjectStatusMessage* out) {
    *out = project_status;
    return project_status.request_id != 0;
}
esp_err_t inter_mcu_request_pool_page(const PoolPageReqMessage& request) {
    pool_request = request.request_id;
    return ESP_OK;
}
bool inter_mcu_get_pool_page(PoolPageMessage* out) {
    *out = PoolPageMessage{};
    out->request_id = pool_request;
    out->count = voice_count;
    return pool_request != 0;
}
esp_err_t inter_mcu_request_preset_page(const PresetPageReqMessage& request) {
    preset_request = request.request_id;
    return ESP_OK;
}
bool inter_mcu_get_preset_page(PresetPageMessage* out) {
    *out = PresetPageMessage{};
    out->request_id = preset_request;
    out->count = preset_count;
    return preset_request != 0;
}
esp_err_t inter_mcu_send_bank_import(const BankImportMessage& request) {
    imports.push_back(request);
    query.request_id = request.request_id;
    status.busy = 1;
    status.active_request_id = request.request_id;
    status.active_op = request.op;
    return ESP_OK;
}
esp_err_t inter_mcu_send_bank_export(const BankExportMessage& request) {
    exports.push_back(request);
    query.request_id = request.request_id;
    status.busy = 1;
    status.active_request_id = request.request_id;
    status.active_op = BANK_EXPORT;
    return ESP_OK;
}
bool inter_mcu_get_bank_import_result(BankImportResultMessage* out) {
    if (!result_ready)
        return false;
    *out = result;
    return true;
}
void inter_mcu_get_sample_mem_status(SampleMemStatusMessage* out) {
    *out = SampleMemStatusMessage();
    out->large_total_bytes = 52u * 1048576u;
    out->large_free_bytes = 30u * 1048576u;
}
esp_err_t inter_mcu_request_sample_mem_status() {
    return ESP_OK;
}
esp_err_t inter_mcu_request_track_binding(uint8_t) {
    return ESP_OK;
}
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    if (track >= 16)
        return false;
    *out = bindings[track];
    return true;
}
namespace wavex_ui {
std::shared_ptr<UIPage> createBankBrowserPage(std::function<void(const char*)> selected,
                                              uint32_t&) {
    bank_browser_selection = std::move(selected);
    return std::make_shared<Root>();
}
std::shared_ptr<UIPage> createPresetsPage(bool) {
    ++presets_opened;
    return std::make_shared<Root>();
}
}  // namespace wavex_ui

TEST_F(BankGridPageTest, ReadsTheVisiblePageAndAddsTheSelectionWithoutConfirmation) {
    EXPECT_NE(State().find("bankready=1"), std::string::npos);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);  // nothing selected
    Select(1);
    Select(5);
    EXPECT_NE(State().find("bankselected=2"), std::string::npos);
    EXPECT_NE(State().find("bankpresets=5"), std::string::npos);
    EXPECT_NE(State().find("bankvoices=7"), std::string::npos);
    Preview("WAVEX_BANK_GRID_PREVIEW");
    Press(5);  // Add selected
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].op, BANK_IMPORT_ADD);
    EXPECT_EQ(imports[0].flags, 0);
    EXPECT_EQ(imports[0].revision, 7u);
    EXPECT_EQ(imports[0].selection[0], (1u << 0) | (1u << 4));
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);  // pending
    Complete();
    result.request_id = imports[0].request_id;
    result.op = BANK_IMPORT_ADD;
    result.destination[0] = 9;  // moved: Preset slot 1 was taken
    result.destination[4] = 4;
    result.moved = 1;
    result.voices = 4;
    result_ready = true;
    Advance(5);
    EXPECT_NE(State().find("bankpending=0"), std::string::npos);
    EXPECT_NE(State().find("bankselected=0"), std::string::npos);
    // The message reports the Presets, their Voices and which Presets moved.
    EXPECT_NE(State().find("2_Presets_added,_4_Voices_copied._Moved_(Bank_>_Pre"),
              std::string::npos)
        << State();
    Preview("WAVEX_BANK_GRID_RESULT_PREVIEW");
    // A repeated tick never replays the import.
    Advance(20);
    EXPECT_EQ(imports.size(), 1u);
}
TEST_F(BankGridPageTest, ReplacePreviewsTheTracksItSwitchesAndNeedsConfirm) {
    Select(5);  // Rhodes, Bank Preset 5: Track 2 plays Preset slot 5
    Press(3);   // Replace...
    EXPECT_TRUE(imports.empty());
    EXPECT_NE(State().find("bankconfirm=1"), std::string::npos);
    EXPECT_EQ(page->getSoftkeys()[5].label, "Replace");
    // Only the Track on a selected Preset slot is named, with what replaces it.
    const std::string will = State();
    EXPECT_NE(will.find("T2__Grand_piano_>_Rhodes"), std::string::npos) << will;
    EXPECT_EQ(will.find("Old_kick"), std::string::npos) << will;
    EXPECT_EQ(will.find("Orphan"), std::string::npos) << will;
    Preview("WAVEX_BANK_GRID_CONFIRM_PREVIEW");
    Press(0);  // Cancel
    EXPECT_TRUE(imports.empty());
    EXPECT_NE(State().find("bankconfirm=0"), std::string::npos);
    Press(3);
    Press(5);  // Replace
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].op, BANK_IMPORT_REPLACE);
    EXPECT_EQ(imports[0].flags, BANK_CONFIRM_REPLACE);
    EXPECT_EQ(imports[0].selection[0], 1u << 4);
}
TEST_F(BankGridPageTest, ReplaceAllSendsAnEmptySelectionAfterItsPreview) {
    Select(2);  // ignored by Replace all
    Press(1, true);
    EXPECT_NE(State().find("bankconfirm=2"), std::string::npos);
    // Every Track on a Preset is named; one whose slot the Bank lacks gets "(none)".
    Advance(10);  // the Preset slots the Tracks play are read
    const std::string will = State();
    EXPECT_NE(will.find("T7__Old_kick_>_Kick_909"), std::string::npos) << will;
    EXPECT_NE(will.find("T10__Orphan_pad_>_(none)"), std::string::npos) << will;
    EXPECT_EQ(page->getSoftkeys()[5].label, "Replace all");
    Press(5);
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].op, BANK_IMPORT_ALL);
    EXPECT_EQ(imports[0].flags, BANK_CONFIRM_REPLACE);
    for (unsigned i = 0; i < 4; ++i)
        EXPECT_EQ(imports[0].selection[i], 0u);
}
TEST_F(BankGridPageTest, SaveAsBankNamesTheNewBankThroughTheSheetAndReportsWhatItLeftOut) {
    Press(4);  // Save as Bank...
    EXPECT_TRUE(exports.empty());
    char reply[16];
    ASSERT_TRUE(page->consoleCommand("NAME Road set", reply, sizeof(reply)));
    Press(5);  // sheet Confirm
    ASSERT_EQ(exports.size(), 1u);
    EXPECT_STREQ(exports[0].name, "Road set");
    for (unsigned i = 0; i < 4; ++i)
        EXPECT_EQ(exports[0].selection[i], 0u);
    // The new Bank opens; the message counts Presets and Voices and the Voices left out.
    Complete();
    status.presets = 5;
    status.voices = 7;
    status.omitted = 2;
    Advance(5);
    const std::string state = State();
    EXPECT_NE(state.find("bankmsg=Saved_5_Presets_and_7_Voices_as_a_new_Bank,_now_open._2_"),
              std::string::npos)
        << state;
}
TEST_F(BankGridPageTest, SaveCopyAsksForAnameThenOffersWavsAndSendsASaveCopy) {
    auto keys = page->getShiftedSoftkeys();
    EXPECT_EQ(keys[4].label, "Save copy...");
    Press(4, true);
    char reply[16];
    ASSERT_TRUE(page->consoleCommand("NAME Road copy", reply, sizeof(reply)));
    Press(5);  // sheet Confirm
    EXPECT_TRUE(mutations.empty());
    EXPECT_NE(State().find("bankconfirm=3"), std::string::npos) << State();
    EXPECT_EQ(page->getSoftkeys()[3].label, "Include WAVs");
    Press(3);
    EXPECT_EQ(page->getSoftkeys()[3].label, "Exclude WAVs");
    Press(5);  // Save copy
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, BANK_SAVE_COPY);
    EXPECT_EQ(mutations[0].flags, BANK_WITH_SAMPLES);
    EXPECT_STREQ(mutations[0].name, "Road copy");
    EXPECT_EQ(mutations[0].revision, 7u);
}
TEST_F(BankGridPageTest, TheGridShowsEachPresetsNameAndType) {
    EXPECT_NE(State().find("bankfocusname=Kick_909"), std::string::npos) << State();
    EXPECT_NE(State().find("bankfocustype=DRUM"), std::string::npos);
    page->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderRight, 0});
    page->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderRight, 0});
    page->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderRight, 0});
    page->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderRight, 0});
    Advance(10);
    EXPECT_NE(State().find("bankfocusname=Rhodes"), std::string::npos) << State();
    EXPECT_NE(State().find("bankfocustype=KEYS"), std::string::npos);
}
TEST_F(BankGridPageTest, SizeReportsNameWhichPoolRanOut) {
    Select(5);
    Press(5);
    ASSERT_EQ(imports.size(), 1u);
    Complete(BANK_POOL_FULL);
    result.request_id = imports[0].request_id;
    result.op = BANK_IMPORT_ADD;
    result.error = BANK_POOL_FULL;
    result.voices_needed = 3;
    result.voices_free = 1;
    result_ready = true;
    Advance(5);
    EXPECT_NE(State().find("bankmsg=Needs_3_Voice_slots;_1_free._Nothing_changed."),
              std::string::npos)
        << State();
    Select(1);
    Press(5);
    ASSERT_EQ(imports.size(), 2u);
    Complete(BANK_PRESET_FULL);
    result.request_id = imports[1].request_id;
    result.error = BANK_PRESET_FULL;
    result.presets_needed = 2;
    result.presets_free = 0;
    Advance(5);
    EXPECT_NE(State().find("bankmsg=Needs_2_Preset_slots;_0_free._Nothing_changed."),
              std::string::npos)
        << State();
}
TEST_F(BankGridPageTest, ABankChangeClearsTheSelectionAndEmptySlotsCannotBeSelected) {
    Select(1);
    char reply[16];
    EXPECT_FALSE(page->consoleCommand("SELECT 4", reply, sizeof(reply)));  // empty slot
    status.revision = 8;
    std::strcpy(status.name, "Other set");
    Advance(10);
    EXPECT_NE(State().find("bankselected=0"), std::string::npos);
    EXPECT_NE(State().find("bankname=Other"), std::string::npos) << State();
}
TEST_F(BankGridPageTest, ImportModeSendsASingleAddToTheChosenPresetSlotWithNoReplaceOrExportKeys) {
    auto import_page = std::make_shared<wavex_ui::UIBankGridPage>(true, 4);
    wavex_ui::UINavigator::instance().push(import_page);
    Advance(20);

    EXPECT_EQ(import_page->getSoftkeys()[5].label, "Import to slot 5");
    EXPECT_FALSE(import_page->getSoftkeys()[5].enabled);  // nothing selected yet
    for (unsigned i = 1; i < 5; ++i)  // no New..., Select page, Replace... or Save as Bank...
        EXPECT_TRUE(import_page->getSoftkeys()[i].label.empty()) << i;
    EXPECT_EQ(import_page->getSoftkeys()[0].label, "Open...");
    // The Shift row holds nothing: one target slot, no rare actions.
    for (const auto& key: import_page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());

    char reply[16];
    ASSERT_TRUE(import_page->consoleCommand("SELECT 1", reply, sizeof(reply)));  // Kick 909
    ASSERT_TRUE(import_page->consoleCommand("SELECT 5", reply, sizeof(reply)));  // Rhodes
    // Selecting a second slot replaces the first: still exactly one selected.
    char out[512];
    size_t n = import_page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::string(out, n).find("bankselected=1"), std::string::npos) << std::string(out, n);

    auto keys = import_page->getSoftkeys();
    ASSERT_TRUE(keys[5].enabled) << keys[5].why;
    keys[5].onPress();
    Advance(1);
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].op, BANK_IMPORT_ADD);
    EXPECT_EQ(imports[0].flags, 0);
    EXPECT_EQ(imports[0].destination, 4u);
    EXPECT_EQ(imports[0].selection[0], 1u << 4);  // Rhodes (Bank slot 5) is the survivor

    // Success: the result names the Bank Preset that landed in the Preset slot.
    Complete();
    result.request_id = imports[0].request_id;
    result.op = BANK_IMPORT_ADD;
    result.destination[4] = 4;
    result_ready = true;
    Advance(5);
    n = import_page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::string(out, n).find("bankpending=0"), std::string::npos);
    EXPECT_NE(std::string(out, n).find("bankselected=0"), std::string::npos);

    wavex_ui::UINavigator::instance().pop();
}

TEST_F(BankGridPageTest, ImportModeSurfacesAStalePresetSlotWithoutReadingAResult) {
    auto import_page = std::make_shared<wavex_ui::UIBankGridPage>(true, 4);
    wavex_ui::UINavigator::instance().push(import_page);
    Advance(20);

    char reply[16];
    ASSERT_TRUE(import_page->consoleCommand("SELECT 1", reply, sizeof(reply)));
    auto keys = import_page->getSoftkeys();
    ASSERT_TRUE(keys[5].enabled) << keys[5].why;
    keys[5].onPress();
    Advance(1);
    ASSERT_EQ(imports.size(), 1u);

    // The chosen Preset slot filled while the import was in flight.
    Complete(BANK_STALE);
    Advance(5);
    char out[512];
    const size_t n = import_page->consoleState(out, sizeof(out), 0);
    const std::string state(out, n);
    EXPECT_NE(state.find("bankerror=13"), std::string::npos) << state;  // BANK_STALE
    EXPECT_NE(state.find("bankpending=0"), std::string::npos);
    EXPECT_FALSE(result_ready);  // never reached describeResult()

    wavex_ui::UINavigator::instance().pop();
}

TEST_F(BankGridPageTest, EncoderCrossesPages) {
    for (int i = 0; i < 17; ++i)
        page->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderRight, 0});
    Advance(10);
    EXPECT_NE(State().find("bankpage=2"), std::string::npos);
    EXPECT_NE(State().find("bankfocus=18"), std::string::npos);
    page->onInput(wavex_ui::InputEvent{wavex_ui::InputType::ButtonPress,
                                       static_cast<uint8_t>(wavex_ui::PanelKey::NavAPush)});
    EXPECT_NE(State().find("bankselected=1"), std::string::npos);
}

// NAV_B moves a whole 16-slot page to the same cell; there is no page softkey, and the strip
// under the cards is the touch route. Either push selects the focused Preset.
TEST_F(BankGridPageTest, NavBMovesAPageNoSoftkeyPagesAndEitherPushSelects) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_EQ(key.label.find("Page"), std::string::npos) << key.label;
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_EQ(key.label.find("Page"), std::string::npos) << key.label;
    const auto turn = [this](wavex_ui::InputType type, int16_t delta) {
        wavex_ui::InputEvent event{};
        event.type = type;
        event.delta = delta;
        page->onInput(event);
        Advance(3);
    };
    turn(wavex_ui::InputType::EncoderUp, 1);
    EXPECT_NE(State().find("bankfocus=17"), std::string::npos) << State();
    EXPECT_NE(State().find("bankpage=2"), std::string::npos);
    turn(wavex_ui::InputType::EncoderDown, 1);
    EXPECT_NE(State().find("bankfocus=1"), std::string::npos);
    turn(wavex_ui::InputType::EncoderDown, 1);  // wraps to the last page
    EXPECT_NE(State().find("bankfocus=113"), std::string::npos) << State();
    EXPECT_NE(State().find("bankpage=8"), std::string::npos);
    turn(wavex_ui::InputType::EncoderRight, 1);
    EXPECT_NE(State().find("bankfocus=114"), std::string::npos);
    turn(wavex_ui::InputType::EncoderLeft, 2);
    EXPECT_NE(State().find("bankfocus=112"), std::string::npos);
    EXPECT_NE(State().find("bankpage=7"), std::string::npos);
    // Either push toggles the focused Preset (slot 1 is occupied in the fixture).
    turn(wavex_ui::InputType::EncoderUp, 1);     // slot 128
    turn(wavex_ui::InputType::EncoderRight, 1);  // wraps to slot 1
    ASSERT_NE(State().find("bankfocus=1 "), std::string::npos) << State();
    for (auto key: {wavex_ui::PanelKey::NavAPush, wavex_ui::PanelKey::NavBPush}) {
        wavex_ui::InputEvent push{};
        push.type = wavex_ui::InputType::ButtonPress;
        push.source_id = static_cast<uint8_t>(key);
        page->onInput(push);
        Advance(1);
        EXPECT_NE(State().find("bankselected=1"), std::string::npos) << State();
        page->onInput(push);  // a second push of the same selection clears it
        Advance(1);
        EXPECT_NE(State().find("bankselected=0"), std::string::npos) << State();
    }
}

// Touch reaches every page through the strip under the cards, on the same cell.
TEST_F(BankGridPageTest, ThePageStripIsTheTouchRouteToTheOtherPages) {
    lv_obj_t* matrix = nullptr;
    const uint32_t children = lv_obj_get_child_count(page->root());
    for (uint32_t i = 0; i < children && !matrix; ++i) {
        lv_obj_t* well = lv_obj_get_child(page->root(), static_cast<int32_t>(i));
        if (lv_obj_get_child_count(well) == 1 &&
            lv_obj_check_type(lv_obj_get_child(well, 0), &lv_buttonmatrix_class) &&
            lv_buttonmatrix_get_button_text(lv_obj_get_child(well, 0), 7) &&
            std::strcmp(lv_buttonmatrix_get_button_text(lv_obj_get_child(well, 0), 7), "8") == 0)
            matrix = lv_obj_get_child(well, 0);
    }
    ASSERT_NE(matrix, nullptr) << "page strip not found";
    lv_buttonmatrix_set_selected_button(matrix, 2);
    lv_obj_send_event(matrix, LV_EVENT_VALUE_CHANGED, nullptr);
    Advance(3);
    EXPECT_NE(State().find("bankpage=3"), std::string::npos) << State();
    EXPECT_NE(State().find("bankfocus=33"), std::string::npos) << State();
}

// Browse keeps the common actions on the normal row; Shift holds the rare or destructive ones,
// and no confirmation or import prompt has a Shift row at all.
TEST_F(BankGridPageTest, BrowseRowsAndShiftRowsFollowTheConventions) {
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Open...");
    EXPECT_EQ(keys[1].label, "New...");
    EXPECT_EQ(keys[2].label, "Select page");
    EXPECT_EQ(keys[3].label, "Replace...");
    EXPECT_EQ(keys[4].label, "Save as Bank...");
    EXPECT_EQ(keys[5].label, "Add selected");
    EXPECT_EQ(keys[5].role, wavex_ui::SoftkeyRole::Primary);
    const auto shifted = page->getShiftedSoftkeys();
    EXPECT_EQ(shifted[0].label, "All Voices");
    EXPECT_EQ(shifted[1].label, "Replace all...");
    EXPECT_EQ(shifted[2].label, "Clear all...");
    EXPECT_EQ(shifted[3].label, "Clear selection");
    EXPECT_EQ(shifted[4].label, "Save copy...");
    EXPECT_TRUE(shifted[5].label.empty());
    Select(2);
    Press(3);  // Replace... prompt: Cancel 0, Replace 5, Shift row empty
    EXPECT_EQ(page->getSoftkeys()[0].label, "Cancel");
    EXPECT_EQ(page->getSoftkeys()[5].label, "Replace");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
}

// Bank 4.0: Voices no selected Preset names stay in the Bank unless asked for, and the
// result says how many were left behind.
TEST_F(BankGridPageTest, VoicesAllToggleAddsTheFlagAndLetsAnAddWithoutPresetsBringVoices) {
    EXPECT_EQ(page->getShiftedSoftkeys()[0].label, "All Voices");
    EXPECT_NE(State().find("bankallvoices=0"), std::string::npos);
    Select(1);
    Press(5);
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].flags, 0);  // Presets and the Voices they name only
    Complete();
    Advance(5);
    Press(0, true);  // Shift > Voices
    EXPECT_NE(State().find("bankallvoices=1"), std::string::npos);
    Advance(5);
    EXPECT_EQ(page->getShiftedSoftkeys()[0].label, "Named Voices");
    // With nothing selected the Add key becomes "Add Voices" and sends no Preset.
    EXPECT_EQ(page->getSoftkeys()[5].label, "Add Voices");
    ASSERT_TRUE(page->getSoftkeys()[5].enabled);
    Press(5);
    ASSERT_EQ(imports.size(), 2u);
    EXPECT_EQ(imports[1].op, BANK_IMPORT_ADD);
    EXPECT_EQ(imports[1].flags, BANK_IMPORT_ALL_VOICES);
    for (unsigned i = 0; i < 4; ++i)
        EXPECT_EQ(imports[1].selection[i], 0u);
    Complete();
    Advance(5);
    // Selected Presets plus the flag; Replace carries both flags.
    Select(1);
    Press(5);
    ASSERT_EQ(imports.size(), 3u);
    EXPECT_EQ(imports[2].flags, BANK_IMPORT_ALL_VOICES);
    EXPECT_EQ(imports[2].selection[0], 1u);
    EXPECT_TRUE(IsValidBankImport(imports[2]));
    Complete();
    Advance(5);
    Select(1);
    Press(3);  // Replace...
    Press(5);  // Replace
    ASSERT_EQ(imports.size(), 4u);
    EXPECT_EQ(imports[3].flags, BANK_CONFIRM_REPLACE | BANK_IMPORT_ALL_VOICES);
    EXPECT_TRUE(IsValidBankImport(imports[3]));
    Complete();
    Advance(5);
    // Replace complete set never sends the flag: it always brings every Voice.
    Press(1, true);
    ASSERT_TRUE(page->getSoftkeys()[5].enabled);
    Press(5);
    ASSERT_EQ(imports.size(), 5u);
    EXPECT_EQ(imports[4].op, BANK_IMPORT_ALL);
    EXPECT_EQ(imports[4].flags, BANK_CONFIRM_REPLACE);
    EXPECT_TRUE(IsValidBankImport(imports[4]));
}
TEST_F(BankGridPageTest, TheResultReportsTheBankVoicesNoSelectedPresetUsed) {
    Select(1);
    Press(5);
    ASSERT_EQ(imports.size(), 1u);
    Complete();
    result.request_id = imports[0].request_id;
    result.op = BANK_IMPORT_ADD;
    result.destination[0] = 0;
    result.voices = 1;
    result.voices_skipped = 3;
    result_ready = true;
    Advance(5);
    const auto state = State();
    EXPECT_NE(state.find("bankmsg=1_Preset_added,_1_Voice_copied._3_Bank_Voices_no_selected_"),
              std::string::npos)
        << state;
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(BankGridPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// Clear all sounds (Stage 8a, decision 23).
TEST_F(BankGridPageTest, ClearAllNamesWhatIsLostAndSendsAClearWithoutTheDiscardFlag) {
    auto keys = page->getShiftedSoftkeys();
    EXPECT_EQ(keys[2].label, "Clear all...");
    EXPECT_EQ(keys[2].role, wavex_ui::SoftkeyRole::Destructive);
    wavex_ui::setCurrentPreset({3, 31, "Pad"}, {5, 51, "Saw"});
    ASSERT_TRUE(wavex_ui::getCurrentPreset().valid());
    Press(2, true);
    ASSERT_EQ(project_ops.size(), 1u);  // the Project status read
    EXPECT_EQ(project_ops[0].op, PROJECT_GET);
    Advance(5);  // the counts and the status arrive
    EXPECT_NE(State().find("bankclear=2"), std::string::npos) << State();
    const std::string will = State();
    EXPECT_NE(will.find("Clear_12_Voices_and_9_Presets?_Tracks_2,_7,_10_go_silent."),
              std::string::npos)
        << will;
    // Saved sounds: Clear / Cancel only, no Back, no Save as Bank.
    keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_TRUE(keys[2].label.empty());
    EXPECT_EQ(keys[5].label, "Clear");
    EXPECT_TRUE(keys[5].enabled);
    EXPECT_EQ(keys[5].role, wavex_ui::SoftkeyRole::Destructive);
    for (const auto& key: keys)
        EXPECT_NE(key.label, "Back");
    Preview("WAVEX_BANK_CLEAR_PREVIEW");
    Press(5);
    ASSERT_EQ(project_ops.size(), 2u);
    EXPECT_EQ(project_ops[1].op, PROJECT_CLEAR_SOUNDS);
    EXPECT_EQ(project_ops[1].flags, 0);  // nothing to lose: a stale view is refused
    EXPECT_NE(State().find("bankpending=1"), std::string::npos);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled || page->getSoftkeys()[3].enabled);
    // The Daisy confirms: the cursor's Preset and Voice are gone, and the pools re-read.
    const uint32_t before = pool_request;
    project_status.completed_request_id = project_ops[1].request_id;
    project_status.completed_op = PROJECT_CLEAR_SOUNDS;
    project_status.error = PROJECT_OK;
    Advance(5);
    EXPECT_FALSE(wavex_ui::getCurrentPreset().valid());
    EXPECT_FALSE(wavex_ui::getCurrentVoice().valid());
    EXPECT_NE(pool_request, before);
    EXPECT_NE(State().find("bankpending=0"), std::string::npos);
    EXPECT_NE(State().find("bankmsg=Cleared_12_Voices_and_9_Presets."), std::string::npos)
        << State();
    EXPECT_EQ(project_ops.size(), 2u);  // never replayed
}
TEST_F(BankGridPageTest, ClearAllOffersSaveAsBankClearOrCancelWhenTheSoundsAreUnsaved) {
    project_status.dirty = PROJECT_DIRTY_SOUNDS;
    Press(2, true);
    Advance(5);
    auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[2].label, "Save as Bank...");
    EXPECT_EQ(keys[5].label, "Clear");
    EXPECT_NE(State().find("unsaved_changes"), std::string::npos) << State();
    // Clear here is a deliberate discard.
    Press(5);
    ASSERT_EQ(project_ops.size(), 2u);
    EXPECT_EQ(project_ops[1].op, PROJECT_CLEAR_SOUNDS);
    EXPECT_EQ(project_ops[1].flags, PROJECT_DISCARD_CHANGES);
}
TEST_F(BankGridPageTest, UnsavedSequenceChangesAloneDoNotAskToSaveTheSounds) {
    project_status.dirty = PROJECT_DIRTY_SEQUENCE;
    Press(2, true);
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[2].label.empty());
    Press(5);
    EXPECT_EQ(project_ops[1].flags, 0);
}
TEST_F(BankGridPageTest, ClearAllSaveAsBankSavesThenClearsOnlyAfterTheFileIsWritten) {
    project_status.dirty = PROJECT_DIRTY_SOUNDS;
    Press(2, true);
    Advance(5);
    Press(2);  // Save as Bank...
    char reply[16];
    ASSERT_TRUE(page->consoleCommand("NAME Before clear", reply, sizeof(reply)));
    Press(5);  // sheet Confirm
    ASSERT_EQ(exports.size(), 1u);
    EXPECT_STREQ(exports[0].name, "Before clear");
    EXPECT_EQ(project_ops.size(), 1u);  // not cleared yet
    Complete();
    Advance(5);
    ASSERT_EQ(project_ops.size(), 2u);
    EXPECT_EQ(project_ops[1].op, PROJECT_CLEAR_SOUNDS);
    EXPECT_EQ(project_ops[1].flags, PROJECT_DISCARD_CHANGES);  // the sounds are saved now
}
TEST_F(BankGridPageTest, ClearAllNeverClearsWhenTheBankSaveFails) {
    project_status.dirty = PROJECT_DIRTY_SOUNDS;
    Press(2, true);
    Advance(5);
    Press(2);
    char reply[16];
    ASSERT_TRUE(page->consoleCommand("NAME Full card", reply, sizeof(reply)));
    Press(5);
    Complete(BANK_NO_SPACE);
    Advance(5);
    EXPECT_EQ(project_ops.size(), 1u);
    EXPECT_NE(State().find("so_nothing_was_cleared"), std::string::npos) << State();
}
TEST_F(BankGridPageTest, ClearAllCancelLeavesEverythingAndAnEmptyPoolOffersNoClear) {
    Press(2, true);
    Advance(5);
    Press(0);  // Cancel
    EXPECT_EQ(project_ops.size(), 1u);
    EXPECT_NE(State().find("bankclear=0"), std::string::npos);
    EXPECT_NE(State().find("Cancelled."), std::string::npos);
    voice_count = preset_count = 0;
    Press(2, true);
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);  // nothing to clear
    Press(0);
    EXPECT_EQ(project_ops.size(), 2u);  // only the second read
}
TEST_F(BankGridPageTest, ClearAllAsksAgainWhenTheDaisyFindsNewUnsavedChanges) {
    Press(2, true);
    Advance(5);
    Press(5);  // clean when read, no flag
    ASSERT_EQ(project_ops.size(), 2u);
    project_status.completed_request_id = project_ops[1].request_id;
    project_status.completed_op = PROJECT_CLEAR_SOUNDS;
    project_status.error = PROJECT_UNSAVED;
    project_status.dirty = PROJECT_DIRTY_SOUNDS;
    Advance(5);
    // Nothing was cleared; the question is back with the unsaved choice.
    EXPECT_EQ(project_ops.size(), 3u);
    EXPECT_EQ(project_ops[2].op, PROJECT_GET);
    Advance(5);
    EXPECT_EQ(page->getSoftkeys()[2].label, "Save as Bank...");
}

// A selection made against the old boot's Bank is not carried into a new boot,
// even when the link never dropped and the Bank revision is unchanged.
TEST_F(BankGridPageTest, ANewBackendBootDropsTheSelection) {
    Select(1);
    EXPECT_NE(State().find("bankselected=1"), std::string::npos) << State();
    const auto saved = test_sample_session;
    ++test_sample_session.epoch;
    Advance(5);
    EXPECT_NE(State().find("bankselected=0"), std::string::npos) << State();
    test_sample_session = saved;
}
