#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sequencer_page.h"
#include "ui_theme.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0, submitted = 0, full = 0;
SeqPatternRequestMessage read_request;
SeqPlayheadMessage playhead;
bool row_replies = true;
bool track_is_kit = false;
std::vector<SeqTransportMessage> transport_commands;
std::vector<SeqPatternOpMessage> edits;
SeqPatternRequestMessage notes_request;
// Kit fixture: pads 1 and 3 on at every step, with distinct velocities.
constexpr uint16_t kKitMask = 0b101;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t* area, uint8_t*) {
    const auto size = lv_area_get_size(area);
    submitted += size;
    if (size == 1280 * 800)
        ++full;
    lv_display_flush_ready(display);
}
lv_obj_t* FindLabel(lv_obj_t* root, const char* text) {
    if (lv_obj_check_type(root, &lv_label_class) && !std::strcmp(lv_label_get_text(root), text))
        return root;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i)
        if (auto* found = FindLabel(lv_obj_get_child(root, i), text))
            return found;
    return nullptr;
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t*) override {}
};
class SequencerPageTest : public ::testing::Test {
   protected:
    std::shared_ptr<wavex_ui::UIPage> page;
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* display = lv_display_create(1280, 800);
            lv_display_set_buffers(
                display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display, Flush);
            wavex_ui::UINavigator::instance().push(std::make_shared<EmptyPage>());
            initialized = true;
        }
        playhead = {};
        row_replies = true;
        track_is_kit = false;
        wavex_ui::setCurrentTrack(0);
        transport_commands.clear();
        edits.clear();
        page = wavex_ui::createSequencerPage();
        wavex_ui::UINavigator::instance().push(page);
        Advance(30);
        submitted = full = 0;
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(unsigned n) {
        while (n--) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    void Command(const char* cmd) {
        char reply[128];
        ASSERT_TRUE(page->consoleCommand(cmd, reply, sizeof(reply)));
    }
    void EnterKitTrack() {
        track_is_kit = true;
        Advance(30);
    }
    // A step cell paints its own number, so find it by position (CELL verb).
    lv_obj_t* Cell(int row, int column) {
        char cmd[16], reply[128];
        std::snprintf(cmd, sizeof(cmd), "CELL %d %d", row, column);
        long x = 0, y = 0;
        if (!page->consoleCommand(cmd, reply, sizeof(reply)) ||
            std::sscanf(reply, "x=%ld y=%ld", &x, &y) != 2)
            return nullptr;
        lv_point_t point = {static_cast<int32_t>(x), static_cast<int32_t>(y)};
        return lv_indev_search_obj(lv_screen_active(), &point);
    }
    // One detent: NAV_A is EncoderLeft/Right, NAV_B EncoderUp/Down.
    void Turn(wavex_ui::InputType type, int count = 1) {
        for (int i = 0; i < count; ++i) {
            wavex_ui::InputEvent event{type};
            event.delta = 1;
            page->onInput(event);
        }
        Advance(2);
    }
    void Push(wavex_ui::PanelKey key) {
        wavex_ui::InputEvent event{wavex_ui::InputType::ButtonPress};
        event.source_id = static_cast<uint8_t>(key);
        page->onInput(event);
        Advance(2);
    }
    bool Hint(const char* text) {
        Advance(30);  // a window change re-reads the pattern before the hint settles
        char full[96];
        std::snprintf(full, sizeof(full), "%s - Internal clock", text);
        return FindLabel(lv_screen_active(), full) != nullptr;
    }
    std::string State() {
        char out[1024];
        const size_t n = page->consoleState(out, sizeof(out), 0);
        return std::string(out, n);
    }
};
}  // namespace
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
std::shared_ptr<UIPage> createNotesPage(uint8_t) {
    return std::make_shared<EmptyPage>();
}
std::shared_ptr<UIPage> createPatternSlotsPage() {
    return std::make_shared<EmptyPage>();
}
}  // namespace wavex_ui
bool inter_mcu_backend_link_alive() {
    return true;
}
bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    if (!track_is_kit)
        return false;
    *out = TrackBindingMessage(track, TRACK_BINDING_PATCH);
    out->mode = POOL_MODE_KIT;
    return true;
}
esp_err_t inter_mcu_request_seq_notes(const SeqPatternRequestMessage& request) {
    notes_request = request;
    return ESP_OK;
}
bool inter_mcu_get_seq_notes(SeqNotesMessage* out) {
    *out = {};
    out->request_id = notes_request.request_id;
    out->epoch = 1;
    out->track = notes_request.track;
    out->step = notes_request.first_step;
    out->tempo_bpm_x100 = 12000;
    out->pad_mask = kKitMask;
    out->pad_velocity[0] = 90;
    out->pad_velocity[2] = 40;
    return true;
}
esp_err_t inter_mcu_request_track_binding(uint8_t) {
    return ESP_OK;
}
esp_err_t inter_mcu_send_project_op(const ProjectOpMessage&) {
    return ESP_OK;
}
esp_err_t inter_mcu_send_mix_op(uint8_t, uint8_t, uint16_t) {
    return ESP_OK;
}
esp_err_t inter_mcu_request_seq_slot_page(const SeqPatternRequestMessage& r) {
    read_request = r;
    return ESP_OK;
}
bool inter_mcu_get_seq_slot_page(SeqSlotPageMessage* out) {
    if (!row_replies)
        return false;
    *out = {};
    out->epoch = 1;
    auto& p = out->page;
    p.request_id = read_request.request_id;
    p.track = read_request.track;
    p.first_step = read_request.first_step;
    p.valid = p.enabled = 1;
    p.length = 32;
    p.tempo_bpm_x100 = 12000;
    p.scale = 1;
    for (auto& s: p.steps) {
        s.on = 1;
        s.velocity = 100;
        s.probability = 100;
        s.pad_mask = kKitMask;
    }
    return true;
}
bool inter_mcu_get_seq_playhead(SeqPlayheadMessage* out) {
    *out = playhead;
    return true;
}
// The global PLAY_STOP settings cache (transport_control.cpp); its behaviour is
// covered by input_dispatcher_test.
namespace wavex_ui {
void noteTransportSent(const SeqTransportMessage&) {}
}  // namespace wavex_ui
esp_err_t inter_mcu_send_seq_transport(const SeqTransportMessage& command) {
    transport_commands.push_back(command);
    return ESP_OK;
}
esp_err_t inter_mcu_send_seq_slot_edit(const SeqSlotEditMessage& message) {
    edits.push_back(message.edit);
    return ESP_OK;
}
TEST_F(SequencerPageTest, LocksModeChangesStayPartialAndKeepTheGridAlive) {
    auto* grid = Cell(1, 1);
    ASSERT_NE(grid, nullptr);
    Command("HOLD 1");
    Advance(1);
    EXPECT_EQ(full, 0u);
    EXPECT_GT(submitted, 0u);
    EXPECT_LT(submitted, 1280u * 800u);
    EXPECT_TRUE(lv_obj_is_valid(grid));
    RecordProperty("locks_pixels", submitted);
    submitted = full = 0;
    Command("HOLD 0");
    auto keys = page->getSoftkeys();
    ASSERT_EQ(keys[0].label, "Grid");
    ASSERT_TRUE(keys[0].onPress);
    keys[0].onPress();
    Advance(1);
    EXPECT_EQ(full, 0u);
    EXPECT_GT(submitted, 0u);
    EXPECT_LT(submitted, 1280u * 800u);
    RecordProperty("return_pixels", submitted);
    submitted = full = 0;
    Advance(10);
    EXPECT_EQ(submitted, 0u);
}
// Pins the v2 layout: all seven parameter cards (TEMPO/SWING/LENGTH/SCALE/
// VELOCITY/PROBABILITY/NOTE) in one row, badges only on the four
// encoder-bound ones (E1-E4, lighting on focus, same as every other
// badge-carrying tile), a grid that still spans a full 16-step window, and
// the step-window paging moved into the header tab strip (two chips for the
// fixture's 32-step pattern, "1-16" active since FirstStep starts at 0).
TEST_F(SequencerPageTest, SevenCardsAndTheStepWindowSoftkeyCarryTheV2Layout) {
    EXPECT_NE(FindLabel(lv_screen_active(), "TEMPO"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "SWING"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "LENGTH"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "SCALE"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "VELOCITY"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "PROBABILITY"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "NOTE"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "E1"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "E2"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "E3"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "E4"), nullptr);
    auto* first = Cell(1, 1);
    auto* last = Cell(1, 16);
    EXPECT_NE(first, nullptr);
    EXPECT_NE(last, nullptr);
    EXPECT_NE(first, last);

    // Fixture pattern length is 32: two step windows, "1-16" showing. The window is
    // softkey 1 now (the header strip is Sequence mode's tabs); a press shows the next.
    auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Steps 17-32");
    EXPECT_TRUE(keys[0].enabled);
    EXPECT_NE(keys[0].label, "Back");

    Command("HOLD 1");
    Advance(1);
    auto* badge = FindLabel(lv_screen_active(), "E1");
    ASSERT_NE(badge, nullptr);
    EXPECT_TRUE(lv_obj_has_state(badge, LV_STATE_CHECKED));
    Command("HOLD 0");
}
// Stage D rows: view (0), Mute / Solo / Locks (1-3, all common so none needs Shift),
// Patterns link (4) and Notes (5). Play/Stop is the global PLAY_STOP key and the Track row
// is NAV_B, so neither has a key; Clear row and the clock source are on Shift.
TEST_F(SequencerPageTest, TheNormalRowCarriesMuteSoloAndLocksAndNoDuplicateKeys) {
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Steps 17-32");
    EXPECT_EQ(keys[1].label, "Mute");
    EXPECT_EQ(keys[2].label, "Solo");
    EXPECT_EQ(keys[3].label, "Locks");
    EXPECT_EQ(keys[4].label, "Patterns");
    EXPECT_EQ(keys[5].label, "Notes");
    for (const auto& key: keys)
        for (const char* gone: {"Play", "Stop", "Arm", "< Tracks", "Tracks >", "< Pads", "Pads >"})
            EXPECT_NE(key.label, gone);
    ASSERT_TRUE(keys[5].onPress);
}

TEST_F(SequencerPageTest, TheShiftRowHoldsOnlyClearRowAndTheClockSource) {
    const auto keys = page->getShiftedSoftkeys();
    EXPECT_EQ(keys[1].label, "Clear row...");
    EXPECT_EQ(keys[2].label, "Clock MIDI");
    EXPECT_TRUE(keys[2].enabled);
    for (int i: {0, 3, 4, 5})
        EXPECT_TRUE(keys[i].label.empty()) << i;
}

TEST_F(SequencerPageTest, ClearRowPromptPutsCancelInSlotZeroAndConfirmInSlotFive) {
    page->getShiftedSoftkeys()[1].onPress();
    Advance(1);
    auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Cancel");
    EXPECT_EQ(keys[5].label, "Confirm");
    for (int i: {1, 2, 3, 4})
        EXPECT_TRUE(keys[i].label.empty()) << i;
    for (const auto& key: page->getShiftedSoftkeys())  // a prompt has no Shift row
        EXPECT_TRUE(key.label.empty());
    keys[0].onPress();  // Cancel
    EXPECT_EQ(page->getSoftkeys()[1].label, "Mute");
    EXPECT_TRUE(edits.empty());
    page->getShiftedSoftkeys()[1].onPress();
    edits.clear();
    page->getSoftkeys()[5].onPress();  // Confirm
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, SEQ_OP_CLEAR_TRACK);
}

TEST_F(SequencerPageTest, PlayStopHasNoKeyInGridOrLocks) {
    playhead.playing = 1;
    Advance(2);
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Stop");
    Command("HOLD 1");
    Command("HOLD 0");
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Stop");
}

TEST_F(SequencerPageTest, ExplicitStopDoesNotRequireAnyRowReply) {
    wavex_ui::UINavigator::instance().pop();
    row_replies = false;
    page = wavex_ui::createSequencerPage();
    wavex_ui::UINavigator::instance().push(page);
    Command("STOP");
    ASSERT_EQ(transport_commands.size(), 1u);
    EXPECT_EQ(transport_commands.back().command, SEQ_TRANSPORT_STOP);
}

// ---- Kit view (Voice/Preset roadmap Stage 4) ----

TEST_F(SequencerPageTest, MelodicTracksKeepTheTrackRowsAndTrackPagingKeys) {
    EXPECT_NE(FindLabel(lv_screen_active(), "Track 1"), nullptr);
    EXPECT_EQ(FindLabel(lv_screen_active(), "Pad 1"), nullptr);
    EXPECT_NE(FindLabel(lv_screen_active(), "NOTE"), nullptr);
    EXPECT_NE(State().find("seqkit=0"), std::string::npos);
}

TEST_F(SequencerPageTest, AKitTrackShowsPadsAsRowsAndNavBWalksThemInFours) {
    EnterKitTrack();
    EXPECT_NE(State().find("seqkit=1"), std::string::npos);
    for (const char* label: {"Pad 1", "Pad 2", "Pad 3", "Pad 4", "Note 36", "Note 39", "PAD"})
        EXPECT_NE(FindLabel(lv_screen_active(), label), nullptr) << label;
    EXPECT_EQ(FindLabel(lv_screen_active(), "Track 2"), nullptr);
    EXPECT_EQ(FindLabel(lv_screen_active(), "NOTE"), nullptr);
    Turn(wavex_ui::InputType::EncoderUp, 4);  // pad 5: the next four-pad page
    Advance(2);
    for (const char* label: {"Pad 5", "Pad 8", "Note 40", "Note 43"})
        EXPECT_NE(FindLabel(lv_screen_active(), label), nullptr) << label;
    EXPECT_EQ(FindLabel(lv_screen_active(), "Pad 1"), nullptr);
    EXPECT_NE(State().find("seqpad=5 "), std::string::npos);
    Turn(wavex_ui::InputType::EncoderUp, 20);  // stops at pad 16
    EXPECT_NE(FindLabel(lv_screen_active(), "Pad 16"), nullptr);
    EXPECT_NE(State().find("seqpad=16 "), std::string::npos);
    Turn(wavex_ui::InputType::EncoderDown, 20);
    EXPECT_NE(State().find("seqpad=1 "), std::string::npos);
    EXPECT_NE(State().find("seqtrack=1 "), std::string::npos);  // the Track never changed
}

TEST_F(SequencerPageTest, TouchingAKitCellTogglesThatPadWithTheStepsDefaultVelocity) {
    EnterKitTrack();
    edits.clear();
    Command("PAD 1");  // lit at every step: removes only pad 1
    Command("TOGGLE");
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, SEQ_OP_SET_PAD);
    EXPECT_EQ(edits[0].track, 0);
    EXPECT_EQ(edits[0].step, 0);
    EXPECT_EQ(edits[0].arg_u8, 0);
    EXPECT_EQ(edits[0].arg_u16, 0);
    Advance(30);
    Command("PAD 2");  // dark: adds pad 2 at the default velocity
    Command("TOGGLE");
    ASSERT_EQ(edits.size(), 2u);
    EXPECT_EQ(edits[1].op, SEQ_OP_SET_PAD);
    EXPECT_EQ(edits[1].arg_u8, 1);
    EXPECT_EQ(edits[1].arg_u16, 100);
}

TEST_F(SequencerPageTest, TheVelocityTileShowsAndEditsTheSelectedPadsOwnVelocity) {
    EnterKitTrack();
    Advance(10);
    Command("PAD 3");
    Advance(10);
    EXPECT_NE(State().find("seqpadvel=40"), std::string::npos);
    EXPECT_NE(FindLabel(lv_screen_active(), "40"), nullptr);
    edits.clear();
    Command("VELOCITY 55");
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, SEQ_OP_SET_PAD);
    EXPECT_EQ(edits[0].arg_u8, 2);
    EXPECT_EQ(edits[0].arg_u16, 55);
    // A dark pad has no velocity of its own: the tile edits the step default.
    Advance(30);
    Command("PAD 2");
    Advance(10);
    edits.clear();
    Command("VELOCITY 70");
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, SEQ_OP_SET_STEP);
    EXPECT_EQ(edits[0].arg_u16, 70);
}

TEST_F(SequencerPageTest, ChangingTheTracksVoiceSwitchesTheViewWithoutLosingTheCursorStep) {
    Command("FOCUS 1 5");
    EnterKitTrack();
    EXPECT_NE(FindLabel(lv_screen_active(), "Pad 1"), nullptr);
    EXPECT_NE(State().find("seqkit=1"), std::string::npos);
    track_is_kit = false;
    Advance(30);
    EXPECT_NE(FindLabel(lv_screen_active(), "Track 1"), nullptr);
    EXPECT_EQ(FindLabel(lv_screen_active(), "Pad 1"), nullptr);
    EXPECT_NE(State().find("seqkit=0"), std::string::npos);
    EXPECT_NE(State().find("seqstep="), std::string::npos);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(SequencerPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}

// ---- Stage D encoder roles ----

TEST_F(SequencerPageTest, NavATurnMovesTheStepAndNavBTurnMovesTheTrackRow) {
    EXPECT_TRUE(Hint("Track 1 / Step 01"));
    Turn(wavex_ui::InputType::EncoderRight, 2);
    EXPECT_TRUE(Hint("Track 1 / Step 03"));
    Turn(wavex_ui::InputType::EncoderLeft);
    EXPECT_TRUE(Hint("Track 1 / Step 02"));
    Turn(wavex_ui::InputType::EncoderUp);  // NAV_B clockwise: the next Track row, same step
    EXPECT_TRUE(Hint("Track 2 / Step 02"));
    Turn(wavex_ui::InputType::EncoderUp, 5);  // crosses into the next four Tracks
    EXPECT_TRUE(Hint("Track 7 / Step 02"));
    Turn(wavex_ui::InputType::EncoderDown, 6);
    EXPECT_TRUE(Hint("Track 1 / Step 02"));
    Turn(wavex_ui::InputType::EncoderDown);  // stops at Track 1
    EXPECT_TRUE(Hint("Track 1 / Step 02"));
    Turn(wavex_ui::InputType::EncoderUp, 40);  // and at Track 16
    EXPECT_TRUE(Hint("Track 16 / Step 02"));
}

TEST_F(SequencerPageTest, PushingEitherEncoderTogglesTheCursorStep) {
    Push(wavex_ui::PanelKey::NavAPush);
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, SEQ_OP_SET_STEP);
    EXPECT_EQ(edits[0].step, 0);
    EXPECT_EQ(edits[0].arg_u8, 0);  // the fixture step was on
    Advance(30);
    Turn(wavex_ui::InputType::EncoderRight);
    Push(wavex_ui::PanelKey::NavBPush);
    ASSERT_EQ(edits.size(), 2u);
    EXPECT_EQ(edits[1].step, 1);
    Advance(30);
    wavex_ui::InputEvent click{wavex_ui::InputType::EncoderClick};
    page->onInput(click);
    EXPECT_EQ(edits.size(), 3u);
}

TEST_F(SequencerPageTest, LocksStateHasGridAndClearLockAndAnEmptyShiftRow) {
    Command("HOLD 1");
    Command("HOLD 0");
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Grid");
    EXPECT_EQ(keys[1].label, "Clear lock");
    for (int i: {2, 3, 4, 5})
        EXPECT_TRUE(keys[i].label.empty()) << i;
    for (const auto& key: page->getShiftedSoftkeys())
        EXPECT_TRUE(key.label.empty());
}

TEST_F(SequencerPageTest, LocksNavAWalksStepsAndNavBTurnsTheLitCard) {
    Command("HOLD 1");
    Command("HOLD 0");
    Advance(2);
    Turn(wavex_ui::InputType::EncoderRight);
    EXPECT_NE(FindLabel(lv_screen_active(),
                        "Track 1 / Step 02 dot marks a locked step, hold to write a lock"),
              nullptr);
    EXPECT_NE(State().find("lockslot=1 "), std::string::npos);
    Turn(wavex_ui::InputType::EncoderUp, 2);  // the SLOT card is lit first
    EXPECT_NE(State().find("lockslot=3 "), std::string::npos);
    Turn(wavex_ui::InputType::EncoderUp, 5);
    EXPECT_NE(State().find("lockslot=4 "), std::string::npos);  // stops at the last slot
    Push(wavex_ui::PanelKey::NavAPush);                         // the PARAMETER card
    edits.clear();
    Turn(wavex_ui::InputType::EncoderUp);
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, SEQ_OP_SET_PARAM_LOCK_SLOT);
    EXPECT_EQ(edits[0].step, 1);
    EXPECT_EQ(edits[0].arg_s16, 3);  // the lock slot
    EXPECT_NE(edits[0].arg_u8, 0);   // a parameter was chosen
    Advance(30);
    Push(wavex_ui::PanelKey::NavBPush);  // the VALUE card; a push in Locks never toggles
    edits.clear();
    Turn(wavex_ui::InputType::EncoderUp);
    for (const auto& edit: edits)  // the readback keeps the slot empty, so nothing to write
        EXPECT_NE(edit.op, SEQ_OP_SET_STEP);
    Push(wavex_ui::PanelKey::NavAPush);  // back to the SLOT card
    Turn(wavex_ui::InputType::EncoderDown);
    EXPECT_NE(State().find("lockslot=3 "), std::string::npos);
}
