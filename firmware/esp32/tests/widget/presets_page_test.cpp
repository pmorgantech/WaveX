#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_track.h"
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
        Bind(6, 0);
        Bind(1, 1);
        generation = 1;
        ops.clear();
        gets.clear();
        status_ready = false;
        pool_reads = 0;
        wavex_ui::editors_opened = wavex_ui::pools_opened = wavex_ui::pickers_opened = 0;
        wavex_ui::picker_chosen = nullptr;
        wavex_ui::setCurrentTrack(2);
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
std::shared_ptr<UIPage> createPresetEditPage(uint8_t slot, uint32_t id) {
    ++editors_opened;
    editor_slot = slot;
    editor_id = id;
    return std::make_shared<Root>();
}
std::shared_ptr<UIPage> createPoolPage() {
    ++pools_opened;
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
    EXPECT_TRUE(Has("presetcount=4"));
    Command("FOCUS 2");
    Advance(3);
    EXPECT_TRUE(Has("presetname=Layered_keys"));
    ASSERT_FALSE(gets.empty());  // its refs are read with a GET for that slot
    EXPECT_EQ(gets.back().op, PRESET_EDIT_GET);
    EXPECT_EQ(gets.back().slot, 1);
    EXPECT_GT(pool_reads, 0u);  // and the Voice Pool page that holds their names
    Preview("WAVEX_PRESETS_PREVIEW");
    // Empty slot: nothing to assign or edit, but New is offered.
    Command("FOCUS 3");
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    EXPECT_TRUE(page->getSoftkeys()[5].enabled);
    EXPECT_EQ(Label(5), "New...");
}

TEST_F(PresetsPageTest, AssignPicksATrackAndNamesWhatItReplaces) {
    Command("FOCUS 18");  // Pad stack, played by nobody
    Advance(2);
    EXPECT_TRUE(Has("presetpage=2")) << State();
    Press(1);  // Assign...
    EXPECT_TRUE(Has("presetmode=1"));
    EXPECT_TRUE(Has("presettrack=3"));  // starts at the selected Track
    EXPECT_EQ(Label(5), "Assign to T3");
    Preview("WAVEX_PRESETS_ASSIGN_PREVIEW");
    Press(5);
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, PRESET_ASSIGN);
    EXPECT_EQ(ops[0].slot, 17);
    EXPECT_EQ(ops[0].id, 518u);
    EXPECT_EQ(ops[0].revision, 4u);
    EXPECT_EQ(ops[0].track, 2);
    EXPECT_EQ(ops[0].track_id, 0u);  // T3 plays nothing now
    EXPECT_EQ(ops[0].flags, 0);
    EXPECT_TRUE(Has("presetpending=1"));
    Answer();
    Advance(5);
    EXPECT_TRUE(Has("presetpending=0"));

    // T7 plays Drums: replacing it is named, and the key itself confirms it.
    Press(1);
    Command("TRACK 7");
    EXPECT_EQ(Label(5), "Replace on T7");
    Press(5);
    ASSERT_EQ(ops.size(), 2u);
    EXPECT_EQ(ops[1].op, PRESET_ASSIGN);
    EXPECT_EQ(ops[1].track, 6);
    EXPECT_EQ(ops[1].track_id, 501u);  // the Preset T7 plays now
    EXPECT_EQ(ops[1].flags, PRESET_CONFIRM);
    Answer(PRESET_STALE);
    Advance(5);
    EXPECT_TRUE(Has("presetpending=0"));

    // T2 already plays "Layered keys": choosing it again unassigns.
    Command("FOCUS 2");
    Advance(2);
    Press(1);
    Command("TRACK 2");
    EXPECT_EQ(Label(5), "Unassign T2");
    Press(5);
    ASSERT_EQ(ops.size(), 3u);
    EXPECT_EQ(ops[2].op, PRESET_UNASSIGN);
    EXPECT_EQ(ops[2].track, 1);
    EXPECT_EQ(ops[2].slot, 1);
    EXPECT_EQ(ops[2].id, 502u);
    // Cancel leaves the Tracks alone.
    Answer();
    Advance(5);
    Press(1);
    Press(0);
    EXPECT_TRUE(Has("presetmode=0"));
    EXPECT_EQ(ops.size(), 3u);
}

TEST_F(PresetsPageTest, NewEmptyNamesItAndFillsTheFocusedEmptySlot) {
    Command("FOCUS 3");  // empty
    Press(5);            // New...
    Command("NAME Bass stack");
    Press(5);  // sheet Confirm
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, PRESET_NEW);
    EXPECT_EQ(ops[0].dest, 2);
    EXPECT_EQ(ops[0].voice, PRESET_NONE);
    EXPECT_EQ(ops[0].track, PRESET_NONE);
    EXPECT_STREQ(ops[0].name, "Bass stack");
    Answer(PRESET_OK, 2);
    Advance(5);
    EXPECT_TRUE(Has("presetfocus=3"));
    // On an occupied slot the new Preset goes to the first free one.
    Command("FOCUS 1");
    Press(5);
    Command("NAME Other");
    Press(5);
    ASSERT_EQ(ops.size(), 2u);
    EXPECT_EQ(ops[1].dest, PRESET_FIRST_FREE);
}

TEST_F(PresetsPageTest, NewFromVoiceOpensTheVoicePickerThenCreatesOnceTheViewIsFresh) {
    Command("FOCUS 3");  // empty
    Press(1, true);      // New from Voice...
    EXPECT_EQ(wavex_ui::pickers_opened, 1u);
    ASSERT_TRUE(wavex_ui::picker_chosen);
    EXPECT_NE(wavex_ui::picker_prompt.find("Voice"), std::string::npos);
    // The picker closes, this page is re-entered, and only then is it told.
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::picker_chosen(9);
    EXPECT_TRUE(ops.empty());  // not before the Pool has been read again
    Advance(4);
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, PRESET_NEW);
    EXPECT_EQ(ops[0].voice, 9);
    EXPECT_EQ(ops[0].track, PRESET_NONE);  // no Track is touched
    EXPECT_EQ(ops[0].dest, 2);
    EXPECT_EQ(ops[0].name[0], 0);  // the Daisy names it after the Voice
}

TEST_F(PresetsPageTest, DuplicateRenameAndRemoveNameThePresetTheyChange) {
    Command("FOCUS 2");
    Press(3);  // Duplicate
    ASSERT_EQ(ops.size(), 1u);
    EXPECT_EQ(ops[0].op, PRESET_DUPLICATE);
    EXPECT_EQ(ops[0].slot, 1);
    EXPECT_EQ(ops[0].id, 502u);
    EXPECT_EQ(ops[0].dest, PRESET_FIRST_FREE);
    EXPECT_STREQ(ops[0].name, "Layered keys");
    Answer(PRESET_OK, 2);
    Advance(5);
    EXPECT_TRUE(Has("presetfocus=3"));  // on the copy

    Command("FOCUS 2");
    Press(4);  // Rename...
    Command("NAME Keys v2");
    Press(5);
    ASSERT_EQ(ops.size(), 2u);
    EXPECT_EQ(ops[1].op, PRESET_RENAME);
    EXPECT_EQ(ops[1].revision, 4u);
    EXPECT_STREQ(ops[1].name, "Keys v2");
    Answer();
    Advance(5);

    Command("FOCUS 1");
    Press(2, true);  // Remove...: Drums is played by T7
    EXPECT_TRUE(Has("presetmode=2"));
    Preview("WAVEX_PRESETS_REMOVE_PREVIEW");
    Press(0);  // Cancel
    EXPECT_EQ(ops.size(), 2u);
    Press(2, true);
    Press(5);
    ASSERT_EQ(ops.size(), 3u);
    EXPECT_EQ(ops[2].op, PRESET_REMOVE);
    EXPECT_EQ(ops[2].id, 501u);
    EXPECT_EQ(ops[2].flags, PRESET_CONFIRM);
}

TEST_F(PresetsPageTest, EditOpensTheEditorOnTheFocusedPreset) {
    Command("FOCUS 18");
    Advance(2);
    Press(2);  // Edit
    EXPECT_EQ(wavex_ui::editors_opened, 1u);
    EXPECT_EQ(wavex_ui::editor_slot, 17);
    EXPECT_EQ(wavex_ui::editor_id, 518u);
    wavex_ui::UINavigator::instance().pop();
    Press(3, true);  // Voices
    EXPECT_EQ(wavex_ui::pools_opened, 1u);
    wavex_ui::UINavigator::instance().pop();
}

TEST_F(PresetsPageTest, DuplicatingIsRefusedWhenAllSlotsAreInUse) {
    for (uint8_t slot = 0; slot < 128; ++slot)
        if (!presets[slot].id)
            Preset(slot, 600u + slot, "Filler", PRESET_TYPE_MELODIC, {});
    ++generation;
    Advance(5);
    Command("FOCUS 1");
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);
    EXPECT_FALSE(page->getShiftedSoftkeys()[1].enabled);
}

TEST_F(PresetsPageTest, OpenedFromTheTrackPageItStartsOnThePresetTheTrackPlays) {
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::setCurrentTrack(1);  // T2 plays "Layered keys"
    page = std::make_shared<wavex_ui::UIPresetsPage>(true);
    wavex_ui::UINavigator::instance().push(page);
    Advance(10);
    EXPECT_TRUE(Has("presetfocus=2")) << State();
    EXPECT_NE(std::string(page->contextLine()).find("Track 2"), std::string::npos);
    Press(1);
    EXPECT_TRUE(Has("presettrack=2"));
    EXPECT_EQ(Label(5), "Unassign T2");
    wavex_ui::UINavigator::instance().pop();
    wavex_ui::UINavigator::instance().push(std::make_shared<Root>());  // for TearDown's pop
}
