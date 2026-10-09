#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pool_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
unsigned banks_opened = 0;
unsigned bank_imports_opened = 0;
uint8_t bank_import_slot = 0xFF;
unsigned voice_imports_opened = 0;
uint8_t voice_import_slot = 0xFF;
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0;
bool alive = true;
// The Daisy's Pool: id 0 = empty slot.
PoolPageEntry pool[128];
uint32_t generation = 1;
PoolPageReqMessage page_query;
std::vector<PoolOpMessage> ops;
PoolStatusMessage pool_status;
bool pool_status_ready = false;
std::vector<PresetOpMessage> preset_ops;
PresetStatusMessage preset_status;
bool preset_status_ready = false;
BankOpMessage bank_query;
std::vector<BankExportMessage> exports;
BankStatusMessage bank_status;
TrackBindingMessage bindings[16];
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
void Sound(uint8_t slot, uint32_t id, const char* name, uint8_t mode, uint16_t tracks) {
    pool[slot] = PoolPageEntry{};
    pool[slot].id = id;
    pool[slot].revision = 3;
    pool[slot].tracks = tracks;
    pool[slot].mode = mode;
    pool[slot].zones = mode == POOL_MODE_KIT ? 16 : 4;
    std::snprintf(pool[slot].name, sizeof(pool[slot].name), "%s", name);
}
void Bind(uint8_t track, uint8_t slot) {
    bindings[track] = TrackBindingMessage(track, TRACK_BINDING_PATCH);
    std::snprintf(bindings[track].name, sizeof(bindings[track].name), "%s", pool[slot].name);
    bindings[track].pool_slot = slot;
    // The interim Preset the Daisy made for this Track (Stage 6a bridge).
    bindings[track].preset_slot = static_cast<uint8_t>(slot + 20);
    bindings[track].preset_id = 700u + track;
    bindings[track].preset_revision = 2;
}
// The Daisy answers the newest Pool command.
void Answer(uint8_t error = POOL_OK, uint8_t slot = 0xFF) {
    ASSERT_FALSE(ops.empty());
    pool_status = PoolStatusMessage{};
    pool_status.request_id = ops.back().request_id;
    pool_status.op = ops.back().op;
    pool_status.error = error;
    pool_status.slot = slot;
    pool_status_ready = true;
    ++generation;
}
// The Daisy answers the newest Preset command.
void AnswerPreset(uint8_t error = PRESET_OK) {
    ASSERT_FALSE(preset_ops.empty());
    preset_status = PresetStatusMessage{};
    preset_status.request_id = preset_ops.back().request_id;
    preset_status.op = preset_ops.back().op;
    preset_status.error = error;
    preset_status_ready = true;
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
class PoolPageTest : public ::testing::Test {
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
        for (auto& entry: pool)
            entry = PoolPageEntry{};
        for (uint8_t t = 0; t < 16; ++t)
            bindings[t] = TrackBindingMessage(t, TRACK_BINDING_EMPTY);
        Sound(0, 101, "Kick 909", POOL_MODE_KIT, 1u << 6);
        Sound(1, 102, "Snare tight", POOL_MODE_KIT, 0);
        Sound(4, 105, "Rhodes", POOL_MODE_KEYS, 1u << 1);
        Sound(17, 118, "Strings", POOL_MODE_KEYS, 0);
        Bind(6, 0);
        Bind(1, 4);
        generation = 1;
        ops.clear();
        preset_ops.clear();
        exports.clear();
        pool_status_ready = false;
        preset_status_ready = false;
        bank_status = BankStatusMessage{};
        bank_status.revision = 7;
        bank_status.loaded = 1;
        wavex_ui::setCurrentTrack(2);
        wavex_ui::banks_opened = 0;
        page = std::make_shared<wavex_ui::UIPoolPage>();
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
    std::string Label(unsigned i) { return page->getSoftkeys()[i].label; }
    std::string State() {
        char out[512];
        const size_t n = page->consoleState(out, sizeof(out), 0);
        return std::string(out, n);
    }
    bool Has(const char* kv) { return State().find(kv) != std::string::npos; }
    std::shared_ptr<wavex_ui::UIPoolPage> page;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_request_pool_page(const PoolPageReqMessage& request) {
    page_query = request;
    return ESP_OK;
}
bool inter_mcu_get_pool_page(PoolPageMessage* out) {
    *out = PoolPageMessage{};
    out->request_id = page_query.request_id;
    out->page = page_query.page;
    out->generation = generation;
    for (const auto& entry: pool)
        out->count = static_cast<uint8_t>(out->count + (entry.id != 0));
    for (uint8_t i = 0; i < POOL_PAGE_SLOTS; ++i)
        out->entries[i] = pool[page_query.page * POOL_PAGE_SLOTS + i];
    return page_query.request_id != 0;
}
esp_err_t inter_mcu_send_pool_op(const PoolOpMessage& request) {
    if (!IsValidPoolOp(request))
        return -1;
    ops.push_back(request);
    return ESP_OK;
}
bool inter_mcu_get_pool_status(PoolStatusMessage* out) {
    *out = pool_status;
    return pool_status_ready;
}
esp_err_t inter_mcu_send_preset_op(const PresetOpMessage& request) {
    if (!IsValidPresetOp(request))
        return -1;
    preset_ops.push_back(request);
    return ESP_OK;
}
bool inter_mcu_get_preset_status(PresetStatusMessage* out) {
    *out = preset_status;
    return preset_status_ready;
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
std::shared_ptr<UIPage> createBankGridPage(bool from_pool) {
    EXPECT_TRUE(from_pool);
    ++banks_opened;
    return std::make_shared<Root>();
}
std::shared_ptr<UIPage> createBankImportPage(uint8_t pool_slot) {
    ++bank_imports_opened;
    bank_import_slot = pool_slot;
    return std::make_shared<Root>();
}
std::shared_ptr<UIPage> createVoiceImportPage(uint8_t pool_slot) {
    ++voice_imports_opened;
    voice_import_slot = pool_slot;
    return std::make_shared<Root>();
}
}  // namespace wavex_ui

TEST_F(PoolPageTest, ReadsThePageAndAssignsThroughATrackPickerThatNamesWhatItReplaces) {
    EXPECT_TRUE(Has("poolready=1")) << State();
    EXPECT_TRUE(Has("poolcount=4"));
    Command("FOCUS 5");
    EXPECT_TRUE(Has("poolname=Rhodes"));
    Preview("WAVEX_POOL_PREVIEW");
    Press(1);  // Assign...
    EXPECT_TRUE(Has("poolmode=1"));
    EXPECT_TRUE(Has("pooltrack=3"));  // starts at the selected Track
    EXPECT_EQ(Label(5), "Assign to T3");
    Preview("WAVEX_POOL_ASSIGN_PREVIEW");
    Press(5);
    // A Track plays a Preset: Assign is a New Preset from the Voice, bound to the
    // Track, in one command (the Voices page's Stage 6a bridge).
    EXPECT_TRUE(ops.empty());
    ASSERT_EQ(preset_ops.size(), 1u);
    EXPECT_EQ(preset_ops[0].op, PRESET_NEW);
    EXPECT_EQ(preset_ops[0].voice, 4);
    EXPECT_EQ(preset_ops[0].track, 2);
    EXPECT_EQ(preset_ops[0].track_id, 0u);
    EXPECT_EQ(preset_ops[0].dest, PRESET_FIRST_FREE);
    EXPECT_EQ(preset_ops[0].flags, 0);
    EXPECT_STREQ(preset_ops[0].name, "");  // the Daisy names it after the Voice
    EXPECT_TRUE(Has("poolpending=1"));
    AnswerPreset();
    Advance(5);
    EXPECT_TRUE(Has("poolpending=0"));
    EXPECT_TRUE(Has("poolready=1")) << State();

    // T7 plays the Kick: replacing it is named and confirmed by the key itself.
    Press(1);
    Command("TRACK 7");
    EXPECT_EQ(Label(5), "Replace on T7");
    Press(5);
    ASSERT_EQ(preset_ops.size(), 2u);
    EXPECT_EQ(preset_ops[1].op, PRESET_NEW);
    EXPECT_EQ(preset_ops[1].voice, 4);
    EXPECT_EQ(preset_ops[1].track, 6);
    EXPECT_EQ(preset_ops[1].track_id, 706u);  // the Preset T7 plays now
    EXPECT_EQ(preset_ops[1].flags, PRESET_CONFIRM);
    AnswerPreset();
    Advance(5);

    // T2 already plays Rhodes: the same key unassigns it.
    Press(1);
    Command("TRACK 2");
    EXPECT_EQ(Label(5), "Unassign T2");
    Press(5);
    ASSERT_EQ(preset_ops.size(), 3u);
    EXPECT_EQ(preset_ops[2].op, PRESET_UNASSIGN);
    EXPECT_EQ(preset_ops[2].track, 1);
    EXPECT_EQ(preset_ops[2].slot, 24);  // the Preset slot the binding reports
    EXPECT_EQ(preset_ops[2].id, 701u);
    EXPECT_EQ(preset_ops[2].revision, 2u);
    EXPECT_TRUE(ops.empty());  // no Voice Pool command carries an Assign any more
}

TEST_F(PoolPageTest, MoveToAnEmptySlotAndCopyOverASoundAfterConfirmation) {
    Command("FOCUS 1");
    Press(3);  // Copy/Move...
    EXPECT_TRUE(Has("poolmode=2"));
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);  // still on the source
    Command("FOCUS 3");
    Press(4);  // Move here
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, POOL_MOVE);
    EXPECT_EQ(ops[0].slot, 0);
    EXPECT_EQ(ops[0].dest, 2);
    EXPECT_EQ(ops[0].dest_id, 0u);
    Answer(POOL_OK, 2);
    Advance(5);
    EXPECT_TRUE(Has("poolfocus=3"));

    Command("FOCUS 2");
    Press(3);
    Command("FOCUS 5");  // Rhodes, played by T2
    Press(3);            // Copy here
    EXPECT_TRUE(Has("poolmode=4")) << State();
    EXPECT_EQ(ops.size(), 1u);
    Preview("WAVEX_POOL_REPLACE_PREVIEW");
    Press(0);  // back to choosing a destination
    EXPECT_TRUE(Has("poolmode=2"));
    Press(3);
    Press(5);  // Replace
    ASSERT_EQ(ops.size(), 2u);
    EXPECT_EQ(ops[1].op, POOL_DUPLICATE);
    EXPECT_EQ(ops[1].slot, 1);
    EXPECT_EQ(ops[1].id, 102u);
    EXPECT_EQ(ops[1].dest, 4);
    EXPECT_EQ(ops[1].dest_id, 105u);
    EXPECT_EQ(ops[1].flags, POOL_CONFIRM);
    EXPECT_STREQ(ops[1].name, "Snare tight");
}

TEST_F(PoolPageTest, RemoveAsksFirstAndDuplicateUsesTheFirstFreeSlot) {
    Command("FOCUS 1");
    Press(4, true);  // Remove...
    EXPECT_TRUE(Has("poolmode=3"));
    Press(0);
    EXPECT_TRUE(ops.empty());
    Press(4, true);
    Press(5);
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, POOL_REMOVE);
    EXPECT_EQ(ops[0].flags, POOL_CONFIRM);
    EXPECT_EQ(ops[0].id, 101u);
    Answer(POOL_STALE);
    Advance(5);
    EXPECT_TRUE(Has("poolpending=0"));

    Command("FOCUS 18");
    Advance(2);  // the new page is read
    EXPECT_TRUE(Has("poolpage=2"));
    Press(2);  // Duplicate
    ASSERT_EQ(ops.size(), 2u);
    EXPECT_EQ(ops[1].op, POOL_DUPLICATE);
    EXPECT_EQ(ops[1].dest, POOL_FIRST_FREE);
    EXPECT_EQ(ops[1].dest_id, 0u);
    EXPECT_STREQ(ops[1].name, "Strings");
}

TEST_F(PoolPageTest, NewSoundsAndExportOfTheSelectedSlots) {
    Command("FOCUS 3");  // empty
    Press(2, true);      // New Kit...
    Command("NAME Drums");
    Press(5);  // sheet Confirm
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, POOL_NEW);
    EXPECT_EQ(ops[0].mode, POOL_MODE_KIT);
    EXPECT_EQ(ops[0].dest, 2);
    EXPECT_STREQ(ops[0].name, "Drums");
    Answer(POOL_OK, 2);
    Advance(5);

    Press(3, true);  // Export...
    EXPECT_TRUE(Has("poolmode=5"));
    Advance(2);  // the open Bank's revision arrives
    Command("FOCUS 1");
    Command("FOCUS 5");
    EXPECT_TRUE(Has("poolselected=2"));
    Press(5);  // Export...
    Command("NAME Live set");
    Press(5);
    ASSERT_EQ(exports.size(), 1u);
    EXPECT_EQ(exports[0].revision, 7u);
    EXPECT_EQ(exports[0].selection[0], (1u << 0) | (1u << 4));
    EXPECT_STREQ(exports[0].name, "Live set");
    bank_status.busy = 0;
    bank_status.completed_request_id = exports[0].request_id;
    bank_status.completed_op = BANK_EXPORT;
    Advance(3);
    EXPECT_TRUE(Has("poolmode=0"));
    EXPECT_TRUE(Has("poolselected=0"));
}

TEST_F(PoolPageTest, ImportOffersFileOrBankForAnEmptyFocusedSlotAndCancelReturnsToBrowse) {
    Command("FOCUS 3");  // slot 2 (0-based) is empty in the fixture
    EXPECT_EQ(Label(1), "Import...");
    Press(1);  // Import...
    EXPECT_TRUE(Has("poolmode=6"));
    Press(0);  // Cancel
    EXPECT_TRUE(Has("poolmode=0"));

    Command("FOCUS 1");  // occupied slot keeps the Assign label
    EXPECT_EQ(Label(1), "Assign...");

    Command("FOCUS 3");
    Press(1);
    Press(3);  // From file...
    EXPECT_EQ(wavex_ui::voice_imports_opened, 1u);
    EXPECT_EQ(wavex_ui::voice_import_slot, 2);
    EXPECT_TRUE(Has("poolmode=0"));
    wavex_ui::UINavigator::instance().pop();  // the pushed voice browser

    Command("FOCUS 3");
    Press(1);
    Press(4);  // From Bank...
    EXPECT_EQ(wavex_ui::bank_imports_opened, 1u);
    EXPECT_EQ(wavex_ui::bank_import_slot, 2);
    EXPECT_TRUE(Has("poolmode=0"));
    wavex_ui::UINavigator::instance().pop();  // the pushed Bank grid
}

TEST_F(PoolPageTest, AGenerationChangeRereadsBeforeCommandsAndBanksOpenFromHere) {
    Command("FOCUS 5");
    Sound(4, 205, "Rhodes 2", POOL_MODE_KEYS, 0);  // changed behind the view
    ++generation;
    Advance(5);
    EXPECT_TRUE(Has("poolname=Rhodes_2")) << State();
    Press(2);
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].id, 205u);
    alive = false;
    Advance(2);
    EXPECT_TRUE(Has("poolready=0"));
    alive = true;
    Advance(5);
    Press(5);  // Banks
    EXPECT_EQ(wavex_ui::banks_opened, 1u);
    wavex_ui::UINavigator::instance().pop();
}

// The Preset pages reuse the grid to pick a Voice (Voice/Preset roadmap Stage 6b).
TEST_F(PoolPageTest, PickModeOffersOnlyCancelAndChooseAndCallsBackAfterClosing) {
    wavex_ui::UINavigator::instance().pop();  // the plain page from SetUp
    int chosen = -1;
    bool closed_first = false;
    page = std::make_shared<wavex_ui::UIPoolPage>(
        [&](uint8_t slot) {
            chosen = slot;
            closed_first = wavex_ui::UINavigator::instance().active() != page;
        },
        "Pick a Voice for the layer");
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    EXPECT_TRUE(Has("poolmode=7")) << State();  // Pick
    EXPECT_STREQ(page->contextLine(), "Pick a Voice for the layer");
    auto keys = page->getSoftkeys();
    EXPECT_EQ(Label(0), "Cancel");
    EXPECT_EQ(Label(5), "Choose");
    for (unsigned i = 1; i < 5; ++i)
        EXPECT_TRUE(keys[i].label.empty()) << i;
    EXPECT_EQ(page->getShiftedSoftkeys()[5].label, "Choose");
    Command("FOCUS 3");  // an empty slot is not a Voice
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    Command("FOCUS 5");
    EXPECT_TRUE(Has("poolmode=7"));  // tapping only focuses
    ASSERT_TRUE(page->getSoftkeys()[5].enabled);
    page->getSoftkeys()[5].onPress();
    EXPECT_EQ(chosen, 4);       // Rhodes, Pool slot 5
    EXPECT_TRUE(closed_first);  // the page that asked is back before it is told
    EXPECT_TRUE(ops.empty());
    EXPECT_TRUE(preset_ops.empty());
    wavex_ui::UINavigator::instance().push(std::make_shared<Root>());  // for TearDown's pop
}
