#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pool_page.h"
#include "ui/ui_preset_edit_page.h"
#include "ui/ui_presets_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
unsigned editors_opened = 0, pools_opened = 0, pickers_opened = 0;
unsigned bank_grids_opened = 0, bank_imports_opened = 0;
uint8_t bank_import_slot = 0xFF;
uint8_t editor_slot = 0xFF;
uint32_t editor_id = 0;
std::function<void(uint8_t)> picker_chosen;
std::string picker_prompt;
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0;
bool alive = true;
// The Daisy's Preset Pool: id 0 = empty slot.
PresetPageEntry presets[128];
PresetEditSyncMessage details[128];
uint32_t generation = 1;
PresetPageReqMessage page_query;
std::vector<PresetOpMessage> ops;
PresetStatusMessage status;
bool status_ready = false;
std::vector<PresetEditOpMessage> gets;
PresetEditSyncMessage edit_reply;
// The Voice Pool, for the Voice names the inspector lists.
PoolPageEntry voices[128];
PoolPageReqMessage pool_query;
unsigned pool_reads = 0;
TrackBindingMessage bindings[16];
// The open Bank, for Save as Bank.
BankOpMessage bank_query;
BankStatusMessage bank_status;
std::vector<BankExportMessage> exports;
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
void Voice(uint8_t slot, const char* name) {
    voices[slot] = PoolPageEntry{};
    voices[slot].id = 1000u + slot;
    voices[slot].revision = 1;
    std::snprintf(voices[slot].name, sizeof(voices[slot].name), "%s", name);
}
// A Preset in `slot` over the Voice slots listed in `refs`.
void Preset(uint8_t slot,
            uint32_t id,
            const char* name,
            uint8_t type,
            std::vector<uint8_t> refs,
            uint16_t tracks = 0) {
    presets[slot] = PresetPageEntry{};
    presets[slot].id = id;
    presets[slot].revision = 4;
    presets[slot].tracks = tracks;
    presets[slot].type = type;
    presets[slot].refs = static_cast<uint8_t>(refs.size());
    std::snprintf(presets[slot].name, sizeof(presets[slot].name), "%s", name);
    auto& d = details[slot];
    d = PresetEditSyncMessage{};
    d.id = id;
    d.revision = 4;
    d.slot = slot;
    d.type = type;
    d.count = static_cast<uint8_t>(refs.size());
    std::snprintf(d.name, sizeof(d.name), "%s", name);
    for (size_t i = 0; i < refs.size(); ++i)
        d.refs[i].voice = refs[i];
}
void Bind(uint8_t track, uint8_t slot) {
    bindings[track] = TrackBindingMessage(track, TRACK_BINDING_PATCH);
    std::snprintf(bindings[track].name, sizeof(bindings[track].name), "%s", presets[slot].name);
    bindings[track].preset_slot = slot;
    bindings[track].preset_id = presets[slot].id;
    bindings[track].preset_revision = presets[slot].revision;
}
// The Daisy answers the newest Preset command.
void Answer(uint8_t error = PRESET_OK, uint8_t slot = 0xFF) {
    ASSERT_FALSE(ops.empty());
    status = PresetStatusMessage{};
    status.request_id = ops.back().request_id;
    status.op = ops.back().op;
    status.error = error;
    status.slot = slot;
    status_ready = true;
    ++generation;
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
class PresetsPageTest : public ::testing::Test {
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
        for (auto& entry: presets)
            entry = PresetPageEntry{};
        for (auto& detail: details)
            detail = PresetEditSyncMessage{};
        for (auto& voice: voices)
            voice = PoolPageEntry{};
        for (uint8_t t = 0; t < 16; ++t)
            bindings[t] = TrackBindingMessage(t, TRACK_BINDING_EMPTY);
        Voice(0, "Kick 909");
        Voice(4, "Rhodes");
        Voice(9, "Strings");
        Preset(0, 501, "Drums", PRESET_TYPE_DRUM, {0}, 1u << 6);
        Preset(1, 502, "Layered keys", PRESET_TYPE_MELODIC, {4, 9}, 1u << 1);
        Preset(4, 505, "Lonely", PRESET_TYPE_MELODIC, {}, 0);
        Preset(17, 518, "Pad stack", PRESET_TYPE_MELODIC, {9, 4, 0}, 0);
        Voice(20, "Far voice");  // on the second Voice Pool page
        Preset(5, 506, "Far", PRESET_TYPE_MELODIC, {20}, 0);
        Bind(6, 0);
        Bind(1, 1);
        generation = 1;
        ops.clear();
        gets.clear();
        status_ready = false;
        pool_reads = 0;
        wavex_ui::editors_opened = wavex_ui::pools_opened = wavex_ui::pickers_opened = 0;
        wavex_ui::bank_grids_opened = wavex_ui::bank_imports_opened = 0;
        exports.clear();
        bank_status = BankStatusMessage{};
        bank_status.revision = 7;
        bank_status.loaded = 1;
        wavex_ui::picker_chosen = nullptr;
        // The links to the other modes' tabs: Edit -> Preset > Edit, Import -> Preset >
        // Banks, Voices -> Voice > Voices. The mode factories stand in for the host.
        wavex_ui::UINavigator::instance().setModeFactory(wavex_ui::UiMode::Preset, [] {
            using namespace wavex_ui;
            const auto tab = UINavigator::instance().modeTab(UiMode::Preset);
            if (tab == modetab::kPresetEdit) {
                ++editors_opened;
                editor_slot = getCurrentPreset().slot;
                editor_id = getCurrentPreset().id;
            } else if (tab == modetab::kPresetBanks) {
                ++bank_grids_opened;
            }
            return std::make_shared<Root>();
        });
        wavex_ui::UINavigator::instance().setModeFactory(wavex_ui::UiMode::Voice, [] {
            ++wavex_ui::pools_opened;
            return std::make_shared<Root>();
        });
        wavex_ui::setCurrentTrack(2);
        wavex_ui::followCurrentTrack();
        wavex_ui::clearCurrentVoice();
        wavex_ui::clearCurrentPreset();
        page = std::make_shared<wavex_ui::UIPresetsPage>();
        wavex_ui::UINavigator::instance().push(page);
        Advance(10);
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
    void Command(const char* command) {
        char reply[16];
        ASSERT_TRUE(page->consoleCommand(command, reply, sizeof(reply))) << command;
        Advance(1);
    }
    // NAV_A (EncoderLeft/Right), NAV_B (EncoderUp/Down) and the pushes.
    void TurnA(int steps) {
        Turn(steps > 0 ? wavex_ui::InputType::EncoderRight : wavex_ui::InputType::EncoderLeft,
             steps);
    }
    void TurnB(int steps) {
        Turn(steps > 0 ? wavex_ui::InputType::EncoderUp : wavex_ui::InputType::EncoderDown, steps);
    }
    void Turn(wavex_ui::InputType type, int steps) {
        wavex_ui::InputEvent event{};
        event.type = type;
        event.delta = static_cast<int16_t>(steps < 0 ? -steps : steps);
        page->onInput(event);
        Advance(1);
    }
    void Push(wavex_ui::PanelKey key) {
        wavex_ui::InputEvent event{};
        event.type = wavex_ui::InputType::ButtonPress;
        event.source_id = static_cast<uint8_t>(key);
        page->onInput(event);
        Advance(1);
    }
    std::string Label(unsigned i, bool shifted = false) {
        return (shifted ? page->getShiftedSoftkeys() : page->getSoftkeys())[i].label;
    }
    std::string State() {
        char out[512];
        const size_t n = page->consoleState(out, sizeof(out), 0);
        return std::string(out, n);
    }
    bool Has(const char* kv) { return State().find(kv) != std::string::npos; }
    std::shared_ptr<wavex_ui::UIPresetsPage> page;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_request_preset_page(const PresetPageReqMessage& request) {
    page_query = request;
    return ESP_OK;
}
bool inter_mcu_get_preset_page(PresetPageMessage* out) {
    *out = PresetPageMessage{};
    out->request_id = page_query.request_id;
    out->page = page_query.page;
    out->generation = generation;
    for (const auto& entry: presets)
        out->count = static_cast<uint8_t>(out->count + (entry.id != 0));
    for (uint8_t i = 0; i < PRESET_PAGE_SLOTS; ++i)
        out->entries[i] = presets[page_query.page * PRESET_PAGE_SLOTS + i];
    return page_query.request_id != 0;
}
esp_err_t inter_mcu_send_preset_op(const PresetOpMessage& request) {
    if (!IsValidPresetOp(request))
        return -1;
    ops.push_back(request);
    return ESP_OK;
}
bool inter_mcu_get_preset_status(PresetStatusMessage* out) {
    *out = status;
    return status_ready;
}
esp_err_t inter_mcu_send_preset_edit(const PresetEditOpMessage& request) {
    if (!IsValidPresetEditOp(request))
        return -1;
    gets.push_back(request);
    edit_reply = details[request.slot];
    edit_reply.request_id = request.request_id;
    edit_reply.slot = request.slot;
    edit_reply.error = edit_reply.id ? PRESET_OK : PRESET_EMPTY_SLOT;
    return ESP_OK;
}
bool inter_mcu_get_preset_edit_sync(PresetEditSyncMessage* out) {
    *out = edit_reply;
    return edit_reply.request_id != 0;
}
esp_err_t inter_mcu_request_pool_page(const PoolPageReqMessage& request) {
    pool_query = request;
    ++pool_reads;
    return ESP_OK;
}
bool inter_mcu_get_pool_page(PoolPageMessage* out) {
    *out = PoolPageMessage{};
    out->request_id = pool_query.request_id;
    out->page = pool_query.page;
    out->generation = 1;
    for (uint8_t i = 0; i < POOL_PAGE_SLOTS; ++i)
        out->entries[i] = voices[pool_query.page * POOL_PAGE_SLOTS + i];
    return pool_query.request_id != 0;
}
esp_err_t inter_mcu_send_bank_op(const BankOpMessage& request) {
    bank_query = request;
    return ESP_OK;
}
bool inter_mcu_get_bank_status(BankStatusMessage* out) {
    *out = bank_status;
    out->request_id = bank_query.request_id;
    return true;
}
esp_err_t inter_mcu_send_bank_export(const BankExportMessage& request) {
    exports.push_back(request);
    bank_status.busy = 1;
    bank_status.active_request_id = request.request_id;
    bank_status.active_op = BANK_EXPORT;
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
std::shared_ptr<UIPage> createBankImportPage(uint8_t preset_slot) {
    ++bank_imports_opened;
    bank_import_slot = preset_slot;
    return std::make_shared<Root>();
}
std::shared_ptr<UIPage> createVoicePickerPage(UIPoolPage::PickCallback chosen, const char* prompt) {
    ++pickers_opened;
    picker_chosen = std::move(chosen);
    picker_prompt = prompt;
    return std::make_shared<Root>();
}
}  // namespace wavex_ui

TEST_F(PresetsPageTest, ReadsTheGridAndListsTheFocusedPresetsVoicesByName) {
    EXPECT_TRUE(Has("presetready=1")) << State();
    EXPECT_TRUE(Has("presetcount=5"));
    Command("FOCUS 2");
    Advance(3);
    EXPECT_TRUE(Has("presetname=Layered_keys"));
    ASSERT_FALSE(gets.empty());  // its refs are read with a GET for that slot
    EXPECT_EQ(gets.back().op, PRESET_EDIT_GET);
    EXPECT_EQ(gets.back().slot, 1);
    EXPECT_GT(pool_reads, 0u);  // and the Voice Pool page that holds their names
    Preview("WAVEX_PRESETS_PREVIEW");
    // Empty slot: nothing to assign or edit; Import (from a Bank) and New are offered.
    Command("FOCUS 3");
    EXPECT_EQ(Label(5), "Import...");
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);  // Edit
    EXPECT_TRUE(page->getSoftkeys()[2].enabled);
    EXPECT_EQ(Label(2), "New...");
}

// Stage 6c: a Bank holds Presets plus their Voices.
TEST_F(PresetsPageTest, ImportOnAnEmptySlotOpensTheBankGridForThatPresetSlot) {
    Command("FOCUS 1");
    EXPECT_EQ(Label(5), "Assign...");  // an occupied slot keeps Assign
    Command("FOCUS 3");
    Press(5);  // Import...
    EXPECT_EQ(wavex_ui::bank_imports_opened, 1u);
    EXPECT_EQ(wavex_ui::bank_import_slot, 2);
    wavex_ui::UINavigator::instance().pop();  // the pushed Bank grid
}
TEST_F(PresetsPageTest, TheShiftLayerImportsManyPresetsAndSavesTheWholeSetAsABank) {
    EXPECT_EQ(Label(4, true), "Import...");
    Press(4, true);
    EXPECT_EQ(wavex_ui::bank_grids_opened, 1u);  // Preset > Banks
    // The mode replaced the stack: bring the page back, as the Presets tab re-enters.
    page = std::make_shared<wavex_ui::UIPresetsPage>();
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);  // the page reads again

    EXPECT_EQ(Label(4), "Save as Bank...");  // common: on the normal row
    Press(4);  // the export mode: the whole set, or just the marked Presets
    EXPECT_TRUE(Has("presetmode=3"));
    EXPECT_EQ(Label(4), "Whole set...");
    EXPECT_EQ(Label(5), "Export marked...");
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);  // nothing marked yet
    Press(4);
    Command("NAME Road set");
    Press(5);  // sheet Confirm: first the open Bank's revision is read, then the save is sent
    Advance(3);
    ASSERT_EQ(exports.size(), 1u);
    EXPECT_TRUE(Has("presetbankbusy=1"));
    EXPECT_EQ(exports[0].revision, 7u);
    EXPECT_STREQ(exports[0].name, "Road set");
    for (unsigned i = 0; i < 4; ++i)
        EXPECT_EQ(exports[0].selection[i], 0u);  // every Preset
    // The Daisy reports what it saved and the Voices it left out.
    bank_status.busy = 0;
    bank_status.completed_request_id = exports[0].request_id;
    bank_status.completed_op = BANK_EXPORT;
    bank_status.presets = 4;
    bank_status.voices = 3;
    bank_status.omitted = 0;
    Advance(3);
    EXPECT_TRUE(Has("presetbankbusy=0"));
    EXPECT_TRUE(Has("presetmsg=Saved_4_Presets_and_3_Voices_as_a_new_Bank,_now_open_on_the_"))
        << State();
}
// Export selected: only the marked Presets are sent, and the Voices left out are reported.
TEST_F(PresetsPageTest, ExportSelectedSendsOnlyTheMarkedPresetsAndReportsTheVoicesLeftOut) {
    Press(4);  // Save as Bank...
    ASSERT_TRUE(Has("presetmode=3"));
    EXPECT_TRUE(Has("presetmarked=0"));
    Command("MARK 2");
    Command("MARK 1");
    EXPECT_TRUE(Has("presetmarked=2"));
    EXPECT_EQ(Label(1), "Unmark");  // the focused Preset is marked
    Command("MARK 1");              // a second tap unmarks
    EXPECT_TRUE(Has("presetmarked=1"));
    Command("MARK 1");
    char reply[16];
    EXPECT_FALSE(page->consoleCommand("MARK 3", reply, sizeof(reply)));  // an empty slot
    ASSERT_TRUE(Has("presetmarked=2")) << State();
    Press(5);  // Export marked...
    Command("NAME Two presets");
    Press(5);
    Advance(3);
    ASSERT_EQ(exports.size(), 1u);
    EXPECT_STREQ(exports[0].name, "Two presets");
    EXPECT_EQ(exports[0].selection[0], 0x3u);  // Preset slots 1 and 2
    EXPECT_EQ(exports[0].selection[1] | exports[0].selection[2] | exports[0].selection[3], 0u);
    bank_status.busy = 0;
    bank_status.completed_request_id = exports[0].request_id;
    bank_status.completed_op = BANK_EXPORT;
    bank_status.presets = 2;
    bank_status.voices = 3;
    bank_status.omitted = 5;
    Advance(3);
    EXPECT_TRUE(Has("presetmsg=Saved_2_Presets_and_3_Voices_as_a_new_Bank")) << State();
    EXPECT_NE(State().find("5_Voices_the_marked_Pre"), std::string::npos) << State();
    // Cancelling leaves export mode and sends nothing more.
    Press(4);
    Press(0);
    EXPECT_TRUE(Has("presetmode=0"));
    EXPECT_EQ(exports.size(), 1u);
}
TEST_F(PresetsPageTest, SaveAsBankIsOfferedOnlyWhenThereArePresetsToSave) {
    EXPECT_TRUE(page->getSoftkeys()[4].enabled);
    for (auto& entry: presets)
        entry = PresetPageEntry{};
    ++generation;
    Advance(10);
    EXPECT_EQ(Label(4), "Save as Bank...");
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    EXPECT_EQ(page->getSoftkeys()[4].why, "No Presets to save");
}

// Focusing a Preset moves the cursor: the Preset and its first ref's Voice (Stage 7a).
TEST_F(PresetsPageTest, FocusingAPresetSetsThePresetAndItsFirstRefVoice) {
    Command("FOCUS 2");
    Advance(4);
    EXPECT_EQ(wavex_ui::getCurrentPreset().slot, 1);
    EXPECT_EQ(wavex_ui::getCurrentPreset().id, 502u);
    EXPECT_STREQ(wavex_ui::getCurrentPreset().name, "Layered keys");
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 4);  // first ref
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 1004u);
    EXPECT_STREQ(wavex_ui::getCurrentVoice().name, "Rhodes");
    Command("FOCUS 18");
    Advance(4);
    EXPECT_EQ(wavex_ui::getCurrentPreset().slot, 17);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 9);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 1009u);
    Command("FOCUS 5");  // a Preset with no refs: no Voice
    Advance(4);
    EXPECT_EQ(wavex_ui::getCurrentPreset().slot, 4);
    EXPECT_FALSE(wavex_ui::getCurrentVoice().valid());
}

TEST_F(PresetsPageTest, AVoiceTheCacheDoesNotKnowYetIsFilledInWithoutOverwritingAPick) {
    Command("FOCUS 6");  // its Voice is on a Voice Pool page not read yet
    for (unsigned i = 0; i < 10 && wavex_ui::getCurrentPreset().slot != 5; ++i)
        Advance(1);
    ASSERT_EQ(wavex_ui::getCurrentPreset().slot, 5);
    Advance(6);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 20);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 1020u);

    // Another Preset, but the user picks a Voice before the name arrives.
    Command("FOCUS 18");
    Advance(4);
    Command("FOCUS 6");
    for (unsigned i = 0; i < 10 && wavex_ui::getCurrentPreset().slot != 5; ++i)
        Advance(1);
    ASSERT_EQ(wavex_ui::getCurrentPreset().slot, 5);
    wavex_ui::CursorObject picked;
    picked.slot = 3;
    picked.id = 77;
    wavex_ui::setCurrentVoice(picked);
    Advance(10);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 3);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 77u);
}

// NAV_A walks one Preset across the page edge, NAV_B a whole page to the same cell; there is
// no page softkey and the strip under the cards is the touch route.
TEST_F(PresetsPageTest, EncodersCrossAllEightPagesAndNoSoftkeyPagesThePool) {
    for (const auto& key: page->getSoftkeys()) {
        EXPECT_EQ(key.label.find("Page"), std::string::npos) << key.label;
        EXPECT_NE(key.label, "Back");
    }
    EXPECT_TRUE(Has("presetfocus=1")) << State();
    TurnA(1);
    EXPECT_TRUE(Has("presetfocus=2"));
    TurnA(-2);  // wraps to the last Preset slot
    EXPECT_TRUE(Has("presetfocus=128")) << State();
    EXPECT_TRUE(Has("presetpage=8"));
    TurnA(1);
    for (unsigned i = 0; i < 16; ++i)
        TurnA(1);
    EXPECT_TRUE(Has("presetfocus=17")) << State();
    EXPECT_TRUE(Has("presetpage=2"));
    TurnB(1);
    EXPECT_TRUE(Has("presetfocus=33")) << State();
    TurnB(-3);  // wraps back past the first page
    EXPECT_TRUE(Has("presetfocus=113")) << State();
    EXPECT_TRUE(Has("presetpage=8"));
}

TEST_F(PresetsPageTest, EitherPushOpensThePresetOrOffersTheImportOnAnEmptySlot) {
    Command("FOCUS 2");
    Push(wavex_ui::PanelKey::NavBPush);
    EXPECT_EQ(wavex_ui::editors_opened, 1u);
    EXPECT_EQ(wavex_ui::editor_slot, 1);
    page = std::make_shared<wavex_ui::UIPresetsPage>();
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    Command("FOCUS 2");
    Push(wavex_ui::PanelKey::NavAPush);
    EXPECT_EQ(wavex_ui::editors_opened, 2u);
    page = std::make_shared<wavex_ui::UIPresetsPage>();
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    Command("FOCUS 3");  // empty
    Push(wavex_ui::PanelKey::NavBPush);
    EXPECT_EQ(wavex_ui::bank_imports_opened, 1u);
    EXPECT_EQ(wavex_ui::bank_import_slot, 2);
    wavex_ui::UINavigator::instance().pop();  // the pushed Bank grid
}

TEST_F(PresetsPageTest, BrowseRowsHoldTheCommonActionsAndShiftOnlyTheLessFrequentOnes) {
    EXPECT_EQ(Label(0), "Voices");
    EXPECT_EQ(Label(1), "Edit");
    EXPECT_EQ(Label(2), "New...");
    EXPECT_EQ(Label(3), "Duplicate");
    EXPECT_EQ(Label(4), "Save as Bank...");
    EXPECT_EQ(Label(5), "Assign...");
    EXPECT_TRUE(Label(0, true).empty());
    EXPECT_EQ(Label(1, true), "New from Voice...");
    EXPECT_EQ(Label(2, true), "Rename...");
    EXPECT_EQ(Label(3, true), "Remove...");
    EXPECT_EQ(Label(4, true), "Import...");
    EXPECT_TRUE(Label(5, true).empty());
    for (unsigned i = 0; i < 6; ++i)
        if (!Label(i, true).empty())
            EXPECT_NE(Label(i, true), Label(i)) << i;
}

TEST_F(PresetsPageTest, AssignPicksTheTrackByEncoderAndEveryPromptHasAnEmptyShiftRow) {
    Command("FOCUS 5");  // Lonely
    Press(5);            // Assign...
    ASSERT_TRUE(Has("presetmode=1")) << State();
    EXPECT_TRUE(Has("presettrack=3"));
    EXPECT_EQ(Label(0), "Cancel");
    for (unsigned i = 1; i < 5; ++i)
        EXPECT_TRUE(Label(i).empty()) << i;  // no < Track / Track >
    for (unsigned i = 0; i < 6; ++i)
        EXPECT_TRUE(Label(i, true).empty()) << i;
    TurnA(1);
    EXPECT_TRUE(Has("presettrack=4")) << State();
    TurnB(1);  // a row of four
    EXPECT_TRUE(Has("presettrack=8")) << State();
    TurnB(-3);
    EXPECT_TRUE(Has("presettrack=12")) << State();  // wraps
    TurnA(-11);
    EXPECT_TRUE(Has("presettrack=1")) << State();
    Push(wavex_ui::PanelKey::NavAPush);  // runs the commit key
    ASSERT_FALSE(ops.empty());
    EXPECT_EQ(ops.back().track, 0);
}

TEST_F(PresetsPageTest, ExportModeMarksByPushAndItsShiftRowAndCancelPromptHoldNothing) {
    Press(4);  // Save as Bank...
    ASSERT_TRUE(Has("presetmode=3"));
    EXPECT_EQ(Label(0), "Cancel");
    EXPECT_EQ(Label(1), "Mark");
    EXPECT_EQ(Label(5), "Export marked...");
    for (unsigned i = 0; i < 6; ++i)
        EXPECT_TRUE(Label(i, true).empty()) << i;
    Push(wavex_ui::PanelKey::NavBPush);  // marks the focused Preset
    EXPECT_TRUE(Has("presetmarked=1")) << State();
    TurnA(1);
    Push(wavex_ui::PanelKey::NavAPush);
    EXPECT_TRUE(Has("presetmarked=2"));
    TurnB(1);  // a page on: the marks stay
    EXPECT_TRUE(Has("presetpage=2"));
    EXPECT_TRUE(Has("presetmarked=2"));
}

TEST_F(PresetsPageTest, ThePageStripIsTheTouchRouteToTheOtherPages) {
    Command("FOCUS 3");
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
    lv_buttonmatrix_set_selected_button(matrix, 1);
    lv_obj_send_event(matrix, LV_EVENT_VALUE_CHANGED, nullptr);
    Advance(2);
    EXPECT_TRUE(Has("presetpage=2")) << State();
    EXPECT_TRUE(Has("presetfocus=19")) << State();
}

// EDIT on the Presets list (decision 17): the focused Preset becomes the cursor Preset and
// Preset -> Edit opens on it. The Edit softkey and Select are the same action.
TEST_F(PresetsPageTest, EditSetsTheCursorPresetAndOpensTheEditTab) {
    Command("FOCUS 2");
    ASSERT_TRUE(page->canEdit());
    EXPECT_EQ(Label(1), "Edit");
    EXPECT_TRUE(page->onEdit());
    EXPECT_EQ(wavex_ui::editors_opened, 1u);
    EXPECT_EQ(wavex_ui::editor_slot, 1);
    EXPECT_EQ(wavex_ui::editor_id, 502u);
    EXPECT_EQ(wavex_ui::UINavigator::instance().activeMode(), wavex_ui::UiMode::Preset);
    page = std::make_shared<wavex_ui::UIPresetsPage>();
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    Command("FOCUS 18");
    Advance(10);  // the second page of the Presets is read
    wavex_ui::InputEvent select{};
    select.type = wavex_ui::InputType::ButtonPress;
    select.source_id = static_cast<uint8_t>(wavex_ui::PanelKey::NavAPush);
    page->onInput(select);
    EXPECT_EQ(wavex_ui::editors_opened, 2u);
    EXPECT_EQ(wavex_ui::editor_slot, 17);
    EXPECT_EQ(wavex_ui::editor_id, 518u);
    page = std::make_shared<wavex_ui::UIPresetsPage>();
    wavex_ui::UINavigator::instance().push(page);
}

TEST_F(PresetsPageTest, EditIsUnavailableOnAnEmptySlot) {
    Command("FOCUS 4");  // slot 3 holds no Preset
    EXPECT_FALSE(page->canEdit());
    EXPECT_FALSE(page->onEdit());
    EXPECT_EQ(wavex_ui::editors_opened, 0u);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(PresetsPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// HIL bug 4: a Preset removed behind the cursor (here by the Daisy, with the page open) must
// not stay the cursor Preset, or EDIT reads as available for something that is gone.
TEST_F(PresetsPageTest, APresetRemovedFromThePoolLeavesTheCursor) {
    wavex_ui::CursorObject preset;
    preset.slot = 1;
    preset.id = 502;
    wavex_ui::setCurrentPreset(preset, wavex_ui::CursorObject{});
    ASSERT_TRUE(wavex_ui::getCurrentPreset().valid());
    presets[1] = PresetPageEntry{};
    ++generation;
    Advance(60);
    EXPECT_FALSE(wavex_ui::getCurrentPreset().valid());
}

TEST_F(PresetsPageTest, APresetStillInThePoolStaysTheCursorAcrossARefresh) {
    wavex_ui::CursorObject preset;
    preset.slot = 1;
    preset.id = 502;
    wavex_ui::setCurrentPreset(preset, wavex_ui::CursorObject{});
    ++generation;
    Advance(60);
    EXPECT_TRUE(wavex_ui::getCurrentPreset().valid());
    EXPECT_EQ(wavex_ui::getCurrentPreset().id, 502u);
}

// A Daisy that reboots within the link timeout never drops the link, and its
// generation can restart at the same number. The new boot epoch alone must throw
// away the pages read from the old boot.
TEST_F(PresetsPageTest, ANewBackendBootDropsPagesReadFromThePreviousBoot) {
    EXPECT_TRUE(Has("presetready=1")) << State();
    Command("FOCUS 18");  // page 2; page 1 stays cached
    Advance(5);
    EXPECT_TRUE(Has("presetpage=2")) << State();
    Preset(0, 601, "Fresh drums", PRESET_TYPE_DRUM, {0}, 0);
    const auto saved = test_sample_session;
    ++test_sample_session.epoch;
    Advance(5);
    Command("FOCUS 1");
    EXPECT_FALSE(Has("presetname=Drums")) << State();
    Advance(5);
    EXPECT_TRUE(Has("presetname=Fresh_drums")) << State();
    test_sample_session = saved;
}
