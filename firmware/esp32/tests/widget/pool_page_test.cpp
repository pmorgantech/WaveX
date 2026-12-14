#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pool_page.h"
#include "ui/ui_presets_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
unsigned presets_opened = 0;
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
        pool_status_ready = false;
        preset_status_ready = false;
        wavex_ui::setCurrentTrack(2);
        wavex_ui::followCurrentTrack();
        wavex_ui::clearCurrentVoice();
        wavex_ui::presets_opened = 0;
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
    // NAV_A (EncoderLeft/Right), NAV_B (EncoderUp/Down) and the two pushes.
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
std::shared_ptr<UIPage> createPresetsPage(bool) {
    ++presets_opened;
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
    EXPECT_EQ(Label(5), "Assign...");
    Press(5);  // Assign...
    EXPECT_TRUE(Has("poolmode=1"));
    EXPECT_TRUE(Has("pooltrack=3"));  // starts at the selected Track
    EXPECT_EQ(Label(5), "Assign to T3");
    // The encoders pick the Track: no < Track / Track > keys. Only Cancel and the commit.
    for (unsigned i = 1; i < 5; ++i)
        EXPECT_TRUE(page->getSoftkeys()[i].label.empty()) << i;
    EXPECT_TRUE(page->getShiftedSoftkeys()[5].label.empty());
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
    Press(5);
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
    Press(5);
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
    Press(1, true);  // Shift > Copy/Move...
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
    Press(1, true);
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
    Press(3);  // Duplicate
    ASSERT_EQ(ops.size(), 2u);
    EXPECT_EQ(ops[1].op, POOL_DUPLICATE);
    EXPECT_EQ(ops[1].dest, POOL_FIRST_FREE);
    EXPECT_EQ(ops[1].dest_id, 0u);
    EXPECT_STREQ(ops[1].name, "Strings");
}

TEST_F(PoolPageTest, NewSoundsFillTheFocusedEmptySlotAndThereIsNoVoiceExport) {
    Command("FOCUS 3");  // empty
    Press(2);            // New Kit...
    Command("NAME Drums");
    Press(5);  // sheet Confirm
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, POOL_NEW);
    EXPECT_EQ(ops[0].mode, POOL_MODE_KIT);
    EXPECT_EQ(ops[0].dest, 2);
    EXPECT_STREQ(ops[0].name, "Drums");
    Answer(POOL_OK, 2);
    Advance(5);
    // A Bank holds Presets (Stage 6c): the shifted row has no Export, and the
    // Presets page owns Bank import and Save as Bank. Shift holds only the rare or
    // destructive actions; the New keys are on the normal row.
    const auto shifted = page->getShiftedSoftkeys();
    for (const auto& key: shifted)
        EXPECT_NE(key.label, "Export...");
    EXPECT_EQ(shifted[1].label, "Copy/Move...");
    EXPECT_EQ(shifted[4].label, "Remove...");
    EXPECT_EQ(Label(1), "New Keys...");
    EXPECT_EQ(Label(2), "New Kit...");
}

TEST_F(PoolPageTest, ImportOffersOnlyAFileForAnEmptyFocusedSlotAndCancelReturnsToBrowse) {
    Command("FOCUS 3");  // slot 2 (0-based) is empty in the fixture
    EXPECT_EQ(Label(5), "Import...");
    Press(5);  // Import...
    EXPECT_TRUE(Has("poolmode=5"));
    Press(0);  // Cancel
    EXPECT_TRUE(Has("poolmode=0"));

    Command("FOCUS 1");  // occupied slot keeps the Assign label
    EXPECT_EQ(Label(5), "Assign...");

    Command("FOCUS 3");
    Press(5);
    Press(3);  // From file...
    EXPECT_EQ(wavex_ui::voice_imports_opened, 1u);
    EXPECT_EQ(wavex_ui::voice_import_slot, 2);
    EXPECT_TRUE(Has("poolmode=0"));
    wavex_ui::UINavigator::instance().pop();  // the pushed voice browser

    // Banks hold Presets, so there is no "From Bank..." on the Voices page.
    Command("FOCUS 3");
    Press(5);
    EXPECT_TRUE(page->getSoftkeys()[4].label.empty());
    EXPECT_TRUE(page->getShiftedSoftkeys()[3].label.empty());
    Press(0);
}

TEST_F(PoolPageTest, AGenerationChangeRereadsBeforeCommands) {
    Command("FOCUS 5");
    Sound(4, 205, "Rhodes 2", POOL_MODE_KEYS, 0);  // changed behind the view
    ++generation;
    Advance(5);
    EXPECT_TRUE(Has("poolname=Rhodes_2")) << State();
    Press(3);  // Duplicate
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].id, 205u);
    alive = false;
    Advance(2);
    EXPECT_TRUE(Has("poolready=0"));
    alive = true;
    Advance(5);
    // Presets is the PRESET mode key now, not a softkey of this page.
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Presets");
}

// The Pool has eight pages of sixteen. NAV_A walks one slot and crosses the page edge; NAV_B
// moves a whole page to the same cell; the page strip is the touch route. No softkey pages.
TEST_F(PoolPageTest, EncodersCrossAllEightPagesAndNoSoftkeyPagesThePool) {
    for (const auto& key: page->getSoftkeys()) {
        EXPECT_EQ(key.label.find("Page"), std::string::npos) << key.label;
        EXPECT_NE(key.label, "Back");
    }
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
    EXPECT_TRUE(Has("poolpage=1")) << State();
    EXPECT_TRUE(Has("poolfocus=1"));
    TurnA(1);
    EXPECT_TRUE(Has("poolfocus=2")) << State();
    TurnA(-1);
    TurnA(-1);  // wraps to the last slot of the last page
    EXPECT_TRUE(Has("poolfocus=128")) << State();
    EXPECT_TRUE(Has("poolpage=8"));
    TurnA(1);
    EXPECT_TRUE(Has("poolfocus=1"));
    for (unsigned i = 0; i < 16; ++i)
        TurnA(1);  // 16 detents: the next page's first cell
    EXPECT_TRUE(Has("poolfocus=17")) << State();
    EXPECT_TRUE(Has("poolpage=2"));
    TurnB(1);  // a page at a time, same cell
    EXPECT_TRUE(Has("poolfocus=33")) << State();
    EXPECT_TRUE(Has("poolpage=3"));
    TurnB(-2);
    EXPECT_TRUE(Has("poolfocus=1")) << State();
    TurnB(-1);
    EXPECT_TRUE(Has("poolfocus=113"));  // wraps to the last page
    EXPECT_TRUE(Has("poolpage=8"));
}

TEST_F(PoolPageTest, TheNavBPushAndTheNavAPushBothOpenTheFocusedSound) {
    unsigned opened = 0;
    wavex_ui::UINavigator::instance().setModeFactory(wavex_ui::UiMode::Voice, [&opened] {
        ++opened;
        return std::make_shared<Root>();
    });
    Command("FOCUS 5");
    Push(wavex_ui::PanelKey::NavBPush);
    EXPECT_EQ(opened, 1u);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 4);
    page = std::make_shared<wavex_ui::UIPoolPage>();
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    Command("FOCUS 5");
    Push(wavex_ui::PanelKey::NavAPush);
    EXPECT_EQ(opened, 2u);
    // On an empty slot a push offers the import instead.
    page = std::make_shared<wavex_ui::UIPoolPage>();
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    Command("FOCUS 3");
    Push(wavex_ui::PanelKey::NavBPush);
    EXPECT_TRUE(Has("poolmode=5")) << State();
}

TEST_F(PoolPageTest, AssignPicksTheTrackByEncoderAndAPushAssigns) {
    Command("FOCUS 5");
    Press(5);  // Assign...
    ASSERT_TRUE(Has("poolmode=1"));
    EXPECT_TRUE(Has("pooltrack=3"));
    TurnA(1);
    EXPECT_TRUE(Has("pooltrack=4")) << State();
    TurnA(-2);
    EXPECT_TRUE(Has("pooltrack=2"));
    TurnB(1);  // a row of the four-by-four picker
    EXPECT_TRUE(Has("pooltrack=6")) << State();
    TurnB(-2);
    EXPECT_TRUE(Has("pooltrack=14")) << State();  // wraps
    TurnA(-14);
    EXPECT_TRUE(Has("pooltrack=16")) << State();
    Push(wavex_ui::PanelKey::NavBPush);  // the commit key: Assign to T16
    ASSERT_EQ(preset_ops.size(), 1u);
    EXPECT_EQ(preset_ops[0].op, PRESET_NEW);
    EXPECT_EQ(preset_ops[0].track, 15);
    // Assign mode is a prompt: Cancel in slot 0, the commit in slot 5, nothing else.
    AnswerPreset();
    Advance(5);
    Press(5);
    EXPECT_EQ(Label(0), "Cancel");
    for (unsigned i = 1; i < 5; ++i)
        EXPECT_TRUE(page->getSoftkeys()[i].label.empty()) << i;
}

TEST_F(PoolPageTest, TheShiftRowIsEmptyInEveryPromptAndPickerState) {
    Command("FOCUS 1");
    for (const auto& key: page->getShiftedSoftkeys())  // Browse: copy/move and remove only
        EXPECT_TRUE(key.label.empty() || key.label == "Copy/Move..." || key.label == "Remove...");
    Press(4, true);  // Remove... prompt: Cancel 0, Remove 5
    EXPECT_EQ(Label(0), "Cancel");
    EXPECT_EQ(Label(5), "Remove");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    Press(0);
    Press(1, true);  // Place
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
    Press(0);
    Command("FOCUS 3");
    Press(5);  // Import
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
}

// Touch reaches every page through the strip under the cards, on the same cell.
TEST_F(PoolPageTest, ThePageStripIsTheTouchRouteToTheOtherPages) {
    Command("FOCUS 5");
    Advance(2);
    // Tapping page 2's number lands on the same cell of that page.
    ASSERT_NE(page->root(), nullptr);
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
    EXPECT_TRUE(Has("poolpage=2")) << State();
    EXPECT_TRUE(Has("poolfocus=21")) << State();
    lv_buttonmatrix_set_selected_button(matrix, 7);
    lv_obj_send_event(matrix, LV_EVENT_VALUE_CHANGED, nullptr);
    Advance(2);
    EXPECT_TRUE(Has("poolpage=8")) << State();
}

// EDIT on the Voices list (decision 17): the focused Voice becomes the cursor Voice and
// Voice -> Osc opens. Select does the same, and nothing else on this page claims Select.
TEST_F(PoolPageTest, EditSetsTheCursorVoiceAndOpensTheOscTab) {
    unsigned opened = 0;
    wavex_ui::UINavigator::instance().setModeFactory(wavex_ui::UiMode::Voice, [&opened] {
        ++opened;
        return std::make_shared<Root>();
    });
    Command("FOCUS 5");
    ASSERT_TRUE(page->canEdit());
    EXPECT_TRUE(page->onEdit());
    EXPECT_EQ(opened, 1u);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 4);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 105u);
    EXPECT_EQ(wavex_ui::UINavigator::instance().activeMode(), wavex_ui::UiMode::Voice);
    // The mode replaced the stack; put the page back for TearDown.
    page = std::make_shared<wavex_ui::UIPoolPage>();
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    Command("FOCUS 18");
    Advance(10);  // the second page of the Pool is read
    wavex_ui::InputEvent select{};
    select.type = wavex_ui::InputType::ButtonPress;
    select.source_id = static_cast<uint8_t>(wavex_ui::PanelKey::NavAPush);
    page->onInput(select);
    EXPECT_EQ(opened, 2u);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 17);
    page = std::make_shared<wavex_ui::UIPoolPage>();
    wavex_ui::UINavigator::instance().push(page);
}

// An empty slot has nothing to edit: EDIT is unavailable (its LED stays dark).
TEST_F(PoolPageTest, EditIsUnavailableOnAnEmptySlot) {
    Command("FOCUS 3");
    EXPECT_FALSE(page->canEdit());
    EXPECT_FALSE(page->onEdit());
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
    EXPECT_TRUE(Has("poolmode=6")) << State();  // Pick
    EXPECT_STREQ(page->contextLine(), "Pick a Voice for the layer");
    auto keys = page->getSoftkeys();
    EXPECT_EQ(Label(0), "Cancel");
    EXPECT_EQ(Label(5), "Choose");
    for (unsigned i = 1; i < 5; ++i)
        EXPECT_TRUE(keys[i].label.empty()) << i;
    EXPECT_TRUE(page->getShiftedSoftkeys()[5].label.empty());  // a picker has no Shift row
    Command("FOCUS 3");                                        // an empty slot is not a Voice
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    Command("FOCUS 5");
    EXPECT_TRUE(Has("poolmode=6"));  // tapping only focuses
    ASSERT_TRUE(page->getSoftkeys()[5].enabled);
    page->getSoftkeys()[5].onPress();
    EXPECT_EQ(chosen, 4);       // Rhodes, Pool slot 5
    EXPECT_TRUE(closed_first);  // the page that asked is back before it is told
    EXPECT_TRUE(ops.empty());
    EXPECT_TRUE(preset_ops.empty());
    wavex_ui::UINavigator::instance().push(std::make_shared<Root>());  // for TearDown's pop
}

// The Voices page drives the global cursor (Stage 7a): a focused Voice becomes the
// cursor Voice, by slot and boot-scoped id.
TEST_F(PoolPageTest, FocusingAVoiceSetsTheCursorVoiceAndAnEmptySlotLeavesIt) {
    EXPECT_FALSE(wavex_ui::getCurrentVoice().valid());
    Command("FOCUS 5");
    Advance(2);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 4);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 105u);
    EXPECT_STREQ(wavex_ui::getCurrentVoice().name, "Rhodes");
    Command("FOCUS 3");  // empty
    Advance(2);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 4);
    Command("FOCUS 2");  // not on any Track: still selectable
    Advance(2);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 1);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 102u);
}

TEST_F(PoolPageTest, RemovingTheCursorVoiceClearsItButAnotherVoiceDoesNot) {
    Command("FOCUS 2");
    Advance(2);
    ASSERT_EQ(wavex_ui::getCurrentVoice().id, 102u);
    Command("FOCUS 18");  // Strings
    Advance(3);
    ASSERT_EQ(wavex_ui::getCurrentVoice().id, 118u);
    Press(4, true);  // Shift > Remove... Strings (the cursor Voice)
    Press(5);
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, POOL_REMOVE);
    pool[17] = PoolPageEntry{};  // the Daisy removed it
    Answer(POOL_OK, 17);
    Advance(5);
    EXPECT_FALSE(wavex_ui::getCurrentVoice().valid());

    // A Voice that is not the cursor Voice leaves the cursor alone.
    wavex_ui::CursorObject other;
    other.slot = 1;
    other.id = 102;
    wavex_ui::setCurrentVoice(other);
    Command("FOCUS 1");  // focusing moves the cursor; put it back on the other Voice
    Advance(3);
    wavex_ui::setCurrentVoice(other);
    Press(4, true);
    Press(5);
    ASSERT_EQ(ops.size(), 2u);
    pool[0] = PoolPageEntry{};
    Answer(POOL_OK, 0);
    Advance(5);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 102u);
}

TEST_F(PoolPageTest, PickModeBrowsingDoesNotMoveTheCursor) {
    wavex_ui::CursorObject keep;
    keep.slot = 17;
    keep.id = 118;
    wavex_ui::setCurrentVoice(keep);
    wavex_ui::UINavigator::instance().pop();
    page = std::make_shared<wavex_ui::UIPoolPage>([](uint8_t) {}, "Pick");
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    Command("FOCUS 5");
    Advance(3);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 17);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 118u);
}

TEST_F(PoolPageTest, OpeningWithACursorVoiceFocusesItsSlotWithoutMovingTheCursor) {
    wavex_ui::CursorObject voice;
    voice.slot = 17;
    voice.id = 118;
    wavex_ui::setCurrentVoice(voice);
    wavex_ui::UINavigator::instance().pop();
    page = std::make_shared<wavex_ui::UIPoolPage>();
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    EXPECT_TRUE(Has("poolfocus=18")) << State();
    EXPECT_TRUE(Has("poolpage=2"));
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 17);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 118u);
}

namespace {
std::vector<VoicePreviewOpMessage> preview_ops;
VoicePreviewStatusMessage preview_status;
bool preview_auto_reply = true;
unsigned preview_ons = 0, preview_offs = 0;
}  // namespace
esp_err_t inter_mcu_send_voice_preview(const VoicePreviewOpMessage& m) {
    EXPECT_TRUE(IsValidVoicePreviewOp(m));
    preview_ops.push_back(m);
    if (preview_auto_reply)
        preview_status = {m.boot_id,
                          m.request_id,
                          m.session,
                          m.op,
                          0,
                          uint8_t(m.op != VOICE_PREVIEW_CANCEL && m.op != VOICE_PREVIEW_USE)};
    return ESP_OK;
}
bool inter_mcu_get_voice_preview(VoicePreviewStatusMessage* out) {
    *out = preview_status;
    return true;
}
esp_err_t inter_mcu_send_note_on_track(uint8_t, uint8_t, uint8_t) {
    ++preview_ons;
    return ESP_OK;
}
esp_err_t inter_mcu_send_note_off_track(uint8_t, uint8_t) {
    ++preview_offs;
    return ESP_OK;
}

TEST_F(PoolPageTest, PreviewPlaysKeysAndCancelsWithoutPresetMutation) {
    wavex_ui::UINavigator::instance().pop();
    preview_ops.clear();
    preview_auto_reply = true;
    preview_ons = preview_offs = 0;
    PresetEditOpMessage target;
    target.slot = 4;
    target.id = 91;
    target.revision = 7;
    target.index = 2;
    page = std::make_shared<wavex_ui::UIPoolPage>(target);
    wavex_ui::UINavigator::instance().push(page);
    Advance(4);
    ASSERT_TRUE(Has("preview=1")) << State();
    ASSERT_FALSE(preview_ops.empty());
    EXPECT_EQ(preview_ops.front().op, VOICE_PREVIEW_SELECT);
    EXPECT_EQ(preview_ops.front().preset_id, 91u);
    EXPECT_EQ(preview_ops.front().preset_revision, 7u);
    EXPECT_EQ(preview_ops.front().index, 2);
    // Cancel, Preview, Audition, Octave +, Use: no Page > key (the encoders cross pages).
    EXPECT_EQ(Label(0), "Cancel");
    EXPECT_EQ(Label(1), "Preview");
    EXPECT_EQ(Label(2), "Audition");
    EXPECT_EQ(Label(3), "Octave +");
    EXPECT_TRUE(Label(4).empty());
    EXPECT_EQ(Label(5), "Use");
    EXPECT_TRUE(page->getShiftedSoftkeys()[5].label.empty());
    page->onInput({wavex_ui::InputType::KeyPress, uint8_t(wavex_ui::PanelKey::Pad1)});
    EXPECT_EQ(preview_ons, 1u);
    Command("FOCUS 2");
    EXPECT_EQ(preview_offs, 1u);
    Advance(4);
    EXPECT_TRUE(Has("preview=1"));
    EXPECT_TRUE(preset_ops.empty());
    EXPECT_TRUE(ops.empty());
    Preview("WAVEX_PREVIEW_PICKER_PPM");
    page->onExit();
    EXPECT_EQ(preview_ops.back().op, VOICE_PREVIEW_CANCEL);
}
TEST_F(PoolPageTest, PreviewUseWaitsForMatchingReplyAndNeverReplaysOnTimeout) {
    wavex_ui::UINavigator::instance().pop();
    preview_ops.clear();
    preview_auto_reply = true;
    PresetEditOpMessage target;
    target.id = 91;
    target.revision = 7;
    page = std::make_shared<wavex_ui::UIPoolPage>(target);
    wavex_ui::UINavigator::instance().push(page);
    Advance(4);
    ASSERT_TRUE(Has("preview=1"));
    preview_auto_reply = false;
    Press(5);
    EXPECT_FALSE(page->canLeave());
    EXPECT_EQ(preview_ops.back().op, VOICE_PREVIEW_USE);
    Advance(15);
    EXPECT_TRUE(page->canLeave());
    EXPECT_FALSE(Has("preview=1"));
    unsigned uses = 0;
    for (const auto& op: preview_ops)
        uses += op.op == VOICE_PREVIEW_USE;
    EXPECT_EQ(uses, 1u);
    preview_auto_reply = true;
}
TEST_F(PoolPageTest, PreviewReconnectDoesNotResumeOrCommit) {
    wavex_ui::UINavigator::instance().pop();
    preview_ops.clear();
    preview_auto_reply = true;
    PresetEditOpMessage target;
    target.id = 91;
    target.revision = 7;
    page = std::make_shared<wavex_ui::UIPoolPage>(target);
    wavex_ui::UINavigator::instance().push(page);
    Advance(4);
    ASSERT_TRUE(Has("preview=1"));
    const auto saved = test_sample_session;
    ++test_sample_session.epoch;
    Advance(4);
    EXPECT_FALSE(Has("preview=1"));
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    const auto count = preview_ops.size();
    Advance(20);
    EXPECT_EQ(preview_ops.size(), count);
    test_sample_session = saved;
}

// A Daisy that reboots within the link timeout never drops the link, and its Pool
// generation can restart at the same number. The new boot epoch alone must throw
// away the pages read from the old boot.
TEST_F(PoolPageTest, ANewBackendBootDropsPagesReadFromThePreviousBoot) {
    Command("FOCUS 18");  // page 2; page 1 stays cached
    Advance(5);
    EXPECT_TRUE(Has("poolname=Strings")) << State();
    Sound(0, 301, "New boot kick", POOL_MODE_KIT, 0);
    const auto saved = test_sample_session;
    ++test_sample_session.epoch;
    Advance(5);
    Command("FOCUS 1");
    EXPECT_FALSE(Has("poolname=Kick_909")) << State();
    Advance(5);
    EXPECT_TRUE(Has("poolname=New_boot_kick")) << State();
    test_sample_session = saved;
}
