#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_notes_page.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0;
SeqPatternRequestMessage notes_request;
uint8_t input_mode = 0, quantize = 0;
std::vector<SeqPatternOpMessage> edits;
std::vector<SeqTransportMessage> transport_commands;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t*) override {}
};
class NotesPageTest : public ::testing::Test {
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
        input_mode = quantize = 0;
        wavex_ui::setCurrentTrack(0);
        page = wavex_ui::createNotesPage(4);
        wavex_ui::UINavigator::instance().push(page);
        Advance(5);
        edits.clear();
        transport_commands.clear();
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(unsigned n) {
        while (n--) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    // One detent: NAV_A is EncoderLeft/Right, NAV_B EncoderUp/Down.
    void Turn(wavex_ui::InputType type, int count = 1) {
        for (int i = 0; i < count; ++i) {
            wavex_ui::InputEvent event{type};
            event.delta = 1;
            page->onInput(event);
            Advance(2);
        }
    }
    void Push(wavex_ui::PanelKey key) {
        wavex_ui::InputEvent event{wavex_ui::InputType::ButtonPress};
        event.source_id = static_cast<uint8_t>(key);
        page->onInput(event);
        Advance(1);
    }
    std::string State() {
        char out[1024];
        const size_t n = page->consoleState(out, sizeof(out), 0);
        return std::string(out, n);
    }
};
}  // namespace
bool inter_mcu_backend_link_alive() {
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
    out->input_mode = input_mode;
    out->quantize = quantize;
    out->notes[0].note = 60;
    out->notes[0].velocity = 100;
    out->notes[0].gate_ticks = 24;
    return true;
}
esp_err_t inter_mcu_send_seq_slot_edit(const SeqSlotEditMessage& message) {
    edits.push_back(message.edit);
    return ESP_OK;
}
// The global PLAY_STOP settings cache (transport_control.cpp); its behaviour is
// covered by input_dispatcher_test.
namespace wavex_ui {
void noteTransportSent(const SeqTransportMessage&) {}
}  // namespace wavex_ui
esp_err_t inter_mcu_send_seq_transport(const SeqTransportMessage& command) {
    transport_commands.push_back(command);
    if (command.command == SEQ_TRANSPORT_CONFIGURE) {
        input_mode = command.input_mode;
        quantize = command.quantize;
    }
    return ESP_OK;
}

TEST_F(NotesPageTest, TheNormalRowIsEmptyAndShiftHoldsOnlyClearLane) {
    for (const auto& key: page->getSoftkeys()) {
        EXPECT_TRUE(key.label.empty()) << key.label;
    }
    const auto shifted = page->getShiftedSoftkeys();
    EXPECT_EQ(shifted[1].label, "Clear lane");
    EXPECT_TRUE(shifted[1].enabled);
    for (int i = 0; i < wavex_ui::NUM_SOFTKEYS; ++i) {
        if (i != 1) {
            EXPECT_TRUE(shifted[i].label.empty()) << i;
        }
    }
}

TEST_F(NotesPageTest, NavATurnWalksTheStep) {
    EXPECT_NE(State().find("step=4 "), std::string::npos);
    Turn(wavex_ui::InputType::EncoderRight, 2);
    EXPECT_NE(State().find("step=6 "), std::string::npos);
    Turn(wavex_ui::InputType::EncoderLeft);
    EXPECT_NE(State().find("step=5 "), std::string::npos);
    for (const auto& edit: edits)  // only the record-target re-arm; no lane is written
        EXPECT_NE(edit.op, SEQ_OP_SET_NOTE_LANE);
}

TEST_F(NotesPageTest, NavBTurnChangesTheLitFieldAndPushMovesIt) {
    // The Note card is lit when the page opens.
    Turn(wavex_ui::InputType::EncoderUp);
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, SEQ_OP_SET_NOTE_LANE);
    EXPECT_EQ(edits[0].arg_u16 & 0xff, 61);
    EXPECT_EQ(edits[0].arg_u16 >> 8, 100);
    Push(wavex_ui::PanelKey::NavAPush);  // Velocity
    Turn(wavex_ui::InputType::EncoderDown);
    ASSERT_EQ(edits.size(), 2u);
    EXPECT_EQ(edits[1].arg_u16 & 0xff, 60);
    EXPECT_EQ(edits[1].arg_u16 >> 8, 99);
    Push(wavex_ui::PanelKey::NavBPush);  // Gate: either encoder's push moves on
    Turn(wavex_ui::InputType::EncoderUp);
    ASSERT_EQ(edits.size(), 3u);
    EXPECT_EQ(edits[2].arg_s16, 25);
}

TEST_F(NotesPageTest, TheLaneCardIsReachableByEncoder) {
    Push(wavex_ui::PanelKey::NavAPush);
    Push(wavex_ui::PanelKey::NavAPush);
    Push(wavex_ui::PanelKey::NavAPush);
    Push(wavex_ui::PanelKey::NavAPush);
    Push(wavex_ui::PanelKey::NavAPush);  // six cards: back to Lane
    EXPECT_NE(State().find("lane=0 "), std::string::npos);
    Turn(wavex_ui::InputType::EncoderUp, 2);
    EXPECT_NE(State().find("lane=2 "), std::string::npos);
    Turn(wavex_ui::InputType::EncoderUp, 5);
    EXPECT_NE(State().find("lane=3 "), std::string::npos);  // stops at the last lane
    EXPECT_TRUE(edits.empty());
}

TEST_F(NotesPageTest, ModeAndQuantizeAreEncoderFieldsNotCyclingKeys) {
    for (int i = 0; i < 3; ++i)
        Push(wavex_ui::PanelKey::NavAPush);  // Mode
    Turn(wavex_ui::InputType::EncoderUp);
    ASSERT_EQ(transport_commands.size(), 1u);
    EXPECT_EQ(transport_commands[0].command, SEQ_TRANSPORT_CONFIGURE);
    EXPECT_EQ(transport_commands[0].input_mode, 1);
    EXPECT_EQ(transport_commands[0].quantize, 0);
    Turn(wavex_ui::InputType::EncoderDown, 3);  // mode 1 now; one real step down, rest clamp
    EXPECT_EQ(transport_commands.back().input_mode, 0);
    const auto count = transport_commands.size();
    Turn(wavex_ui::InputType::EncoderDown);  // already Play: nothing to send
    EXPECT_EQ(transport_commands.size(), count);
    Push(wavex_ui::PanelKey::NavAPush);  // Quantize
    Turn(wavex_ui::InputType::EncoderUp);
    EXPECT_EQ(transport_commands.back().quantize, 1);
    EXPECT_EQ(transport_commands.back().input_mode, 0);
}

TEST_F(NotesPageTest, ClearLaneOnShiftZeroesTheLaneVelocity) {
    ASSERT_TRUE(page->getShiftedSoftkeys()[1].onPress);
    page->getShiftedSoftkeys()[1].onPress();
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits[0].op, SEQ_OP_SET_NOTE_LANE);
    EXPECT_EQ(edits[0].arg_u16 >> 8, 0);
    EXPECT_EQ(edits[0].arg_u16 & 0xff, 60);
}
