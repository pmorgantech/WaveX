#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/input_event.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pad_map_page.h"
#include "ui/ui_sample_browser_picker.h"
#include "ui_theme.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// File scope, not just the anonymous namespace below: the inter_mcu_* stub
// definitions after it closes need these names unqualified too.
using namespace WaveX::Protocol;

namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui

namespace {

uint16_t pixels[1280 * 720];
uint32_t g_tick = 0, g_flushes = 0;
bool g_alive = true;

VoiceZoneSyncMessage g_pad_map;
VoiceKeyMapSyncMessage g_key_map;
VoiceOpMessage g_last_voice_op, g_last_get;
VoiceKeyMapOpMessage g_last_key_op, g_last_key_get;
std::function<void(uint16_t)> g_pick;
std::string g_destination;
bool g_new_fails = false;
// The Track binding the cursor follows: Track 0 plays Voice slot 4 (id 44) only.
constexpr uint8_t kTrackVoice = 4;
constexpr uint32_t kTrackVoiceId = 44;
bool g_hold_save = false;
std::vector<SampleMetadata> g_samples;
uint16_t g_sample_first = 0;

uint32_t Tick() {
    return g_tick;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    ++g_flushes;
    lv_display_flush_ready(d);
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Test root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};

class PadMapPageTest : public ::testing::Test {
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
        g_pick = {};
        test_sample_session = {1, 1};
        g_alive = true;
        g_pad_map = {};
        g_pad_map.loaded = 1;
        g_pad_map.mode = 1;
        g_pad_map.revision = 1;
        g_pad_map.editable = 1;
        g_key_map = {};
        g_key_map.loaded = 1;
        g_key_map.revision = 1;
        g_last_voice_op = {};
        g_last_get = {};
        g_last_key_op = {};
        g_last_key_get = {};
        g_new_fails = false;
        g_hold_save = false;
        g_samples = {{}};
        g_samples[0].sample_id = 1;
        std::snprintf(g_samples[0].name, sizeof(g_samples[0].name), "kick.wav");
        g_sample_first = 0;
        wavex_ui::setCurrentTrack(0);
        wavex_ui::followCurrentTrack();
    }
    static void SelectVoice(uint8_t slot, uint32_t id, const char* name) {
        wavex_ui::CursorObject voice;
        voice.slot = slot;
        voice.id = id;
        std::snprintf(voice.name, sizeof(voice.name), "%s", name);
        wavex_ui::setCurrentVoice(voice);
    }
    // The hint line is the last child of root().
    std::string Hint() { return lv_label_get_text(lv_obj_get_child(page_->root(), -1)); }
    void TearDown() override {
        if (pushed_)
            Pop();
        page_.reset();
    }
    void Push(bool keyboard) {
        page_ = keyboard ? wavex_ui::createKeyMapPage() : wavex_ui::createPadMapPage();
        wavex_ui::UINavigator::instance().push(page_);
        pushed_ = true;
    }
    void Pop() {
        wavex_ui::UINavigator::instance().pop();
        pushed_ = false;
    }
    void Advance(int count = 20) {
        for (int i = 0; i < count; ++i) {
            g_tick += 50;
            lv_timer_handler();
            lv_refr_now(nullptr);
        }
    }
    void Save() {
        page_->getShiftedSoftkeys()[2].onPress();  // Shift: Save copy...
    }
    // One encoder detent: NAV_A is EncoderLeft/Right, NAV_B EncoderUp/Down.
    void Turn(wavex_ui::InputType type, int count = 1) {
        for (int i = 0; i < count; ++i) {
            wavex_ui::InputEvent event{type};
            event.delta = 1;
            page_->onInput(event);
        }
    }
    void PushEncoder(wavex_ui::PanelKey key) {
        wavex_ui::InputEvent event{wavex_ui::InputType::ButtonPress};
        event.source_id = static_cast<uint8_t>(key);
        page_->onInput(event);
    }
    std::string Label(const std::array<wavex_ui::Softkey, wavex_ui::NUM_SOFTKEYS>& keys, int slot) {
        return keys[slot].label;
    }
    bool Command(const char* command) {
        char out[256];
        return page_->consoleCommand(command, out, sizeof(out));
    }
    std::string State() {
        char out[1024] = {};
        page_->consoleState(out, sizeof(out), 0);
        return out;
    }
    int FieldInt(const std::string& state, const char* key) {
        const auto pos = state.find(std::string(" ") + key + "=");
        if (pos == std::string::npos)
            return -1;
        return std::atoi(state.c_str() + pos + std::strlen(key) + 2);
    }
    std::shared_ptr<wavex_ui::UIPage> page_;
    bool pushed_ = false;
};

}  // namespace

bool inter_mcu_backend_link_alive() {
    return g_alive;
}
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    *out = TrackBindingMessage{};
    out->track = track;
    out->preset_slot = 2;
    out->preset_id = 200;
    out->pool_slot = kTrackVoice;
    out->voice_id = kTrackVoiceId;
    std::snprintf(out->voice_name, sizeof(out->voice_name), "TrackVoice");
    out->ref_count = 1;
    out->ref_voices[0] = kTrackVoice;
    return true;
}
esp_err_t inter_mcu_send_voice_edit(const VoiceOpMessage& r) {
    if (r.op != VOICE_OP_GET_PAD_MAP)
        g_last_voice_op = r;
    else
        g_last_get = r;
    switch (r.op) {
        case VOICE_OP_GET_PAD_MAP:
            g_pad_map.request_id = r.request_id;
            g_pad_map.voice = r.slot;
            g_pad_map.voice_id = r.voice_id;
            break;
        case VOICE_OP_SET_PAD_SAMPLE:
            ++g_pad_map.revision;
            g_pad_map.pads[r.pad_index].sample_id = r.pad_sample_id;
            g_pad_map.pads[r.pad_index].choke_group = r.pad_choke;
            g_pad_map.completed_request_id = r.request_id;
            g_pad_map.request_id = r.request_id;
            g_pad_map.error = VOICE_ERROR_NONE;
            break;
        case VOICE_OP_SET_MAP_MODE:
            g_pad_map.mode = g_key_map.mode = r.reserved;
            ++g_pad_map.revision;
            ++g_key_map.revision;
            g_pad_map.completed_request_id = g_key_map.completed_request_id = r.request_id;
            break;
        case VOICE_OP_NEW:
        case VOICE_OP_NEW_KEYBOARD:
            // The reply names the NEW Voice (or none on failure), not the old one.
            g_pad_map.mode = r.op == VOICE_OP_NEW ? 1 : 0;
            g_pad_map.voice = g_new_fails ? 0xFF : 7;
            g_pad_map.voice_id = g_new_fails ? 0 : 700;
            g_pad_map.error = g_new_fails ? VOICE_ERROR_BUSY : VOICE_ERROR_NONE;
            std::snprintf(g_pad_map.name, sizeof(g_pad_map.name), "%.23s", r.path);
            g_pad_map.completed_request_id = r.request_id;
            g_pad_map.request_id = r.request_id;
            break;
        case VOICE_OP_SAVE:
            if (r.op == VOICE_OP_SAVE && g_hold_save) {
                g_pad_map.busy = 1;
                break;
            }
            [[fallthrough]];
        case VOICE_OP_SET_NAME:
            g_pad_map.loaded = 1;
            g_pad_map.editable = 1;
            std::snprintf(g_pad_map.name, sizeof(g_pad_map.name), "%.23s", r.path);
            g_pad_map.completed_request_id = r.request_id;
            g_pad_map.request_id = r.request_id;
            g_pad_map.error = VOICE_ERROR_NONE;
            break;
        default:
            break;
    }
    return ESP_OK;
}
bool inter_mcu_get_voice_map(VoiceZoneSyncMessage* out) {
    if (!g_pad_map.request_id)
        return false;
    *out = g_pad_map;
    return true;
}
esp_err_t inter_mcu_send_key_map(const VoiceKeyMapOpMessage& r) {
    (r.op == KEY_MAP_GET ? g_last_key_get : g_last_key_op) = r;
    if (r.op == KEY_MAP_GET) {
        g_key_map.request_id = r.request_id;
        g_key_map.voice = r.voice;
        g_key_map.voice_id = r.voice_id;
    } else {
        ++g_key_map.revision;
        g_key_map.zones[r.zone] = r.value;
        g_key_map.completed_request_id = r.request_id;
        g_key_map.request_id = r.request_id;
        g_key_map.error = VOICE_ERROR_NONE;
    }
    return ESP_OK;
}
bool inter_mcu_get_key_map(VoiceKeyMapSyncMessage* out) {
    if (!g_key_map.request_id)
        return false;
    *out = g_key_map;
    return true;
}
bool inter_mcu_get_sample_meta(uint16_t id, SampleMetadata* out) {
    for (const auto& s: g_samples)
        if (s.sample_id == id) {
            *out = s;
            return true;
        }
    return false;
}
size_t inter_mcu_get_sample_meta_page(SampleMetadata* out,
                                      size_t max,
                                      uint16_t* total,
                                      uint16_t* first) {
    *total = static_cast<uint16_t>(g_samples.size());
    *first = g_sample_first;
    size_t n = 0;
    for (size_t i = g_sample_first; i < g_samples.size() && n < max; ++i, ++n)
        out[n] = g_samples[i];
    return n;
}
esp_err_t inter_mcu_request_sample_meta_page(uint16_t first, uint8_t) {
    g_sample_first = first;
    return ESP_OK;
}
esp_err_t inter_mcu_request_sample_meta(uint16_t) {
    return ESP_OK;
}
esp_err_t inter_mcu_send_note_on_track(uint8_t, uint8_t, uint8_t) {
    return ESP_OK;
}
esp_err_t inter_mcu_send_note_off_track(uint8_t, uint8_t) {
    return ESP_OK;
}
namespace wavex_ui {
std::shared_ptr<UIPage> createSampleBrowserPicker(const char* destination,
                                                  std::function<void(uint16_t)> picked) {
    g_pick = std::move(picked);
    g_destination = destination;
    return std::make_shared<EmptyPage>();
}
std::shared_ptr<UIPage> createSampleProcessPage(uint8_t, uint32_t, uint8_t) {
    return nullptr;
}
void setSampleProcessZone(uint8_t) {}
std::shared_ptr<UIPage> createPadSoundPage(uint8_t) {
    return nullptr;  // never pressed in this test; only the symbol must link
}
}  // namespace wavex_ui

namespace {

// New layout: 16 pad cards + the 420 px inspector + the hint line, direct
// children of root() in that order (cardCreate-based cards are plain
// lv_obj_t so a class-based Collect() cannot tell them apart from the
// inspector panel itself).
TEST_F(PadMapPageTest, LayoutHasSixteenPadCardsInspectorAndSelectionFillsTheCard) {
    Push(false);
    Advance();
    ASSERT_EQ(lv_obj_get_child_count(page_->root()), 18u);
    lv_obj_t* pad0 = lv_obj_get_child(page_->root(), 0);
    lv_obj_t* pad2 = lv_obj_get_child(page_->root(), 2);
    lv_obj_t* inspector = lv_obj_get_child(page_->root(), 16);
    lv_area_t box;
    lv_obj_get_coords(inspector, &box);
    EXPECT_EQ(lv_area_get_width(&box), 420);

    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(pad0, LV_PART_MAIN), UI_COLOR_ACCENT));
    EXPECT_FALSE(lv_color_eq(lv_obj_get_style_bg_color(pad2, LV_PART_MAIN), UI_COLOR_ACCENT));
    EXPECT_EQ(FieldInt(State(), "kitpad"), 1);

    ASSERT_TRUE(Command("PAD 3"));
    Advance();
    EXPECT_EQ(FieldInt(State(), "kitpad"), 3);
    EXPECT_FALSE(lv_color_eq(lv_obj_get_style_bg_color(pad0, LV_PART_MAIN), UI_COLOR_ACCENT));
    EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(pad2, LV_PART_MAIN), UI_COLOR_ACCENT));
}

TEST_F(PadMapPageTest, AssignAndChokeStepperUpdateTheSelectedPad) {
    Push(false);
    Advance();
    ASSERT_TRUE(Command("PAD 1"));
    Advance();
    EXPECT_TRUE(page_->getSoftkeys()[1].enabled);
    page_->getSoftkeys()[1].onPress();  // Assign -> opens the sample picker
    Advance();
    ASSERT_TRUE(Command("CHOOSE 1"));
    Advance();
    EXPECT_EQ(FieldInt(State(), "kitsample"), 1);
    EXPECT_EQ(FieldInt(State(), "kitchoke"), 0);

    ASSERT_TRUE(Command("CHOKE 1"));
    Advance();
    EXPECT_EQ(FieldInt(State(), "kitchoke"), 1);
}

TEST_F(PadMapPageTest, UnchangedSnapshotsDoNotRedrawAndExitDeletesTimer) {
    Push(false);
    Advance(40);
    g_flushes = 0;
    Advance(20);
    EXPECT_EQ(g_flushes, 0u);
    Pop();
    g_pad_map.request_id = 0;
    Advance(20);
    EXPECT_EQ(g_pad_map.request_id, 0u);
}

TEST_F(PadMapPageTest, SaveNameSheetDefaultsToPlainAndCanIncludeSamples) {
    Push(false);
    Advance();
    Save();
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Cancel");
    EXPECT_EQ(page_->getSoftkeys()[5].label, "Confirm");
    EXPECT_EQ(page_->getSoftkeys()[1].label, "Include WAVs");
    ASSERT_TRUE(Command("NAME Plain Kit"));
    page_->getSoftkeys()[5].onPress();
    Advance();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_SAVE);
    EXPECT_EQ(g_last_voice_op.flags, 0);

    Save();
    EXPECT_EQ(page_->getSoftkeys()[1].label, "Include WAVs");
    page_->getSoftkeys()[1].onPress();
    EXPECT_EQ(page_->getSoftkeys()[1].label, "Exclude WAVs");
    ASSERT_TRUE(Command("NAME Portable Kit"));
    page_->getSoftkeys()[5].onPress();
    Advance();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_SAVE);
    EXPECT_EQ(g_last_voice_op.flags, VOICE_OP_FLAG_WITH_SAMPLES);
    EXPECT_STREQ(g_last_voice_op.path, "Portable Kit");
}

TEST_F(PadMapPageTest, SaveWithSamplesRemainsPendingDuringConfirmedBackendWork) {
    Push(false);
    Advance();
    g_hold_save = true;
    Save();
    page_->getSoftkeys()[1].onPress();
    page_->getSoftkeys()[5].onPress();
    Advance(120);  // six seconds, longer than the ordinary edit timeout
    EXPECT_FALSE(page_->getShiftedSoftkeys()[4].enabled);  // New drum kit... waits too
    EXPECT_EQ(g_last_voice_op.flags, VOICE_OP_FLAG_WITH_SAMPLES);

    g_pad_map.busy = 0;
    g_pad_map.completed_request_id = g_last_voice_op.request_id;
    Advance();
    EXPECT_TRUE(page_->getShiftedSoftkeys()[4].enabled);
}

TEST_F(PadMapPageTest, KeyMapCanRequestPortableVoiceSave) {
    Push(true);
    Advance();
    Save();
    EXPECT_EQ(page_->getSoftkeys()[1].label, "Include WAVs");
    page_->getSoftkeys()[1].onPress();
    ASSERT_TRUE(Command("NAME Portable Keys"));
    page_->getSoftkeys()[5].onPress();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_SAVE);
    EXPECT_EQ(g_last_voice_op.flags, VOICE_OP_FLAG_WITH_SAMPLES);
    EXPECT_STREQ(g_last_voice_op.path, "Portable Keys");
    Advance(120);  // the stubbed Key Map never confirms: let the edit time out so Back works
}

// Key Map: 8 zone-row cards + the ZONE MAP panel + the two ZONES header
// labels + the 5 value tiles + the hint line = 17 direct children.
TEST_F(PadMapPageTest, KeyMapLayoutHasEightZoneRowsAndPages) {
    Push(true);
    Advance();
    ASSERT_EQ(lv_obj_get_child_count(page_->root()), 17u);
    EXPECT_EQ(FieldInt(State(), "keyzone"), 1);
    EXPECT_EQ(FieldInt(State(), "keyfirst"), 1);

    ASSERT_TRUE(Command("ZONE 9"));
    Advance();
    EXPECT_EQ(FieldInt(State(), "keyzone"), 9);
    EXPECT_EQ(FieldInt(State(), "keyfirst"), 9);
}

// Field edits (KEYLO/Apply) move the zone-map rectangle and the value tiles
// in place - the child count must not change, proving no clean+rebuild.
TEST_F(PadMapPageTest, KeyMapFieldEditsStayDirtyUntilAppliedWithoutRebuilding) {
    Push(true);
    Advance();
    const auto before = lv_obj_get_child_count(page_->root());

    page_->getSoftkeys()[1].onPress();  // Assign -> opens the sample picker
    Advance();
    ASSERT_TRUE(Command("CHOOSE 1"));
    Advance();
    EXPECT_EQ(FieldInt(State(), "keysample"), 1);
    EXPECT_EQ(FieldInt(State(), "keydirty"), 0);

    ASSERT_TRUE(Command("KEYLO 20"));
    Advance();
    EXPECT_EQ(FieldInt(State(), "keydirty"), 1);
    EXPECT_EQ(FieldInt(State(), "keylo"), 20);
    EXPECT_EQ(lv_obj_get_child_count(page_->root()), before);

    // Dirty: Revert slot 4, Apply (the commit) slot 5; nothing else needs a pair.
    EXPECT_EQ(page_->getSoftkeys()[4].label, "Revert");
    ASSERT_EQ(page_->getSoftkeys()[5].label, "Apply");
    page_->getSoftkeys()[5].onPress();
    Advance();
    EXPECT_EQ(FieldInt(State(), "keydirty"), 0);
    EXPECT_EQ(FieldInt(State(), "keylo"), 20);
    EXPECT_EQ(lv_obj_get_child_count(page_->root()), before);
}

}  // namespace

void inter_mcu_retire_notes(WaveX::Comm::NoteSource) {}
static int g_auditions = 0;
esp_err_t inter_mcu_audition_note(uint8_t, uint8_t, uint8_t, WaveX::Comm::NoteSource) {
    ++g_auditions;
    return ESP_OK;
}

TEST_F(PadMapPageTest, MultipleSelectionUsesTapOrderAndWaitsForEachConfirmation) {
    g_samples.resize(2);
    g_samples[1].sample_id = 7;
    std::snprintf(g_samples[1].name, sizeof(g_samples[1].name), "snare.wav");
    Push(false);
    Advance();
    page_->getSoftkeys()[1].onPress();
    Advance();
    ASSERT_EQ(page_->getSoftkeys()[1].label, "Multiple");
    page_->getSoftkeys()[1].onPress();
    ASSERT_TRUE(Command("CHOOSE 2"));
    ASSERT_TRUE(Command("CHOOSE 1"));
    EXPECT_EQ(FieldInt(State(), "mapselected"), 2);
    page_->getSoftkeys()[5].onPress();
    EXPECT_EQ(g_last_voice_op.pad_sample_id, 7);
    EXPECT_EQ(g_last_voice_op.pad_index, 0);
    EXPECT_FALSE(page_->getSoftkeys()[1].enabled);
    Advance();
    EXPECT_EQ(FieldInt(State(), "mapassigned"), 2);
    EXPECT_EQ(g_pad_map.pads[0].sample_id, 7);
    EXPECT_EQ(g_pad_map.pads[1].sample_id, 1);
    EXPECT_EQ(g_last_voice_op.pad_index, 1);
    EXPECT_EQ(FieldInt(State(), "mapbatch"), 2);
}
TEST_F(PadMapPageTest, ModeConfirmationCancelsWithoutMutationAndRebuildsOnConfirmedResult) {
    Push(false);
    Advance();
    page_->getSoftkeys()[0].onPress();
    EXPECT_EQ(FieldInt(State(), "kitview"), 4);
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Cancel");
    EXPECT_EQ(page_->getSoftkeys()[5].label, "Use Keys");
    page_->getSoftkeys()[0].onPress();
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
    EXPECT_STREQ(page_->name(), "Pad Map");
    page_->getSoftkeys()[0].onPress();
    page_->getSoftkeys()[5].onPress();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_SET_MAP_MODE);
    EXPECT_EQ(g_last_voice_op.revision, 1u);
    Advance();
    EXPECT_STREQ(page_->name(), "Key Map");
    EXPECT_EQ(FieldInt(State(), "keyready"), 1);
    g_flushes = 0;
    Advance();
    EXPECT_EQ(g_flushes, 0u);
}

TEST_F(PadMapPageTest, StopBatchConfirmsOnlyTheAdmittedPadAndSkipsTheRest) {
    g_samples.resize(2);
    g_samples[1].sample_id = 7;
    Push(false);
    Advance();
    page_->getSoftkeys()[1].onPress();
    Advance();
    page_->getSoftkeys()[1].onPress();  // Multiple
    ASSERT_TRUE(Command("CHOOSE 1"));
    ASSERT_TRUE(Command("CHOOSE 2"));
    page_->getSoftkeys()[5].onPress();
    ASSERT_EQ(page_->getSoftkeys()[0].label, "Stop batch");
    page_->getSoftkeys()[0].onPress();
    Advance();
    EXPECT_EQ(FieldInt(State(), "mapassigned"), 1);
    EXPECT_EQ(FieldInt(State(), "mapbatch"), 4);
    EXPECT_EQ(g_pad_map.pads[0].sample_id, 1);
    EXPECT_EQ(g_pad_map.pads[1].sample_id, 0);
    EXPECT_TRUE(page_->getSoftkeys()[1].enabled);
}
TEST_F(PadMapPageTest, PickerRetainsOrderedSelectionAcrossPagesAndCancelDoesNotAssign) {
    g_samples.resize(9);
    for (uint16_t i = 0; i < 9; ++i)
        g_samples[i].sample_id = i + 1;
    Push(false);
    Advance();
    page_->getSoftkeys()[1].onPress();
    Advance();
    page_->getSoftkeys()[1].onPress();  // Multiple
    ASSERT_TRUE(Command("CHOOSE 1"));
    for (const auto& key: page_->getSoftkeys())
        EXPECT_NE(key.label, "Next");      // the encoders page the list
    Turn(wavex_ui::InputType::EncoderUp);  // NAV_B: next page of 8
    Advance();
    EXPECT_EQ(FieldInt(State(), "mapcursor"), 9);
    ASSERT_TRUE(Command("CHOOSE 1"));
    EXPECT_EQ(FieldInt(State(), "mapselected"), 2);
    Turn(wavex_ui::InputType::EncoderDown);  // and back
    Advance();
    EXPECT_EQ(FieldInt(State(), "mapcursor"), 1);
    EXPECT_EQ(FieldInt(State(), "mapselected"), 2);
    page_->getSoftkeys()[0].onPress();
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
    EXPECT_EQ(g_pad_map.pads[0].sample_id, 0);
}

// The Voice editors address the cursor Voice, not the Track: an unassigned Voice
// (slot 9, id 77; Track 1 plays slot 4 only) is fully editable.
TEST_F(PadMapPageTest, PadMapAddressesAnUnassignedCursorVoiceAndShowsTheHint) {
    SelectVoice(9, 77, "Orphan");
    std::snprintf(g_pad_map.name, sizeof(g_pad_map.name), "Orphan");
    Push(false);
    Advance();
    EXPECT_EQ(g_last_get.slot, 9);
    EXPECT_EQ(g_last_get.voice_id, 77u);
    EXPECT_EQ(Hint(), "Not on Track 1 - notes play Track 1's Preset");
    EXPECT_STREQ(page_->contextLine(), "Voice 10 / Orphan");

    // No first-layer gating: Choose sample, Actions and Mode are all enabled.
    EXPECT_TRUE(page_->getSoftkeys()[1].enabled);
    EXPECT_TRUE(page_->getShiftedSoftkeys()[4].enabled);
    page_->getSoftkeys()[1].onPress();
    Advance();
    ASSERT_TRUE(Command("CHOOSE 1"));
    Advance();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_SET_PAD_SAMPLE);
    EXPECT_EQ(g_last_voice_op.slot, 9);
    EXPECT_EQ(g_last_voice_op.voice_id, 77u);
    EXPECT_EQ(g_last_voice_op.revision, 1u);

    // Save and Rename require the revision too.
    g_pad_map.name[0] = 'K';
    Save();
    ASSERT_TRUE(Command("NAME Copy"));
    page_->getSoftkeys()[5].onPress();
    Advance();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_SAVE);
    EXPECT_EQ(g_last_voice_op.slot, 9);
    EXPECT_EQ(g_last_voice_op.voice_id, 77u);
    EXPECT_EQ(g_last_voice_op.revision, g_pad_map.revision);
}

TEST_F(PadMapPageTest, NoHintWhenTheCursorVoiceIsOnTheTrack) {
    SelectVoice(kTrackVoice, kTrackVoiceId, "TrackVoice");
    Push(false);
    Advance();
    EXPECT_EQ(g_last_get.slot, kTrackVoice);
    EXPECT_EQ(Hint().find("Not on Track"), std::string::npos);
}

TEST_F(PadMapPageTest, KeyMapAddressesAnUnassignedCursorVoice) {
    SelectVoice(9, 77, "Orphan");
    Push(true);
    Advance();
    EXPECT_EQ(g_last_key_get.voice, 9);
    EXPECT_EQ(g_last_key_get.voice_id, 77u);
    EXPECT_TRUE(page_->getSoftkeys()[1].enabled);
    page_->getSoftkeys()[1].onPress();
    Advance();
    ASSERT_TRUE(Command("CHOOSE 1"));
    Advance();
    EXPECT_EQ(g_last_key_op.op, KEY_MAP_ASSIGN);
    EXPECT_EQ(g_last_key_op.voice, 9);
    EXPECT_EQ(g_last_key_op.voice_id, 77u);
    EXPECT_NE(g_last_key_op.revision, 0u);
    EXPECT_EQ(Hint(), "Not on Track 1 - notes play Track 1's Preset");
}

TEST_F(PadMapPageTest, StaleReplyForAnotherVoiceIsIgnoredAndCursorMoveReReads) {
    SelectVoice(9, 77, "Orphan");
    Push(false);
    Advance();
    // The same slot now holds another Voice: the page must not adopt its map.
    g_pad_map.voice_id = 78;
    g_pad_map.pads[0].sample_id = 55;
    Advance(2);
    EXPECT_NE(FieldInt(State(), "kitsample"), 55);
    // Moving the cursor re-addresses the reads.
    SelectVoice(11, 111, "Next");
    Advance();
    EXPECT_EQ(g_last_get.slot, 11);
    EXPECT_EQ(g_last_get.voice_id, 111u);
}

TEST_F(PadMapPageTest, NoCursorVoiceShowsNoVoiceSelectedAndSendsNothing) {
    wavex_ui::clearCurrentVoice();
    Push(false);
    Advance();
    EXPECT_EQ(g_last_get.request_id, 0u);
    EXPECT_EQ(Hint().find("No Voice selected"), 0u);
    EXPECT_FALSE(page_->getSoftkeys()[1].enabled);  // Choose sample
    EXPECT_EQ(page_->getSoftkeys()[5].label, "New drum kit...");
    EXPECT_TRUE(page_->getSoftkeys()[5].enabled);  // New is Track-addressed
}

// With no cursor Voice there is nothing to convert, but the hint promises that Use Pads /
// Use Keys switches mode so that Actions > New kit is reachable from either view.
TEST_F(PadMapPageTest, NoCursorVoiceStillSwitchesBetweenPadsAndKeys) {
    wavex_ui::clearCurrentVoice();
    Push(true);
    Advance();
    ASSERT_EQ(page_->getSoftkeys()[0].label, "Use Pads");
    EXPECT_TRUE(page_->getSoftkeys()[0].enabled);
    page_->getSoftkeys()[0].onPress();
    Advance();
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Use Keys");
    EXPECT_EQ(g_last_get.request_id, 0u);                 // still nothing to read
    EXPECT_TRUE(page_->getShiftedSoftkeys()[4].enabled);  // Shift > New drum kit...
}

TEST_F(PadMapPageTest, NewReplyMovesTheCursorToTheNewVoice) {
    SelectVoice(9, 77, "Orphan");
    Push(false);
    Advance();
    page_->getShiftedSoftkeys()[4].onPress();  // Shift: New drum kit... -> confirm
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Cancel");
    page_->getSoftkeys()[5].onPress();  // Confirm -> name sheet
    ASSERT_TRUE(Command("NAME Fresh"));
    page_->getSoftkeys()[5].onPress();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_NEW);
    EXPECT_EQ(g_last_voice_op.slot, 0);  // Track-addressed
    EXPECT_EQ(g_last_voice_op.voice_id, 0u);
    Advance();
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 7);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 700u);
    EXPECT_STREQ(wavex_ui::getCurrentVoice().name, "Fresh");
    EXPECT_EQ(g_last_get.slot, 7);
    EXPECT_EQ(g_last_get.voice_id, 700u);
}

TEST_F(PadMapPageTest, FailedNewLeavesTheCursorOnTheOldVoice) {
    SelectVoice(9, 77, "Orphan");
    g_new_fails = true;
    Push(false);
    Advance();
    page_->getShiftedSoftkeys()[4].onPress();
    page_->getSoftkeys()[5].onPress();
    ASSERT_TRUE(Command("NAME Fresh"));
    page_->getSoftkeys()[5].onPress();
    Advance();
    EXPECT_EQ(wavex_ui::getCurrentVoice().slot, 9);
    EXPECT_EQ(wavex_ui::getCurrentVoice().id, 77u);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
// Slot 0 is the Pads / Keys map-type toggle (it was the header's mode chips).
TEST_F(PadMapPageTest, SlotZeroIsThePadsKeysToggleNotBack) {
    for (bool keyboard: {false, true}) {
        Push(keyboard);
        Advance();
        const auto keys = page_->getSoftkeys();
        EXPECT_EQ(keys[0].label, keyboard ? "Use Pads" : "Use Keys");
        for (const auto& key: keys)
            EXPECT_NE(key.label, "Back");
        for (const auto& key: page_->getShiftedSoftkeys())
            EXPECT_NE(key.label, "Back");
        Pop();
    }
}

TEST_F(PadMapPageTest, FillPadsOpensOrderedSelectionDirectly) {
    Push(false);
    Advance();
    ASSERT_EQ(page_->getSoftkeys()[5].label, "Fill pads...");
    page_->getSoftkeys()[5].onPress();
    Advance();
    ASSERT_EQ(page_->getSoftkeys()[1].label, "Single");
    ASSERT_TRUE(Command("CHOOSE 1"));
    page_->getSoftkeys()[5].onPress();
    Advance();
    EXPECT_EQ(g_pad_map.pads[0].sample_id, 1);
}
TEST_F(PadMapPageTest, CardSampleWaitsForResultAndAssignsOnlySelectedPad) {
    Push(false);
    Advance();
    ASSERT_TRUE(Command("PAD 5"));
    page_->getSoftkeys()[1].onPress();
    page_->getSoftkeys()[2].onPress();
    ASSERT_TRUE(g_pick);
    EXPECT_NE(g_destination.find("pad 5"), std::string::npos);
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
    g_pick(7);
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
    Advance();
    EXPECT_EQ(g_last_voice_op.pad_index, 4);
    EXPECT_EQ(g_pad_map.pads[4].sample_id, 7);
    EXPECT_EQ(g_pad_map.pads[0].sample_id, 0);
}
TEST_F(PadMapPageTest, CardCancelAndChangedVoiceDoNotAssign) {
    Push(false);
    Advance();
    page_->getSoftkeys()[1].onPress();
    page_->getSoftkeys()[2].onPress();
    g_pick(0);
    Advance();
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
    page_->getSoftkeys()[1].onPress();
    page_->getSoftkeys()[2].onPress();
    ++g_pad_map.revision;
    Advance();
    g_pick(7);
    Advance();
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
}
TEST_F(PadMapPageTest, CardAssignmentKeepsExistingKeyAndVelocitySplit) {
    g_key_map.zones[0] = {1, 24, 48, 20, 100, 36};
    Push(true);
    Advance();
    page_->getSoftkeys()[1].onPress();
    page_->getSoftkeys()[2].onPress();
    g_pick(7);
    Advance();
    EXPECT_EQ(g_last_key_op.value.sample_id, 7);
    EXPECT_EQ(g_last_key_op.value.key_lo, 24);
    EXPECT_EQ(g_last_key_op.value.key_hi, 48);
    EXPECT_EQ(g_last_key_op.value.vel_lo, 20);
    EXPECT_EQ(g_last_key_op.value.root_note, 36);
}
TEST_F(PadMapPageTest, NewDrumKitConfirmsThenOpensFillWithoutNaming) {
    Push(true);
    Advance();
    ASSERT_EQ(page_->getShiftedSoftkeys()[5].label, "New drum kit...");
    page_->getShiftedSoftkeys()[5].onPress();
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Cancel");
    ASSERT_EQ(page_->getSoftkeys()[5].label, "Create drum kit");
    page_->getSoftkeys()[5].onPress();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_NEW);
    SelectVoice(7, 700, "Kit 1");  // Track binding arrived before map completion
    Advance();
    EXPECT_STREQ(page_->name(), "Pad Map");
    EXPECT_EQ(page_->getSoftkeys()[1].label, "Single");
}

TEST_F(PadMapPageTest, CardCompletionAfterSessionChangeDoesNotAssign) {
    Push(false);
    Advance();
    page_->getSoftkeys()[2].onPress();
    ASSERT_TRUE(g_pick);
    ++test_sample_session.epoch;
    g_pick(7);
    Advance();
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
}

// ---- Navigation redesign, Stage C ------------------------------------------------------

namespace {
std::vector<std::string> Labels(const std::array<wavex_ui::Softkey, wavex_ui::NUM_SOFTKEYS>& keys) {
    std::vector<std::string> out;
    for (const auto& key: keys)
        out.push_back(key.label);
    return out;
}
}  // namespace

TEST_F(PadMapPageTest, PadsRowsHoldActionsAndShiftHoldsOnlyRareOnes) {
    Push(false);
    Advance();
    EXPECT_EQ(
        Labels(page_->getSoftkeys()),
        (std::vector<std::string>{
            "Use Keys", "Choose sample", "From card...", "Sound", "Process", "Fill pads..."}));
    EXPECT_EQ(Labels(page_->getShiftedSoftkeys()),
              (std::vector<std::string>{
                  "", "Rename...", "Save copy...", "Clear pad", "New drum kit...", ""}));
    for (const auto& label: Labels(page_->getSoftkeys()))
        EXPECT_TRUE(label != "Previous" && label != "Next" && label != "Actions") << label;
}

TEST_F(PadMapPageTest, KeysRowsHoldActionsAndShiftHoldsOnlyRareOnes) {
    Push(true);
    Advance();
    EXPECT_EQ(Labels(page_->getSoftkeys()),
              (std::vector<std::string>{
                  "Use Pads", "Choose sample", "From card...", "Audition", "Process", ""}));
    EXPECT_EQ(
        Labels(page_->getShiftedSoftkeys()),
        (std::vector<std::string>{
            "", "Rename...", "Save copy...", "Clear zone", "New keys...", "New drum kit..."}));
}

TEST_F(PadMapPageTest, NavATurnWalksPadsAndNavBTurnChangesTheChokeGroup) {
    g_pad_map.pads[0].sample_id = 1;
    Push(false);
    Advance();
    EXPECT_EQ(FieldInt(State(), "kitpad"), 1);
    Turn(wavex_ui::InputType::EncoderRight);
    EXPECT_EQ(FieldInt(State(), "kitpad"), 2);
    Turn(wavex_ui::InputType::EncoderLeft, 5);  // stops at the first pad
    EXPECT_EQ(FieldInt(State(), "kitpad"), 1);
    Turn(wavex_ui::InputType::EncoderUp);  // NAV_B: choke group + 1
    Advance();
    EXPECT_EQ(g_pad_map.pads[0].choke_group, 1);
    Turn(wavex_ui::InputType::EncoderDown);
    Advance();
    EXPECT_EQ(g_pad_map.pads[0].choke_group, 0);
    EXPECT_EQ(FieldInt(State(), "kitpad"), 1);  // NAV_B never moved the selection
}

TEST_F(PadMapPageTest, KeysNavATurnWalksZonesAndNavBTurnJumpsAPageOfEight) {
    Push(true);
    Advance();
    Turn(wavex_ui::InputType::EncoderRight, 2);
    EXPECT_EQ(FieldInt(State(), "keyzone"), 3);
    Turn(wavex_ui::InputType::EncoderUp);
    EXPECT_EQ(FieldInt(State(), "keyzone"), 11);
    EXPECT_EQ(FieldInt(State(), "keyfirst"), 9);
    Turn(wavex_ui::InputType::EncoderUp, 5);  // the last page is a wall, not a wrap
    EXPECT_EQ(FieldInt(State(), "keyzone"), 27);
    Turn(wavex_ui::InputType::EncoderDown, 9);
    EXPECT_EQ(FieldInt(State(), "keyzone"), 3);
    for (const auto& label: Labels(page_->getShiftedSoftkeys()))
        EXPECT_TRUE(label != "Previous 8" && label != "Next 8") << label;
}

TEST_F(PadMapPageTest, EitherEncoderPushOpensTheSelectionAndAuditionsAPopulatedOne) {
    g_pad_map.pads[1].sample_id = 1;
    Push(false);
    Advance();
    // An empty pad: a push opens the sample overlay, from NAV_A or NAV_B alike.
    PushEncoder(wavex_ui::PanelKey::NavBPush);
    EXPECT_EQ(FieldInt(State(), "kitview"), 2);
    page_->getSoftkeys()[0].onPress();  // Cancel
    EXPECT_EQ(FieldInt(State(), "kitview"), 0);
    PushEncoder(wavex_ui::PanelKey::NavAPush);
    EXPECT_EQ(FieldInt(State(), "kitview"), 2);
    page_->getSoftkeys()[0].onPress();
    // A populated pad auditions instead.
    Turn(wavex_ui::InputType::EncoderRight);
    Advance();
    const int before = g_auditions;
    PushEncoder(wavex_ui::PanelKey::NavBPush);
    EXPECT_EQ(g_auditions, before + 1);
    EXPECT_EQ(FieldInt(State(), "kitview"), 0);
}

TEST_F(PadMapPageTest, SamplesOverlayEncodersWalkTheListAndPushChoosesOrToggles) {
    g_samples.resize(20);
    for (uint16_t i = 0; i < 20; ++i)
        g_samples[i].sample_id = i + 1;
    Push(false);
    Advance();
    page_->getSoftkeys()[1].onPress();  // Choose sample
    Advance();
    EXPECT_EQ(FieldInt(State(), "mapcursor"), 1);
    EXPECT_EQ(Labels(page_->getSoftkeys()),
              (std::vector<std::string>{"Cancel", "Multiple", "From card...", "", "", "Assign"}));
    Turn(wavex_ui::InputType::EncoderRight, 3);
    EXPECT_EQ(FieldInt(State(), "mapcursor"), 4);
    Turn(wavex_ui::InputType::EncoderLeft, 9);  // a wall at the first sample
    EXPECT_EQ(FieldInt(State(), "mapcursor"), 1);
    Turn(wavex_ui::InputType::EncoderRight, 8);  // NAV_A crosses to the next page
    Advance();
    EXPECT_EQ(FieldInt(State(), "mapcursor"), 9);
    EXPECT_EQ(g_sample_first, 8);
    Turn(wavex_ui::InputType::EncoderUp);  // NAV_B: a page of 8
    Advance();
    EXPECT_EQ(FieldInt(State(), "mapcursor"), 17);
    Turn(wavex_ui::InputType::EncoderUp, 3);  // clamps to the last sample
    Advance();
    EXPECT_EQ(FieldInt(State(), "mapcursor"), 20);
    PushEncoder(wavex_ui::PanelKey::NavBPush);  // Single: a push assigns the cursor sample
    Advance();
    EXPECT_EQ(g_last_voice_op.op, VOICE_OP_SET_PAD_SAMPLE);
    EXPECT_EQ(g_last_voice_op.pad_sample_id, 20);
    EXPECT_EQ(FieldInt(State(), "kitview"), 0);
}

TEST_F(PadMapPageTest, SamplesOverlayMultiplePushTogglesAndApplyIsSlotFive) {
    g_samples.resize(3);
    g_samples[1].sample_id = 7;
    g_samples[2].sample_id = 8;
    Push(false);
    Advance();
    page_->getSoftkeys()[1].onPress();
    Advance();
    page_->getSoftkeys()[1].onPress();  // Multiple
    EXPECT_EQ(page_->getSoftkeys()[1].label, "Single");
    EXPECT_EQ(page_->getSoftkeys()[5].label, "Apply samples");
    PushEncoder(wavex_ui::PanelKey::NavAPush);
    Turn(wavex_ui::InputType::EncoderRight);
    PushEncoder(wavex_ui::PanelKey::NavBPush);
    EXPECT_EQ(FieldInt(State(), "mapselected"), 2);
    PushEncoder(wavex_ui::PanelKey::NavBPush);  // toggles it off again
    EXPECT_EQ(FieldInt(State(), "mapselected"), 1);
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Cancel");
}

TEST_F(PadMapPageTest, KeysNewVoicePromptsPutCancelInSlotZeroAndConfirmInSlotFive) {
    Push(true);
    Advance();
    page_->getShiftedSoftkeys()[4].onPress();  // New keys...
    EXPECT_EQ(FieldInt(State(), "keyview"), 3);
    EXPECT_EQ(page_->getSoftkeys()[0].label, "Cancel");
    EXPECT_EQ(page_->getSoftkeys()[5].label, "Confirm");
    for (int slot = 1; slot < 5; ++slot)
        EXPECT_TRUE(page_->getSoftkeys()[slot].label.empty());
    page_->getSoftkeys()[0].onPress();
    EXPECT_EQ(FieldInt(State(), "keyview"), 0);
    EXPECT_EQ(g_last_voice_op.request_id, 0u);
}
