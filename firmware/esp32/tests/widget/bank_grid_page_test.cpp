#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/ui_bank_browser_page.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_bank_page.h"
#include "ui/ui_navigator.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
std::function<void(const char*)> bank_browser_selection;
unsigned slot_tools_opened = 0;
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];  // the panel's full landscape height
uint32_t ticks = 0;
bool alive = true;
// The open Bank: slot names, empty string = empty slot.
std::string bank[128];
BankOpMessage query;
BankStatusMessage status;
std::vector<BankOpMessage> mutations;
std::vector<BankImportMessage> imports;
std::vector<BankExportMessage> exports;
BankImportResultMessage result;
bool result_ready = false;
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
        bank[0] = "Kick 909";
        bank[1] = "Snare tight";
        bank[2] = "Hat closed";
        bank[4] = "Rhodes";
        bank[17] = "Strings";
        status = {};
        status.loaded = 1;
        status.revision = 7;
        std::strcpy(status.name, "Gig set");
        mutations.clear();
        imports.clear();
        exports.clear();
        result = {};
        result_ready = false;
        for (uint8_t t = 0; t < 16; ++t) {
            bindings[t] = TrackBindingMessage(t, TRACK_BINDING_EMPTY);
        }
        bindings[1] = TrackBindingMessage(1, TRACK_BINDING_PATCH);
        std::strcpy(bindings[1].name, "Grand piano");
        bindings[1].pool_slot = 4;
        bindings[6] = TrackBindingMessage(6, TRACK_BINDING_PATCH);
        std::strcpy(bindings[6].name, "Old kick");
        bindings[6].pool_slot = 0;
        wavex_ui::slot_tools_opened = 0;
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
    std::snprintf(out->instrument, sizeof(out->instrument), "%s", bank[query.slot].c_str());
    return true;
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
                                              const char*,
                                              uint32_t&) {
    bank_browser_selection = std::move(selected);
    return std::make_shared<Root>();
}
std::shared_ptr<UIPage> createBankPage() {
    ++slot_tools_opened;
    return std::make_shared<Root>();
}
std::shared_ptr<UIPage> createPoolPage() {
    return std::make_shared<Root>();
}
}  // namespace wavex_ui

TEST_F(BankGridPageTest, ReadsTheVisiblePageAndAddsTheSelectionWithoutConfirmation) {
    EXPECT_NE(State().find("bankready=1"), std::string::npos);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);  // nothing selected
    Select(1);
    Select(5);
    EXPECT_NE(State().find("bankselected=2"), std::string::npos);
    Preview("WAVEX_BANK_GRID_PREVIEW");
    Press(3);  // Add selected
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].op, BANK_IMPORT_ADD);
    EXPECT_EQ(imports[0].flags, 0);
    EXPECT_EQ(imports[0].revision, 7u);
    EXPECT_EQ(imports[0].selection[0], (1u << 0) | (1u << 4));
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);  // pending
    Complete();
    result.request_id = imports[0].request_id;
    result.op = BANK_IMPORT_ADD;
    result.destination[0] = 9;  // moved: slot 1 was taken
    result.destination[4] = 4;
    result.moved = 1;
    result_ready = true;
    Advance(5);
    EXPECT_NE(State().find("bankpending=0"), std::string::npos);
    EXPECT_NE(State().find("bankselected=0"), std::string::npos);
    Preview("WAVEX_BANK_GRID_RESULT_PREVIEW");
    // A repeated tick never replays the import.
    Advance(20);
    EXPECT_EQ(imports.size(), 1u);
}
TEST_F(BankGridPageTest, ReplacePreviewsTheTracksItSwitchesAndNeedsConfirm) {
    Select(5);
    Press(4);  // Replace...
    EXPECT_TRUE(imports.empty());
    EXPECT_NE(State().find("bankconfirm=1"), std::string::npos);
    EXPECT_EQ(page->getSoftkeys()[5].label, "Replace");
    Preview("WAVEX_BANK_GRID_CONFIRM_PREVIEW");
    Press(0);  // Cancel
    EXPECT_TRUE(imports.empty());
    EXPECT_NE(State().find("bankconfirm=0"), std::string::npos);
    Press(4);
    Press(5);  // Replace
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].op, BANK_IMPORT_REPLACE);
    EXPECT_EQ(imports[0].flags, BANK_CONFIRM_REPLACE);
    EXPECT_EQ(imports[0].selection[0], 1u << 4);
}
TEST_F(BankGridPageTest, ReplaceAllSendsAnEmptySelectionAfterItsPreview) {
    Select(2);  // ignored by Replace all
    Press(2, true);
    EXPECT_NE(State().find("bankconfirm=2"), std::string::npos);
    EXPECT_EQ(page->getSoftkeys()[5].label, "Replace all");
    Press(5);
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].op, BANK_IMPORT_ALL);
    EXPECT_EQ(imports[0].flags, BANK_CONFIRM_REPLACE);
    for (unsigned i = 0; i < 4; ++i)
        EXPECT_EQ(imports[0].selection[i], 0u);
}
TEST_F(BankGridPageTest, SaveAsBankNamesTheNewBankThroughTheSheet) {
    Press(5);  // Save as Bank...
    EXPECT_TRUE(exports.empty());
    char reply[16];
    ASSERT_TRUE(page->consoleCommand("NAME Road set", reply, sizeof(reply)));
    Press(5);  // sheet Confirm
    ASSERT_EQ(exports.size(), 1u);
    EXPECT_STREQ(exports[0].name, "Road set");
    for (unsigned i = 0; i < 4; ++i)
        EXPECT_EQ(exports[0].selection[i], 0u);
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
TEST_F(BankGridPageTest, ImportModeSendsASingleAddToTheChosenPoolSlotWithNoReplaceOrExportKeys) {
    auto import_page = std::make_shared<wavex_ui::UIBankGridPage>(true, 4);
    wavex_ui::UINavigator::instance().push(import_page);
    Advance(20);

    EXPECT_EQ(import_page->getSoftkeys()[3].label, "Import to slot 5");
    EXPECT_FALSE(import_page->getSoftkeys()[3].enabled);       // nothing selected yet
    EXPECT_TRUE(import_page->getSoftkeys()[4].label.empty());  // Replace... not offered
    EXPECT_TRUE(import_page->getSoftkeys()[5].label.empty());  // Save as Bank... not offered
    // The shifted row mirrors it: no New..., Replace all..., Sounds, etc.
    EXPECT_EQ(import_page->getShiftedSoftkeys()[3].label, "Import to slot 5");
    EXPECT_TRUE(import_page->getShiftedSoftkeys()[4].label.empty());

    char reply[16];
    ASSERT_TRUE(import_page->consoleCommand("SELECT 1", reply, sizeof(reply)));  // Kick 909
    ASSERT_TRUE(import_page->consoleCommand("SELECT 5", reply, sizeof(reply)));  // Rhodes
    // Selecting a second slot replaces the first: still exactly one selected.
    char out[512];
    size_t n = import_page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::string(out, n).find("bankselected=1"), std::string::npos) << std::string(out, n);

    auto keys = import_page->getSoftkeys();
    ASSERT_TRUE(keys[3].enabled) << keys[3].why;
    keys[3].onPress();
    Advance(1);
    ASSERT_EQ(imports.size(), 1u);
    EXPECT_EQ(imports[0].op, BANK_IMPORT_ADD);
    EXPECT_EQ(imports[0].flags, 0);
    EXPECT_EQ(imports[0].destination, 4u);
    EXPECT_EQ(imports[0].selection[0], 1u << 4);  // Rhodes (Bank slot 5) is the survivor

    // Success: the result names the Bank slot that landed in the Pool slot.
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

TEST_F(BankGridPageTest, ImportModeSurfacesAStalePoolSlotWithoutReadingAResult) {
    auto import_page = std::make_shared<wavex_ui::UIBankGridPage>(true, 4);
    wavex_ui::UINavigator::instance().push(import_page);
    Advance(20);

    char reply[16];
    ASSERT_TRUE(import_page->consoleCommand("SELECT 1", reply, sizeof(reply)));
    auto keys = import_page->getSoftkeys();
    ASSERT_TRUE(keys[3].enabled) << keys[3].why;
    keys[3].onPress();
    Advance(1);
    ASSERT_EQ(imports.size(), 1u);

    // The chosen Pool slot filled while the import was in flight.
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

TEST_F(BankGridPageTest, EncoderCrossesPagesAndSlotToolsOpenTheFilePage) {
    for (int i = 0; i < 17; ++i)
        page->onInput(wavex_ui::InputEvent{wavex_ui::InputType::EncoderRight, 0});
    Advance(10);
    EXPECT_NE(State().find("bankpage=2"), std::string::npos);
    EXPECT_NE(State().find("bankfocus=18"), std::string::npos);
    page->onInput(wavex_ui::InputEvent{wavex_ui::InputType::ButtonPress, 0});
    EXPECT_NE(State().find("bankselected=1"), std::string::npos);
    Press(5, true);
    EXPECT_EQ(wavex_ui::slot_tools_opened, 1u);
    wavex_ui::UINavigator::instance().pop();
}
