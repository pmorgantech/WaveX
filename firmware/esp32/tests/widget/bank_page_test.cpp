#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/ui_bank_browser_page.h"
#include "ui/ui_bank_page.h"
#include "ui/ui_navigator.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
std::function<void(const char*)> bank_browser_selection;
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 720];
uint32_t ticks = 0, flushes = 0;
bool alive = true, respond = true;
BankMapOpMessage map_query;
BankMapStatusMessage map_status;
std::vector<BankMapOpMessage> map_mutations;
BankOpMessage query;
BankStatusMessage status;
std::vector<BankOpMessage> mutations;
std::vector<BankSlotOpMessage> transfers;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    ++flushes;
    lv_display_flush_ready(d);
}
void Preview(const char* variable) {
    lv_refr_now(nullptr);
    if (const char* path = std::getenv(variable)) {
        FILE* out = std::fopen(path, "wb");
        ASSERT_NE(out, nullptr);
        std::fprintf(out, "P6\n1280 720\n255\n");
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
class BankPageTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* d = lv_display_create(1280, 720);
            lv_display_set_buffers(
                d, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(d, Flush);
            wavex_ui::UINavigator::instance().push(std::make_shared<Root>());
            initialized = true;
        }
        alive = respond = true;
        status = {};
        status.loaded = status.occupied = 1;
        std::strcpy(status.name, "Studio kit");
        std::strcpy(status.instrument, "Drums");
        mutations.clear();
        transfers.clear();
        query = {};
        map_query = {};
        map_status = {};
        map_status.loaded = 1;
        std::strcpy(map_status.current, "Studio kit");
        map_mutations.clear();
        wavex_ui::setCurrentTrack(3);
        page = std::make_shared<wavex_ui::UIBankPage>();
        wavex_ui::UINavigator::instance().push(page);
        Advance(5);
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
        ASSERT_TRUE(keys[i].enabled);
        ASSERT_TRUE(keys[i].onPress);
        keys[i].onPress();
        Advance(1);
    }
    std::shared_ptr<wavex_ui::UIBankPage> page;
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
    return ESP_OK;
}
esp_err_t inter_mcu_send_bank_slot_op(const BankSlotOpMessage& request) {
    transfers.push_back(request);
    query.request_id = request.request_id;
    query.slot = request.destination_slot;
    status.busy = 1;
    status.active_request_id = request.request_id;
    status.active_op = request.op;
    return ESP_OK;
}
esp_err_t inter_mcu_send_bank_map_op(const BankMapOpMessage& request) {
    map_query = request;
    if (request.op != BANK_MAP_GET)
        map_mutations.push_back(request);
    return ESP_OK;
}
bool inter_mcu_get_bank_map_status(BankMapStatusMessage* out) {
    if (!respond)
        return false;
    *out = map_status;
    out->request_id = map_query.request_id;
    out->number = map_query.number;
    return true;
}
bool inter_mcu_get_bank_status(BankStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = query.request_id;
    out->slot = query.slot;
    return true;
}
namespace wavex_ui {
std::shared_ptr<UIPage> createBankBrowserPage(std::function<void(const char*)> selected,
                                              const char*,
                                              uint32_t&) {
    bank_browser_selection = std::move(selected);
    return std::make_shared<Root>();
}
}  // namespace wavex_ui
TEST_F(BankPageTest, SaveCopySamplesChoiceDefaultsOffAndUsesFlagOnlyWhenSelected) {
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("NAME Road kit", reply, sizeof(reply)));
    Press(3, true);
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(page->getSoftkeys()[2].label, "WAVs: Off");
    Press(2);
    EXPECT_EQ(page->getSoftkeys()[2].label, "WAVs: On");
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, BANK_SAVE_COPY);
    EXPECT_EQ(mutations[0].flags, BANK_WITH_SAMPLES);
}
TEST_F(BankPageTest, BrowsedBankWaitsForFreshStatusAndOpensOnce) {
    Press(1, true);
    EXPECT_TRUE(mutations.empty());
    respond = false;
    wavex_ui::bank_browser_selection("Saved kit");
    wavex_ui::UINavigator::instance().pop();
    Advance(3);
    EXPECT_TRUE(mutations.empty());
    respond = true;
    Advance(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, BANK_OPEN);
    EXPECT_STREQ(mutations[0].name, "Saved kit");
    Advance(20);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(BankPageTest, BrowsedBankDoesNotReplayAfterReadbackTimeout) {
    Press(1, true);
    respond = false;
    wavex_ui::bank_browser_selection("Saved kit");
    wavex_ui::UINavigator::instance().pop();
    Advance(20);
    respond = true;
    Advance(10);
    EXPECT_TRUE(mutations.empty());
}
TEST_F(BankPageTest, RecallRequiresConfirmationAndCapturesSelectedTrack) {
    Press(3);
    EXPECT_TRUE(mutations.empty());
    Press(0);
    EXPECT_TRUE(mutations.empty());
    Press(3);
    Press(1);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, BANK_RECALL);
    EXPECT_EQ(mutations[0].track, 3);
    EXPECT_EQ(mutations[0].flags, BANK_CONFIRM_REPLACE);
    Advance(30);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(BankPageTest, ChangingTrackOrBankCancelsConfirmation) {
    Press(3);
    wavex_ui::setCurrentTrack(4);
    page->onTrackChanged();
    EXPECT_EQ(page->getSoftkeys()[1].label, "Previous");
    EXPECT_TRUE(mutations.empty());
    Press(3);
    ++status.revision;
    Advance(5);
    EXPECT_EQ(page->getSoftkeys()[1].label, "Previous");
    EXPECT_TRUE(mutations.empty());
}
TEST_F(BankPageTest, StoreUsesNewNameAndStableSlotAndDisconnectNeverReplays) {
    Press(1);
    Advance(4);  // wrap to slot 128
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("NAME Night kit", reply, sizeof(reply)));
    Press(4);
    Press(1);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].slot, 127);
    EXPECT_EQ(mutations[0].op, BANK_STORE_COPY);
    EXPECT_STREQ(mutations[0].name, "Night kit");
    alive = false;
    Advance(3);
    alive = true;
    Advance(20);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(BankPageTest, StaleEmptyAndBusySnapshotsDisableRecall) {
    status.occupied = 0;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    status.occupied = 1;
    status.blocked = 1;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    status.blocked = 0;
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
    respond = false;
    Advance(20);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
}
TEST_F(BankPageTest, RenderLayoutAndIdleRefresh) {
    lv_refr_now(nullptr);
    Preview("WAVEX_BANK_PREVIEW");
    Advance(5);
    const auto settled = flushes;
    Advance(50);
    EXPECT_EQ(flushes, settled);
    EXPECT_TRUE(mutations.empty());
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
}

TEST_F(BankPageTest, PreloadUsesActiveBankWithoutNameOrReplacementConfirmation) {
    status.occupied = 0;  // selected slot need not be occupied
    Advance(5);
    Press(5);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, BANK_PRELOAD);
    EXPECT_EQ(mutations[0].flags, 0);
    EXPECT_STREQ(mutations[0].name, "");
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    alive = false;
    Advance(3);
    alive = true;
    Advance(20);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(BankPageTest, PreloadNeedsLoadedFreshBank) {
    status.loaded = status.occupied = 0;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    status.loaded = 1;
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    respond = false;
    Advance(20);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
}

TEST_F(BankPageTest, MidiCompletionCannotAcknowledgeAnUnrelatedUiRequest) {
    Press(3);
    Press(1);
    ASSERT_EQ(mutations.size(), 1u);
    status.busy = 0;
    status.active_request_id = 0;
    status.active_op = BANK_GET;
    status.completed_request_id = mutations[0].request_id;
    status.completed_op = BANK_PROGRAM_RECALL;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    status.completed_op = BANK_RECALL;
    Advance(5);
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
}

TEST_F(BankPageTest, SlotToolsCaptureSourceAndConfirmStableDestinationWithoutReplay) {
    Press(5, true);
    EXPECT_EQ(page->getSoftkeys()[1].label, "Source");
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);  // same source/destination
    Press(2);                                      // destination wraps to 128, source stays 1
    Advance(4);
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("NAME Reordered", reply, sizeof(reply)));
    Press(4);
    EXPECT_TRUE(transfers.empty());
    Press(0);  // cancel
    EXPECT_TRUE(transfers.empty());
    Press(5);  // move requires its own confirmation
    Press(1);
    ASSERT_EQ(transfers.size(), 1u);
    EXPECT_EQ(transfers[0].source_slot, 0);
    EXPECT_EQ(transfers[0].destination_slot, 127);
    EXPECT_EQ(transfers[0].op, BANK_MOVE_SLOT);
    EXPECT_EQ(transfers[0].flags, BANK_CONFIRM_REPLACE);
    EXPECT_STREQ(transfers[0].name, "Reordered");
    EXPECT_TRUE(mutations.empty());
    alive = false;
    Advance(3);
    alive = true;
    Advance(20);
    EXPECT_EQ(transfers.size(), 1u);
}
TEST_F(BankPageTest, SlotToolsInvalidateSourceAndConfirmationOnBankChange) {
    Press(5, true);
    Press(3);
    Advance(4);
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("NAME Copy", reply, sizeof(reply)));
    Press(4);
    ++status.revision;
    Advance(5);
    EXPECT_EQ(page->getSoftkeys()[1].label, "Source");
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    EXPECT_TRUE(transfers.empty());
    Press(1);  // explicitly mark a fresh source
    Press(2);
    Advance(4);
    EXPECT_TRUE(page->getSoftkeys()[4].enabled);
    alive = false;
    Advance(3);
    alive = true;
    Advance(5);
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    Press(0);
    EXPECT_EQ(page->getSoftkeys()[1].label, "Previous");
}
TEST_F(BankPageTest, SlotCopyCanTargetEmptySlotButCannotMarkEmptySource) {
    Press(5, true);
    Press(3);
    status.occupied = 0;
    Advance(4);
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    EXPECT_TRUE(page->getSoftkeys()[4].enabled);
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("NAME Copy", reply, sizeof(reply)));
    Press(4);
    Press(1);
    ASSERT_EQ(transfers.size(), 1u);
    EXPECT_EQ(transfers[0].op, BANK_COPY_SLOT);
    EXPECT_EQ(transfers[0].source_slot, 0);
    EXPECT_EQ(transfers[0].destination_slot, 1);
}

TEST_F(BankPageTest, SlotToolsLongNamesFitAndIdlePollingDoesNotRepaint) {
    std::strcpy(status.name, "WWWWWWWWWWWWWWWWWWWWWWW");
    std::strcpy(status.instrument, "WWWWWWWWWWWWWWWWWWWWWWW");
    Advance(5);
    Press(5, true);
    Press(3);
    Advance(4);
    lv_obj_update_layout(page->root());
    auto* heading = lv_obj_get_child(page->root(), 0);
    auto* field = lv_obj_get_child(page->root(), 1);
    EXPECT_LT(lv_obj_get_y(heading) + lv_obj_get_height(heading), lv_obj_get_y(field));
    Preview("WAVEX_BANK_TOOLS_PREVIEW");
    Advance(5);
    const auto settled = flushes;
    Advance(50);
    EXPECT_EQ(flushes, settled);
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("NAME WWWWWWWWWWWWWWWWWWWWWWW", reply, sizeof(reply)));
    Press(5);
    Preview("WAVEX_BANK_CONFIRM_PREVIEW");
    EXPECT_EQ(page->getSoftkeys()[1].label, "Confirm");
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
TEST_F(BankPageTest, NameSheetOpensOnFieldTapAndClosesOnCancel) {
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
    EXPECT_EQ(page->getSoftkeys()[0].label, "Back");
}

TEST_F(BankPageTest, ProjectMapUsesFreshNumberAndRevisionAndNeverReplaysMutation) {
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("MAP", reply, sizeof(reply)));
    Advance(5);
    Press(2);  // MSB +
    Advance(5);
    Press(4);  // LSB +
    Advance(5);
    map_status.revision = 27;
    Advance(5);
    Press(5);
    ASSERT_EQ(map_mutations.size(), 1u);
    EXPECT_EQ(map_mutations[0].number, 129);
    EXPECT_EQ(map_mutations[0].revision, 27u);
    EXPECT_EQ(map_mutations[0].op, BANK_MAP_ASSIGN);
    alive = false;
    Advance(20);
    alive = true;
    Advance(120);
    EXPECT_EQ(map_mutations.size(), 1u);
    EXPECT_TRUE(mutations.empty());
}
TEST_F(BankPageTest, ProjectMapClearAndIdlePollingDoNotChangeTracks) {
    char reply[32];
    ASSERT_TRUE(page->consoleCommand("MAP", reply, sizeof(reply)));
    std::strcpy(map_status.name, "Studio kit");
    Advance(5);
    Press(5, true);
    ASSERT_EQ(map_mutations.size(), 1u);
    EXPECT_EQ(map_mutations[0].op, BANK_MAP_CLEAR);
    map_status.completed_request_id = map_mutations[0].request_id;
    map_status.completed_op = BANK_MAP_CLEAR;
    map_status.name[0] = 0;
    Advance(10);
    const auto before = flushes;
    Advance(30);
    EXPECT_EQ(flushes, before);
    EXPECT_TRUE(mutations.empty());
    EXPECT_TRUE(transfers.empty());
    Preview("WAVEX_BANK_MAP_PREVIEW");
}
