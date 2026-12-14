#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pool_page.h"
#include "ui/ui_preset_edit_page.h"

#include <algorithm>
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
unsigned voice_pages = 0, pickers = 0;
uint8_t voice_page_slot = 0xFF;
uint32_t voice_page_id = 0;
std::function<void(uint8_t)> picker_chosen;
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0;
bool alive = true;
// The Daisy's copy of the Preset being edited, and what it was asked.
PresetEditSyncMessage daisy;
PresetEditSyncMessage reply;
std::vector<PresetEditOpMessage> ops;
uint8_t force_error = 0;
bool answer = true;
PoolPageReqMessage pool_query;
PoolPageEntry voices[128];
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
    std::snprintf(voices[slot].name, sizeof(voices[slot].name), "%s", name);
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
class PresetEditPageTest : public ::testing::Test {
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
        answer = true;
        force_error = 0;
        for (auto& voice: voices)
            voice = PoolPageEntry{};
        Voice(2, "Kick 909");
        Voice(4, "Rhodes");
        Voice(9, "Strings");
        for (uint8_t t = 0; t < 16; ++t)
            bindings[t] = TrackBindingMessage(t, TRACK_BINDING_EMPTY);
        daisy = PresetEditSyncMessage{};
        daisy.id = 0x518;
        daisy.revision = 4;
        daisy.slot = 17;
        daisy.count = 2;
        std::strcpy(daisy.name, "Pad stack");
        daisy.refs[0].voice = 9;
        daisy.refs[1].voice = 4;
        daisy.refs[1].key_lo = 60;
        reply = PresetEditSyncMessage{};
        ops.clear();
        wavex_ui::voice_pages = wavex_ui::pickers = 0;
        wavex_ui::voice_page_slot = 0xFF;
        wavex_ui::voice_page_id = 0;
        wavex_ui::picker_chosen = nullptr;
        // Edit Voice jumps to Voice -> Osc, which edits the cursor Voice: the mode opens on it.
        wavex_ui::UINavigator::instance().setModeFactory(wavex_ui::UiMode::Voice, [] {
            ++wavex_ui::voice_pages;
            wavex_ui::voice_page_slot = wavex_ui::getCurrentVoice().slot;
            wavex_ui::voice_page_id = wavex_ui::getCurrentVoice().id;
            return std::make_shared<Root>();
        });
        wavex_ui::setCurrentTrack(0);
        wavex_ui::followCurrentTrack();
        wavex_ui::clearCurrentVoice();
        wavex_ui::clearCurrentPreset();
        Play(5);  // Track 6 plays this Preset
        Open();
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Play(uint8_t track) {
        bindings[track] = TrackBindingMessage(track, TRACK_BINDING_PATCH);
        bindings[track].preset_slot = 17;
        bindings[track].preset_id = daisy.id;
    }
    void Open() {
        page = std::make_shared<wavex_ui::UIPresetEditPage>(17, 0x518);
        wavex_ui::UINavigator::instance().push(page);
        Advance(6);
    }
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
        char out[16];
        ASSERT_TRUE(page->consoleCommand(command, out, sizeof(out))) << command;
        Advance(1);
    }
    std::string Label(unsigned i, bool shifted = false) {
        return (shifted ? page->getShiftedSoftkeys() : page->getSoftkeys())[i].label;
    }
    std::string State() {
        char out[640];
        const size_t n = page->consoleState(out, sizeof(out), 0);
        return std::string(out, n);
    }
    bool Has(const char* kv) { return State().find(kv) != std::string::npos; }
    // The edit ops, without the periodic reads.
    std::vector<PresetEditOpMessage> Edits() {
        std::vector<PresetEditOpMessage> edits;
        for (const auto& op: ops)
            if (op.op != PRESET_EDIT_GET)
                edits.push_back(op);
        return edits;
    }
    std::shared_ptr<wavex_ui::UIPresetEditPage> page;
};
// The Daisy applying one edit to its Preset, or refusing it.
void Handle(const PresetEditOpMessage& op) {
    uint8_t error = 0;
    if (op.op != PRESET_EDIT_GET) {
        if (op.id != daisy.id || op.revision != daisy.revision)
            error = PRESET_STALE;
        else if (force_error)
            error = force_error;
        else {
            switch (op.op) {
                case PRESET_EDIT_SET_REF:
                    if (op.index > daisy.count || op.index >= 8)
                        error = PRESET_BAD_REF;
                    else {
                        daisy.refs[op.index] = op.ref;
                        daisy.count = std::max<uint8_t>(daisy.count, op.index + 1);
                    }
                    break;
                case PRESET_EDIT_REMOVE_REF:
                    for (uint8_t i = op.index; i + 1 < daisy.count; ++i)
                        daisy.refs[i] = daisy.refs[i + 1];
                    --daisy.count;
                    break;
                case PRESET_EDIT_SET_GLOBALS:
                    daisy.master_volume = op.master_volume;
                    daisy.effect_send = op.effect_send;
                    daisy.transpose = op.transpose;
                    break;
                default:
                    daisy.type = op.type;
            }
        }
        if (!error)
            ++daisy.revision;
    }
    reply = daisy;
    reply.request_id = op.request_id;
    reply.error = error;
}
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_preset_edit(const PresetEditOpMessage& request) {
    if (!IsValidPresetEditOp(request))
        return -1;
    ops.push_back(request);
    if (answer)
        Handle(request);
    return ESP_OK;
}
bool inter_mcu_get_preset_edit_sync(PresetEditSyncMessage* out) {
    *out = reply;
    return reply.request_id != 0;
}
esp_err_t inter_mcu_request_pool_page(const PoolPageReqMessage& request) {
    pool_query = request;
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
PresetEditOpMessage preview_target;
std::shared_ptr<UIPage> createVoicePreviewPickerPage(const PresetEditOpMessage& target) {
    ++pickers;
    preview_target = target;
    return std::make_shared<Root>();
}
}  // namespace wavex_ui

TEST_F(PresetEditPageTest, ReadsThePresetAndShowsItsRefs) {
    EXPECT_TRUE(Has("editready=1")) << State();
    EXPECT_TRUE(Has("editcount=2"));
    EXPECT_TRUE(Has("editrow=1"));
    EXPECT_TRUE(Has("editkeylo=0"));
    EXPECT_TRUE(Has("editvol=100"));
    EXPECT_NE(std::string(page->contextLine()).find("Pad stack"), std::string::npos);
    ASSERT_FALSE(ops.empty());
    EXPECT_EQ(ops[0].op, PRESET_EDIT_GET);
    EXPECT_EQ(ops[0].slot, 17);
    Preview("WAVEX_PRESET_EDIT_PREVIEW");
    // A push of either encoder moves to the next ref, wrapping at the end.
    page->onInput(
        {wavex_ui::InputType::ButtonPress, static_cast<uint8_t>(wavex_ui::PanelKey::NavAPush)});
    EXPECT_TRUE(Has("editrow=2"));
    EXPECT_TRUE(Has("editkeylo=60"));
    page->onInput(
        {wavex_ui::InputType::ButtonPress, static_cast<uint8_t>(wavex_ui::PanelKey::NavBPush)});
    EXPECT_TRUE(Has("editrow=1"));
}

TEST_F(PresetEditPageTest, FieldEditsGoToTheDaisyWithTheRevisionAndComeBack) {
    Command("ROW 2");
    Command("ADJUST 4 -30");  // VOLUME
    Command("ADJUST 4 -20");
    Advance(6);
    const auto edits = Edits();
    ASSERT_FALSE(edits.empty());
    EXPECT_EQ(edits[0].op, PRESET_EDIT_SET_REF);
    EXPECT_EQ(edits[0].index, 1);
    EXPECT_EQ(edits[0].id, 0x518u);
    EXPECT_EQ(edits[0].revision, 4u);
    EXPECT_EQ(edits.back().ref.voice, 4);
    EXPECT_FLOAT_EQ(daisy.refs[1].volume, 0.5f);
    EXPECT_EQ(daisy.refs[1].key_lo, 60);
    EXPECT_TRUE(Has("editvol=50")) << State();
    EXPECT_TRUE(Has("editdirty=0"));
    EXPECT_TRUE(Has("editerror=0"));
}

TEST_F(PresetEditPageTest, PresetWideFieldsEditMasterTransposeSendAndType) {
    Command("ADJUST 9 -7");   // TRANSPOSE
    Command("ADJUST 10 25");  // EFFECT SEND (stored, inert)
    Command("ADJUST 8 -50");  // MASTER
    Command("ADJUST 11 1");   // TYPE
    Advance(10);
    EXPECT_EQ(daisy.transpose, -7);
    EXPECT_FLOAT_EQ(daisy.effect_send, 0.25f);
    EXPECT_FLOAT_EQ(daisy.master_volume, 0.5f);
    EXPECT_EQ(daisy.type, PRESET_TYPE_DRUM);
    EXPECT_TRUE(Has("edittype=1"));
    EXPECT_TRUE(Has("edittranspose=-7"));
    EXPECT_TRUE(Has("editsend=25"));
}

TEST_F(PresetEditPageTest, ARefusalIsShownAndTheValuesFallBackToTheDaisys) {
    force_error = PRESET_TOO_MANY_KEYS;
    Command("ADJUST 0 10");  // KEY LO
    Advance(6);
    EXPECT_TRUE(Has("editerror=8")) << State();
    EXPECT_TRUE(Has("editkeylo=0"));  // back to what the Daisy holds
    EXPECT_TRUE(Has("editdirty=0"));
    const auto status = page->headerStatus();
    ASSERT_NE(status.text, nullptr);
    EXPECT_STREQ(status.text, "REFUSED");
    EXPECT_EQ(status.tone, wavex_ui::HeaderTone::Err);
    Preview("WAVEX_PRESET_EDIT_REFUSED_PREVIEW");
    force_error = 0;
    Advance(80);  // the notice clears itself
    EXPECT_TRUE(Has("editerror=0"));
    EXPECT_EQ(page->headerStatus().text, nullptr);
    Command("ADJUST 0 10");
    Advance(6);
    EXPECT_TRUE(Has("editkeylo=10"));
}

// Stage G: Add Voice... 1, Change Voice... 2, Edit Voice 5; Remove ref alone on Shift.
TEST_F(PresetEditPageTest, RowsHaveNoPairsAndRemoveRefIsOnShift) {
    EXPECT_EQ(Label(1), "Add Voice...");
    EXPECT_EQ(Label(2), "Change Voice...");
    EXPECT_EQ(Label(5), "Edit Voice");
    for (unsigned i: {0u, 3u, 4u})
        EXPECT_TRUE(Label(i).empty());
    EXPECT_EQ(Label(1, true), "Remove ref");
    for (unsigned i: {0u, 2u, 3u, 4u, 5u})
        EXPECT_TRUE(Label(i, true).empty());
}

// NAV_A picks the field, NAV_B changes it.
TEST_F(PresetEditPageTest, NavAPicksTheFieldAndNavBChangesIt) {
    Command("ROW 1");
    Command("FIELD 4");
    page->onInput({wavex_ui::InputType::EncoderLeft});
    EXPECT_TRUE(Has("editfield=3")) << State();
    page->onInput({wavex_ui::InputType::EncoderRight});
    page->onInput({wavex_ui::InputType::EncoderRight});
    EXPECT_TRUE(Has("editfield=5"));
    Command("FIELD 4");
    ASSERT_TRUE(Has("editvol=100"));
    page->onInput({wavex_ui::InputType::EncoderDown});
    Advance(6);
    EXPECT_FALSE(Has("editvol=100")) << State();
}

TEST_F(PresetEditPageTest, AddVoiceOpensReversiblePreviewWithoutEditingThePreset) {
    Press(1);
    EXPECT_EQ(wavex_ui::pickers, 1u);
    const auto& target = wavex_ui::preview_target;
    EXPECT_EQ(target.slot, daisy.slot);
    EXPECT_EQ(target.id, daisy.id);
    EXPECT_EQ(target.revision, daisy.revision);
    EXPECT_EQ(target.index, 2);
    EXPECT_TRUE(Edits().empty());
    wavex_ui::UINavigator::instance().pop();
    Advance(8);
    EXPECT_TRUE(Has("editcount=2"));
    EXPECT_TRUE(Edits().empty());
}

TEST_F(PresetEditPageTest, RemoveRefAndTheEightVoiceLimit) {
    Command("ROW 1");
    Press(1, true);  // Remove ref
    Advance(6);
    const auto edits = Edits();
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, PRESET_EDIT_REMOVE_REF);
    EXPECT_EQ(edits[0].index, 0);
    EXPECT_TRUE(Has("editcount=1"));
    // Fill the stack: Add Voice is then refused up front.
    daisy.count = 8;
    for (uint8_t i = 0; i < 8; ++i)
        daisy.refs[i].voice = i;
    ++daisy.revision;
    Advance(8);  // the idle read picks the change up
    EXPECT_TRUE(Has("editcount=8")) << State();
    EXPECT_FALSE(page->getSoftkeys()[1].enabled);
    EXPECT_NE(std::string(page->getSoftkeys()[1].why).find("8"), std::string::npos);
}

TEST_F(PresetEditPageTest, EditVoiceOpensTheVoiceEditorOnTheFocusedRefsVoice) {
    Command("ROW 2");
    Press(5);  // Edit Voice
    EXPECT_EQ(wavex_ui::voice_pages, 1u);
    EXPECT_EQ(wavex_ui::voice_page_slot, 4);  // ref 2 plays the Voice in slot 4
    EXPECT_EQ(wavex_ui::voice_page_id, 1004u);
    EXPECT_EQ(wavex_ui::UINavigator::instance().activeMode(), wavex_ui::UiMode::Voice);
    Open();  // the mode replaced the stack; put the page back for TearDown
}

TEST_F(PresetEditPageTest, RefRowSelectionSetsTheCursorVoiceAndLeavesThePreset) {
    wavex_ui::CursorObject preset;
    preset.slot = 17;
    preset.id = 0x518;
    std::snprintf(preset.name, sizeof(preset.name), "Pad stack");
    wavex_ui::setCurrentPreset(preset, wavex_ui::CursorObject{});
    Command("ROW 2");
    Advance(3);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 4);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 1004u);
    EXPECT_STREQ(wavex_ui::getCurrentVoice().name, "Rhodes");
    EXPECT_EQ(wavex_ui::getCurrentPreset().slot, 17);
    EXPECT_EQ(wavex_ui::getCurrentPreset().id, 0x518u);
    Command("ROW 1");
    Advance(3);
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 9);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 1009u);
    EXPECT_EQ(wavex_ui::getCurrentPreset().slot, 17);
}

TEST_F(PresetEditPageTest, EditVoiceWorksForAPresetNoTrackPlays) {
    bindings[5] = TrackBindingMessage(5, TRACK_BINDING_EMPTY);
    Advance(2);
    const auto key = page->getSoftkeys()[5];
    EXPECT_TRUE(key.enabled) << key.why;
    Press(5);
    EXPECT_EQ(wavex_ui::voice_pages, 1u);
    EXPECT_EQ(wavex_ui::voice_page_slot, 9);  // the first ref's Voice
    EXPECT_EQ(wavex_ui::voice_page_id, 1009u);
    Open();
}

TEST_F(PresetEditPageTest, PotsEditTheFocusedGroupAndShowItsValues) {
    Command("FIELD 5");  // PAN: the MIX group, E1 VOLUME .. E4 FINE
    auto bindings_now = page->encoderBindings();
    EXPECT_STREQ(bindings_now[0].label, "VOLUME");
    EXPECT_STREQ(bindings_now[3].label, "FINE");
    EXPECT_TRUE(bindings_now[1].enabled);
    EXPECT_STREQ(bindings_now[1].value.data(), "C");
    EXPECT_TRUE(wavex_ui::InvokeEncoder(bindings_now, 1, 5, false));  // PAN right
    Advance(6);
    EXPECT_GT(daisy.refs[0].pan, 0.0f);
    Command("FIELD 8");  // the Preset group
    bindings_now = page->encoderBindings();
    EXPECT_STREQ(bindings_now[0].label, "MASTER");
    EXPECT_STREQ(bindings_now[3].label, "TYPE");
    EXPECT_STREQ(bindings_now[3].value.data(), "Melodic");
    EXPECT_TRUE(wavex_ui::InvokeEncoder(bindings_now, 3, 1, false));
    Advance(6);
    EXPECT_EQ(daisy.type, PRESET_TYPE_DRUM);
}

TEST_F(PresetEditPageTest, ASlotReusedUnderTheEditorIsNotEdited) {
    daisy.id = 0x999;  // another Preset now occupies the slot
    daisy.revision = 1;
    Advance(8);
    Command("ADJUST 4 -10");
    Advance(6);
    EXPECT_TRUE(Edits().empty());
    EXPECT_FALSE(Has("editready=1"));
}

TEST_F(PresetEditPageTest, NoRefsMeansTheRefFieldsAreInertButThePresetFieldsEdit) {
    daisy.count = 0;
    ++daisy.revision;
    Advance(8);
    EXPECT_TRUE(Has("editcount=0")) << State();
    EXPECT_FALSE(page->getSoftkeys()[5].enabled);         // Edit Voice
    EXPECT_FALSE(page->getShiftedSoftkeys()[1].enabled);  // Remove ref
    Command("ADJUST 4 -10");
    Advance(4);
    EXPECT_TRUE(Edits().empty());
    Command("ADJUST 9 3");
    Advance(6);
    EXPECT_EQ(daisy.transpose, 3);
}

// Preset -> Edit (decision 19): the editor on the cursor Preset. With none it says so and
// offers nothing; with one it is the same editor, and a different cursor Preset rebuilds it.
TEST_F(PresetEditPageTest, TheEditTabEditsTheCursorPreset) {
    wavex_ui::UINavigator::instance().pop();  // the fixture's page
    wavex_ui::clearCurrentPreset();
    auto tab = wavex_ui::createPresetEditTab();
    wavex_ui::UINavigator::instance().push(tab);
    Advance(3);
    EXPECT_STREQ(tab->contextLine(), "No Preset selected");
    for (const auto& key: tab->getSoftkeys())
        EXPECT_TRUE(key.label.empty());
    wavex_ui::UINavigator::instance().pop();

    wavex_ui::CursorObject preset;
    preset.slot = 17;
    preset.id = 0x518;
    std::snprintf(preset.name, sizeof(preset.name), "Pad stack");
    wavex_ui::setCurrentPreset(preset, wavex_ui::CursorObject{});
    tab = wavex_ui::createPresetEditTab();
    wavex_ui::UINavigator::instance().push(tab);
    Advance(6);
    char out[512] = "";
    tab->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "editslot=18"), nullptr) << out;
    EXPECT_NE(std::strstr(out, "editready=1"), nullptr) << out;
    EXPECT_STREQ(tab->getSoftkeys()[1].label.c_str(), "Add Voice...");
    for (const auto& key: tab->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: tab->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
    // The cursor moves to another Preset (a Track change): the tab edits that one instead.
    wavex_ui::CursorObject other;
    other.slot = 3;
    other.id = 0x777;
    std::snprintf(other.name, sizeof(other.name), "Other");
    wavex_ui::setCurrentPreset(other, wavex_ui::CursorObject{});
    tab->onTrackChanged();
    Advance(3);
    std::memset(out, 0, sizeof(out));
    tab->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "editslot=4"), nullptr) << out;
    wavex_ui::UINavigator::instance().pop();
    Open();  // TearDown pops the fixture's page
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(PresetEditPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}
