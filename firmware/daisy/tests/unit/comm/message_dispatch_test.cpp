// Dispatch-level test: every wire message type routed by
// ProcessInterMcuMessage must produce its observable subsystem call.
//
// Why this exists (code review C1): the note/control/sample-ctrl handlers
// shipped as log-only stubs while the engine side was complete and
// unit-tested - green CI, broken product. Unit tests of VoiceManager can't
// catch that; only a test that drives the REAL dispatcher against recording
// mocks can. If a handler regresses to a stub, the corresponding test here
// fails.
//
// The real daisy_inter_mcu_message_handlers.cpp is compiled into this test
// (see tests/CMakeLists.txt); all of its external dependencies are recording
// mocks (mocks/dispatch_mocks.cpp).

#include <gtest/gtest.h>

#include "../../mocks/dispatch_mocks.h"
#include "comm/backend_session.h"
#include "daisy_inter_mcu_message_handlers.h"
#include "spi_protocol/protocol.h"

#include <cstring>
#include <ios>
#include <vector>

using namespace WaveX::Protocol;
using WaveX::Comm::ProcessInterMcuMessage;
using WaveX::Test::DispatchRecord;
using WaveX::Test::GetDispatchRecord;

namespace {

class MessageDispatchTest : public ::testing::Test {
   protected:
    void SetUp() override {
        GetDispatchRecord().Clear();
        WaveX::Comm::InitBackendSession(0x12345678, 0xabcdef12);
    }

    // Serialize a packed message struct into a payload byte buffer, exactly
    // as it arrives from ParseUartPacket.
    template <typename T>
    void Dispatch(uint8_t msg_type, const T& msg, uint16_t seq = 1) {
        uint8_t payload[sizeof(T)];
        std::memcpy(payload, &msg, sizeof(T));
        ProcessInterMcuMessage(msg_type, seq, payload, sizeof(T));
    }
};

TEST_F(MessageDispatchTest, NoteOnReachesAudioEngine) {
    NoteMessage note(60, 100, 2);
    Dispatch(MSG_NOTE_ON, note);

    ASSERT_EQ(GetDispatchRecord().note_ons.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().note_ons[0].note, 60);
    EXPECT_EQ(GetDispatchRecord().note_ons[0].velocity, 100);
    EXPECT_EQ(GetDispatchRecord().note_ons[0].channel, 2);
    EXPECT_TRUE(GetDispatchRecord().note_offs.empty());
}
TEST_F(MessageDispatchTest, SceneRequestsReachProjectOwnerAndRejectMalformedFrames) {
    SceneOpMessage request;
    request.request_id = 61;
    request.op = SCENE_STORE;
    request.slot = 7;
    std::strcpy(request.name, "Outro");
    Dispatch(MSG_SCENE_OP, request);
    ASSERT_EQ(GetDispatchRecord().scene_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().scene_ops[0].slot, 7);
    request.slot = SCENE_CAPACITY;
    Dispatch(MSG_SCENE_OP, request);
    EXPECT_EQ(GetDispatchRecord().scene_ops.size(), 1u);
    request.slot = 7;
    ProcessInterMcuMessage(
        MSG_SCENE_OP, 1, reinterpret_cast<const uint8_t*>(&request), sizeof(request) - 1);
    EXPECT_EQ(GetDispatchRecord().scene_ops.size(), 1u);
}

TEST_F(MessageDispatchTest, CardMaintenanceRejectsMalformedCommandsAndBlocksNewWork) {
    const CardOpMessage request{123, 0, CARD_PREPARE_FORMAT, {}};
    const auto* bytes = reinterpret_cast<const uint8_t*>(&request);
    for (size_t length = 0; length < sizeof(request); ++length)
        ProcessInterMcuMessage(MSG_CARD_OP, 1, bytes, length);
    EXPECT_TRUE(GetDispatchRecord().card_ops.empty());
    Dispatch(MSG_CARD_OP, request);
    ASSERT_EQ(GetDispatchRecord().card_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().card_ops.back().request_id, 123u);
    GetDispatchRecord().card_busy = true;
    Dispatch(MSG_NOTE_ON, NoteMessage(60, 100, 2));
    Dispatch(MSG_SEQ_FILE_OP, SeqFileOpMessage{124, SEQ_FILE_SAVE_COPY, {}, "New"});
    EXPECT_TRUE(GetDispatchRecord().note_ons.empty());
    EXPECT_TRUE(GetDispatchRecord().seq_file_ops.empty());
    Dispatch(MSG_CARD_OP, CardOpMessage{125, 0, CARD_GET, {}});
    EXPECT_EQ(GetDispatchRecord().card_ops.size(), 2u);
}

TEST_F(MessageDispatchTest, NoteOffReachesAudioEngine) {
    NoteMessage note(72, 0, 5);
    Dispatch(MSG_NOTE_OFF, note);

    ASSERT_EQ(GetDispatchRecord().note_offs.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().note_offs[0].note, 72);
    EXPECT_EQ(GetDispatchRecord().note_offs[0].channel, 5);
    EXPECT_TRUE(GetDispatchRecord().note_ons.empty());
}

TEST_F(MessageDispatchTest, RejectsMalformedNoteFieldsBeforeTheyReachTheEngine) {
    for (uint8_t type: {uint8_t(MSG_NOTE_ON), uint8_t(MSG_NOTE_OFF)}) {
        for (const NoteMessage& note: {NoteMessage(128, 100, 0),
                                       NoteMessage(255, 100, NOTE_ADDR_TRACK | 15),
                                       NoteMessage(60, 128, 0),
                                       NoteMessage(60, 100, 0x10),
                                       NoteMessage(60, 100, 0xFF)}) {
            Dispatch(type, note);
        }
    }
    EXPECT_TRUE(GetDispatchRecord().note_ons.empty());
    EXPECT_TRUE(GetDispatchRecord().note_offs.empty());
}

TEST_F(MessageDispatchTest, BoundaryNotesAndExplicitTrackAddressesRemainValid) {
    for (uint8_t type: {uint8_t(MSG_NOTE_ON), uint8_t(MSG_NOTE_OFF)}) {
        Dispatch(type, NoteMessage(0, 0, 0));
        Dispatch(type, NoteMessage(127, 127, 15));
        Dispatch(type, NoteMessage(127, 0, NOTE_ADDR_TRACK | 15));
    }
    EXPECT_EQ(GetDispatchRecord().note_ons.size(), 3u);
    EXPECT_EQ(GetDispatchRecord().note_offs.size(), 3u);
}

TEST_F(MessageDispatchTest, ControlChangeReachesAudioEngine) {
    ControlChangeMessage cc(PARAM_FILTER_CUTOFF, 1, 0x1234);
    Dispatch(MSG_CONTROL_CHANGE, cc);

    ASSERT_EQ(GetDispatchRecord().control_changes.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().control_changes[0].parameter, PARAM_FILTER_CUTOFF);
    EXPECT_EQ(GetDispatchRecord().control_changes[0].value, 0x1234);
}

TEST_F(MessageDispatchTest, MixOpReachesAudioEngine) {
    MixOpMessage op(MIX_OP_SET_GAIN, 9, 6000);
    Dispatch(MSG_MIX_OP, op);

    ASSERT_EQ(GetDispatchRecord().mix_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().mix_ops[0].op, MIX_OP_SET_GAIN);
    EXPECT_EQ(GetDispatchRecord().mix_ops[0].track, 9);
    EXPECT_EQ(GetDispatchRecord().mix_ops[0].value, 6000);
}

// The mute mask uses the whole 16-bit field, which is where a dispatch path
// that copied only part of the payload would show up.
TEST_F(MessageDispatchTest, MixOpMuteMaskArrivesIntact) {
    MixOpMessage op(MIX_OP_SET_MUTE_MASK, 0, 0xBEEF);
    Dispatch(MSG_MIX_OP, op);

    ASSERT_EQ(GetDispatchRecord().mix_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().mix_ops[0].value, 0xBEEF);
}

TEST_F(MessageDispatchTest, TrackOpReachesAudioEngine) {
    TrackOpMessage op(TRACK_OP_SET_MIDI_IN, 12, TRACK_MIDI_IN_OMNI);
    Dispatch(MSG_TRACK_OP, op);

    ASSERT_EQ(GetDispatchRecord().track_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().track_ops[0].op, TRACK_OP_SET_MIDI_IN);
    EXPECT_EQ(GetDispatchRecord().track_ops[0].track, 12);
    EXPECT_EQ(GetDispatchRecord().track_ops[0].value, TRACK_MIDI_IN_OMNI);
}

// Off (0xFF) is the value a dispatch path that narrowed `value` to a signed
// byte somewhere would mangle into -1.
TEST_F(MessageDispatchTest, TrackOpMidiInOffArrivesIntact) {
    TrackOpMessage op(TRACK_OP_SET_MIDI_IN, 0, TRACK_MIDI_IN_OFF);
    Dispatch(MSG_TRACK_OP, op);

    ASSERT_EQ(GetDispatchRecord().track_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().track_ops[0].value, TRACK_MIDI_IN_OFF);
}

TEST_F(MessageDispatchTest, PoolAuditionNeverSelectsOrTriggersATrack) {
    Dispatch(MSG_SAMPLE_AUDITION, SampleAuditionMessage(1027));
    EXPECT_EQ(GetDispatchRecord().auditioned_samples, std::vector<uint16_t>{1027});
    EXPECT_TRUE(GetDispatchRecord().selected_samples.empty());
    EXPECT_TRUE(GetDispatchRecord().note_ons.empty());
}

TEST_F(MessageDispatchTest, PoolAuditionRejectsMalformedPayloadAndReportsFailure) {
    const uint8_t bytes[3] = {};
    for (size_t n: {size_t{0}, size_t{1}, size_t{3}}) {
        ProcessInterMcuMessage(MSG_SAMPLE_AUDITION, 1, bytes, n);
    }
    EXPECT_TRUE(GetDispatchRecord().auditioned_samples.empty());
    Dispatch(MSG_SAMPLE_AUDITION, SampleAuditionMessage(0));
    ASSERT_EQ(GetDispatchRecord().uart_sends.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().uart_sends[0].msg_type, MSG_ERROR);
    EXPECT_TRUE(GetDispatchRecord().selected_samples.empty());
}

TEST_F(MessageDispatchTest, SampleCtrlReachesAudioEngine) {
    SampleCtrlMessage ctrl(0, SAMPLE_REC_START, 1.0f);
    Dispatch(MSG_SAMPLE_CTRL, ctrl);

    ASSERT_EQ(GetDispatchRecord().sample_ctrls.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().sample_ctrls[0].cmd, SAMPLE_REC_START);
    EXPECT_FLOAT_EQ(GetDispatchRecord().sample_ctrls[0].rate, 1.0f);
}

TEST_F(MessageDispatchTest, EnvelopeReqReachesAudioEngine) {
    EnvelopeReqMessage req(7, 1256, 44100, 7000000);
    req.backend_session = WaveX::Comm::BackendSession();
    Dispatch(MSG_ENVELOPE_REQ, req);

    ASSERT_EQ(GetDispatchRecord().envelope_reqs.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().envelope_reqs[0].sample_id, 7);
    EXPECT_EQ(GetDispatchRecord().envelope_reqs[0].columns, 1256);
    EXPECT_EQ(GetDispatchRecord().envelope_reqs[0].start_frame, 44100u);
    EXPECT_EQ(GetDispatchRecord().envelope_reqs[0].end_frame, 7000000u);
}

// The edit message is the only thing that makes the sample-edit page's
// markers audible, so a silent dispatcher stub here would look exactly like
// "loop doesn't work" - which is how it presented before this path existed.
TEST_F(MessageDispatchTest, SampleEditReachesAudioEngine) {
    // A real Pool id, not 0: ids start at 1024, and the one-byte slot this
    // field replaced truncated every one of them to 0 - which then meant
    // "newest sample", so the edit landed on the wrong record while the
    // dispatch itself looked fine.
    SampleEditMessage edit(1025, 1, -35, 44100, 396900, 88200, 352800, 3, 250);
    edit.backend_session = WaveX::Comm::BackendSession();
    Dispatch(MSG_SAMPLE_EDIT_SET, edit);

    ASSERT_EQ(GetDispatchRecord().sample_edits.size(), 1u);
    const auto& got = GetDispatchRecord().sample_edits[0];
    EXPECT_EQ(got.sample_id, 1025);
    EXPECT_EQ(got.loop_enabled, 1);
    EXPECT_EQ(got.gain_db_x10, -35);
    EXPECT_EQ(got.start_frame, 44100u);
    EXPECT_EQ(got.end_frame, 396900u);
    EXPECT_EQ(got.loop_start, 88200u);
    EXPECT_EQ(got.loop_end, 352800u);
    // The fades ride on the same command, so a dispatcher that drops them
    // would present as "de-click does nothing" with everything else working.
    EXPECT_EQ(got.fade_in_ms, 3);
    EXPECT_EQ(got.fade_out_ms, 250);
}

// sample_id 0 means "every loaded sample" - the frontend's way of
// repopulating after its own restart without the backend tracking who has
// seen what. A dispatcher that dropped this would leave the UI permanently
// showing whatever it had cached.
// The loop gap rides on the play request, not on the sample's record,
// because it belongs to THIS audition: the browser wants a gap so a short
// file does not read as a drone, the editor wants none so the seam is heard
// as it will play. A dispatcher that dropped it would silently give both the
// same behaviour.
TEST_F(MessageDispatchTest, SamplePlayIndexCarriesTheLoopGap) {
    SamplePlayIndexMessage play(4, 300);
    Dispatch(MSG_SAMPLE_PLAY_INDEX_REQ, play);

    ASSERT_EQ(GetDispatchRecord().loop_gaps_ms.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().loop_gaps_ms[0], 300);
    ASSERT_EQ(GetDispatchRecord().play_index_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().play_index_requests[0], 4u);
}

TEST_F(MessageDispatchTest, SamplePlayIndexDefaultsToGapless) {
    SamplePlayIndexMessage play(4);
    Dispatch(MSG_SAMPLE_PLAY_INDEX_REQ, play);

    ASSERT_EQ(GetDispatchRecord().loop_gaps_ms.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().loop_gaps_ms[0], 0);
}

TEST_F(MessageDispatchTest, SampleMetaRequestReachesAudioEngine) {
    SampleMetaReqMessage req(0);
    Dispatch(MSG_SAMPLE_META_REQ, req);

    ASSERT_EQ(GetDispatchRecord().meta_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().meta_requests[0], 0);
}

TEST_F(MessageDispatchTest, SampleMetaRequestCanNameOneSample) {
    SampleMetaReqMessage req(9);
    Dispatch(MSG_SAMPLE_META_REQ, req);

    ASSERT_EQ(GetDispatchRecord().meta_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().meta_requests[0], 9);
}

TEST_F(MessageDispatchTest, DiagSubscribeReachesTelemetry) {
    DiagSubscribeMessage sub(1, 4);
    Dispatch(MSG_DIAG_SUBSCRIBE, sub);

    ASSERT_EQ(GetDispatchRecord().diag_subscribes.size(), 1u);
    EXPECT_TRUE(GetDispatchRecord().diag_subscribes[0].enable);
    EXPECT_EQ(GetDispatchRecord().diag_subscribes[0].interval_hz, 4);
}

// Unsubscribing must reach the backend too: without it the push keeps flowing
// after the diagnostics page closes, which is the whole cost the subscription
// exists to avoid.
TEST_F(MessageDispatchTest, DiagUnsubscribeReachesTelemetry) {
    DiagSubscribeMessage sub(0, 2);
    Dispatch(MSG_DIAG_SUBSCRIBE, sub);

    ASSERT_EQ(GetDispatchRecord().diag_subscribes.size(), 1u);
    EXPECT_FALSE(GetDispatchRecord().diag_subscribes[0].enable);
}

TEST_F(MessageDispatchTest, SampleLoadReachesAudioEngine) {
    SampleLoadMessage load(7, 44100, 44100, 1, 16, "/SAMPLES/kick.wav");
    Dispatch(MSG_SAMPLE_LOAD, load);

    ASSERT_EQ(GetDispatchRecord().sample_loads.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().sample_loads[0].sample_id, 7);
    EXPECT_STREQ(GetDispatchRecord().sample_loads[0].path, "/SAMPLES/kick.wav");
}

TEST_F(MessageDispatchTest, SampleLoadPathIsTerminatedAtTheDispatchBoundary) {
    std::vector<uint8_t> payload(sizeof(SampleLoadMessage), 0x41);
    ProcessInterMcuMessage(MSG_SAMPLE_LOAD, 1, payload.data(), payload.size());

    ASSERT_EQ(GetDispatchRecord().sample_loads.size(), 1u);
    const auto& forwarded = GetDispatchRecord().sample_loads[0];
    EXPECT_EQ(forwarded.path[sizeof(forwarded.path) - 1], '\0');
}

TEST_F(MessageDispatchTest, StatusRequestSendsSampleMemStatusResponse) {
    StatusRequestMessage req(STATUS_CATEGORY_SAMPLE_MEM);
    Dispatch(MSG_STATUS_REQUEST, req);

    EXPECT_EQ(GetDispatchRecord().get_sample_mem_status_calls, 1);
    ASSERT_EQ(GetDispatchRecord().uart_sends.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().uart_sends[0].msg_type, MSG_STATUS_RESPONSE);
}

TEST_F(MessageDispatchTest, BrowseRequestReachesFilesystem) {
    // Live wire format (see inter_mcu.cpp inter_mcu_send_browse_req):
    // [start_index u8][path bytes][NUL].
    const char* path = "/SAMPLES";
    uint8_t payload[1 + 9];
    payload[0] = 3;  // start_index
    std::memcpy(payload + 1, path, 9);
    ProcessInterMcuMessage(MSG_BROWSE_REQ, 1, payload, sizeof(payload));

    ASSERT_EQ(GetDispatchRecord().browse_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().browse_requests[0].path, "/SAMPLES");
    EXPECT_EQ(GetDispatchRecord().browse_requests[0].start_index, 3u);
}

// The path field of a CRC-valid frame carries NO guarantee of an in-payload
// NUL terminator; the handler must bound its scan to the payload instead of
// strlen()ing into whatever follows. A path that fills the payload exactly
// (no NUL anywhere) must be rejected.
TEST_F(MessageDispatchTest, BrowsePathWithoutTerminatorIsRejected) {
    uint8_t payload[1 + 4];
    payload[0] = 0;                       // start_index
    std::memcpy(payload + 1, "ABCD", 4);  // 4 bytes, deliberately no NUL
    ProcessInterMcuMessage(MSG_BROWSE_REQ, 1, payload, sizeof(payload));

    EXPECT_TRUE(GetDispatchRecord().browse_requests.empty());
}

// The handler's stack buffer holds 95 characters + NUL; a longer wire path
// must be rejected, not silently changed.
TEST_F(MessageDispatchTest, OverlongBrowsePathIsRejected) {
    std::string long_path(120, 'x');
    std::vector<uint8_t> payload(1 + long_path.size() + 1);
    payload[0] = 0;
    std::memcpy(payload.data() + 1, long_path.c_str(), long_path.size() + 1);
    ProcessInterMcuMessage(MSG_BROWSE_REQ, 1, payload.data(), static_cast<size_t>(payload.size()));

    EXPECT_TRUE(GetDispatchRecord().browse_requests.empty());
}

TEST_F(MessageDispatchTest, SamplePlayRequestForwardsThePath) {
    const char path[] = "/SAMPLES/kick.wav";
    ProcessInterMcuMessage(MSG_SAMPLE_PLAY_REQ,
                           1,
                           reinterpret_cast<const uint8_t*>(path),
                           sizeof(path));  // includes the NUL

    ASSERT_EQ(GetDispatchRecord().play_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().play_requests[0], "/SAMPLES/kick.wav");
}

// Same contract as the browse path above: a play-request path that fills the
// payload with no NUL anywhere must be bounded to the payload's bytes, and an
// overlong one truncated to the handler's 95-char buffer - never strlen()ed
// past the frame.
TEST_F(MessageDispatchTest, SamplePlayPathWithoutTerminatorIsBoundedToPayload) {
    const uint8_t payload[4] = {'A', 'B', 'C', 'D'};  // deliberately no NUL
    ProcessInterMcuMessage(MSG_SAMPLE_PLAY_REQ, 1, payload, sizeof(payload));

    ASSERT_EQ(GetDispatchRecord().play_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().play_requests[0], "ABCD");
}

TEST_F(MessageDispatchTest, OverlongSamplePlayPathIsTruncatedTo95Chars) {
    std::string long_path(120, 'y');
    ProcessInterMcuMessage(MSG_SAMPLE_PLAY_REQ,
                           1,
                           reinterpret_cast<const uint8_t*>(long_path.c_str()),
                           long_path.size());  // no NUL within payload_size

    ASSERT_EQ(GetDispatchRecord().play_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().play_requests[0], std::string(95, 'y'));
}

// A message type nothing routes must fall through the switch without
// touching any subsystem - the record must stay completely empty.
TEST_F(MessageDispatchTest, UnknownMessageTypeReachesNothing) {
    uint8_t payload[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    ProcessInterMcuMessage(0xEE, 1, payload, sizeof(payload));

    const DispatchRecord& r = GetDispatchRecord();
    EXPECT_TRUE(r.note_ons.empty());
    EXPECT_TRUE(r.note_offs.empty());
    EXPECT_TRUE(r.control_changes.empty());
    EXPECT_TRUE(r.sample_ctrls.empty());
    EXPECT_TRUE(r.sample_loads.empty());
    EXPECT_TRUE(r.browse_requests.empty());
    EXPECT_TRUE(r.play_requests.empty());
    EXPECT_TRUE(r.uart_sends.empty());
    EXPECT_TRUE(r.seq_transports.empty());
    EXPECT_TRUE(r.midi_ccs.empty());
}

TEST_F(MessageDispatchTest, SamplePlayIndexReachesFilesystem) {
    SamplePlayIndexMessage msg(42);
    Dispatch(MSG_SAMPLE_PLAY_INDEX_REQ, msg);

    ASSERT_EQ(GetDispatchRecord().play_index_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().play_index_requests[0], 42u);
}

TEST_F(MessageDispatchTest, SampleStopReachesFilesystem) {
    SampleStopReqMessage msg(0);
    Dispatch(MSG_SAMPLE_STOP_REQ, msg);

    ASSERT_EQ(GetDispatchRecord().stop_requests.size(), 1u);
}

TEST_F(MessageDispatchTest, CvCalSetReachesAudioEngine) {
    CvCalMessage cal(2, 1, 1.1f, -0.05f, 0.9f, 0.02f, 1.05f, -0.01f, 2.7f);
    Dispatch(MSG_CV_CAL_SET, cal);

    ASSERT_EQ(GetDispatchRecord().cv_cal_sets.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().cv_cal_sets[0].group, 2);
    EXPECT_EQ(GetDispatchRecord().cv_cal_sets[0].persist, 1);
    EXPECT_FLOAT_EQ(GetDispatchRecord().cv_cal_sets[0].cutoff_k, 2.7f);
}

TEST_F(MessageDispatchTest, CvCalGetReachesAudioEngine) {
    CvCalGetMessage get(4);
    Dispatch(MSG_CV_CAL_GET, get);
    ASSERT_EQ(GetDispatchRecord().cv_cal_gets.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().cv_cal_gets[0], 4);
}

TEST_F(MessageDispatchTest, CvTestReachesAudioEngine) {
    CvTestMessage test(0, 1, 0.5f, 0.1f, 1.0f);
    Dispatch(MSG_CV_TEST, test);
    ASSERT_EQ(GetDispatchRecord().cv_tests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().cv_tests[0].enable, 1);
    EXPECT_FLOAT_EQ(GetDispatchRecord().cv_tests[0].vca, 1.0f);
}

TEST_F(MessageDispatchTest, SeqTransportReachesAudioEngine) {
    SeqTransportMessage m(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, SEQ_INPUT_LIVE_RECORD, 1, 13000, 16);
    Dispatch(MSG_SEQ_TRANSPORT, m);

    ASSERT_EQ(GetDispatchRecord().seq_transports.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().seq_transports[0].command, SEQ_TRANSPORT_PLAY);
    EXPECT_EQ(GetDispatchRecord().seq_transports[0].clock_source, SEQ_CLOCK_MIDI);
    EXPECT_EQ(GetDispatchRecord().seq_transports[0].tempo_bpm_x100, 13000);
}

TEST_F(MessageDispatchTest, SeqPatternOpReachesAudioEngine) {
    SeqPatternOpMessage m(SEQ_OP_SET_STEP_MICRO, 2, 9, 3, 12, -7);
    Dispatch(MSG_SEQ_PATTERN_OP, m);

    ASSERT_EQ(GetDispatchRecord().seq_pattern_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().seq_pattern_ops[0].op, SEQ_OP_SET_STEP_MICRO);
    EXPECT_EQ(GetDispatchRecord().seq_pattern_ops[0].track, 2);
    EXPECT_EQ(GetDispatchRecord().seq_pattern_ops[0].step, 9);
    EXPECT_EQ(GetDispatchRecord().seq_pattern_ops[0].arg_s16, -7);
}

TEST_F(MessageDispatchTest, MidiClockEventReachesAudioEngine) {
    MidiClockEventMessage m(MIDI_CLK_TICK, 1, 500, 20833, 0);
    Dispatch(MSG_MIDI_CLOCK_EVENT, m);

    ASSERT_EQ(GetDispatchRecord().midi_clock_events.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().midi_clock_events[0].event, MIDI_CLK_TICK);
    EXPECT_EQ(GetDispatchRecord().midi_clock_events[0].esp_delta_us, 20833u);
}

TEST_F(MessageDispatchTest, MidiExpressionRejectsInvalidPayloads) {
    MidiPressureMessage m{127, 15};
    Dispatch(MSG_MIDI_PRESSURE, m);
    ASSERT_EQ(GetDispatchRecord().midi_pressures.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().midi_pressures[0].value, 127);
    EXPECT_EQ(GetDispatchRecord().midi_pressures[0].channel, 15);
    m.value = 128;
    Dispatch(MSG_MIDI_PRESSURE, m);
    m = {0, 16};
    Dispatch(MSG_MIDI_PRESSURE, m);
    EXPECT_EQ(GetDispatchRecord().midi_pressures.size(), 1u);
    Dispatch(MSG_MIDI_CC, MidiCcMessage{128, 1, 0});
    Dispatch(MSG_MIDI_CC, MidiCcMessage{1, 128, 0});
    Dispatch(MSG_MIDI_CC, MidiCcMessage{1, 0, 16});
    EXPECT_TRUE(GetDispatchRecord().midi_ccs.empty());
    GetDispatchRecord().sample_file_busy = true;
    Dispatch(MSG_MIDI_CC, MidiCcMessage{121, 0, 0});
    Dispatch(MSG_MIDI_PRESSURE, MidiPressureMessage{0, 0});
    EXPECT_EQ(GetDispatchRecord().midi_ccs.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().midi_pressures.size(), 2u);
    GetDispatchRecord().project_busy = true;
    Dispatch(MSG_MIDI_PRESSURE, MidiPressureMessage{1, 0});
    EXPECT_EQ(GetDispatchRecord().midi_pressures.size(), 2u);
}

TEST_F(MessageDispatchTest, MidiCcReachesAudioEngine) {
    MidiCcMessage m(74 /*filter cutoff CC*/, 90, 4);
    Dispatch(MSG_MIDI_CC, m);

    ASSERT_EQ(GetDispatchRecord().midi_ccs.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().midi_ccs[0].cc, 74);
    EXPECT_EQ(GetDispatchRecord().midi_ccs[0].value, 90);
    EXPECT_EQ(GetDispatchRecord().midi_ccs[0].channel, 4);
}

TEST_F(MessageDispatchTest, VoiceOpReachesAudioEngineWithBoundedPath) {
    VoiceOpMessage op(77, 3, VOICE_OP_SFZ_PROBE, "/Voices/piano.sfz");
    Dispatch(MSG_VOICE_OP, op);

    ASSERT_EQ(GetDispatchRecord().voice_ops.size(), 1u);
    const auto& got = GetDispatchRecord().voice_ops[0];
    EXPECT_EQ(got.request_id, 77u);
    EXPECT_EQ(got.slot, 3);
    EXPECT_EQ(got.op, VOICE_OP_SFZ_PROBE);
    EXPECT_STREQ(got.path, "/Voices/piano.sfz");
}

TEST_F(MessageDispatchTest, SetModSlotOpReachesAudioEngine) {
    // param-locks-and-modulation.md §9 stage 4: VOICE_OP_SET_MOD_SLOT rides
    // the same MSG_VOICE_OP/VoiceOpMessage as SFZ probe/load, distinguished by
    // `op` - it reaches the same dispatch record as any other VoiceOpMessage.
    VoiceOpMessage op(99, 5, 2, 6 /*SRC_LFO1*/, 1 /*DEST_CUTOFF*/, -12345, 2 /*CURVE_S*/, 1);
    Dispatch(MSG_VOICE_OP, op);

    ASSERT_EQ(GetDispatchRecord().voice_ops.size(), 1u);
    const auto& got = GetDispatchRecord().voice_ops[0];
    EXPECT_EQ(got.request_id, 99u);
    EXPECT_EQ(got.slot, 5);
    EXPECT_EQ(got.op, VOICE_OP_SET_MOD_SLOT);
    EXPECT_EQ(got.mod_slot_index, 2);
    EXPECT_EQ(got.mod_source, 6);
    EXPECT_EQ(got.mod_dest, 1);
    EXPECT_EQ(got.mod_depth, -12345);
    EXPECT_EQ(got.mod_curve, 2);
    EXPECT_EQ(got.mod_flags, 1);
    EXPECT_STREQ(got.path, "");
}

TEST_F(MessageDispatchTest, VoiceOpPathIsTerminatedAtDispatchBoundary) {
    std::vector<uint8_t> payload(sizeof(VoiceOpMessage), 0x41);
    ProcessInterMcuMessage(MSG_VOICE_OP, 1, payload.data(), payload.size());

    ASSERT_EQ(GetDispatchRecord().voice_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().voice_ops[0].path[BROWSE_PATH_MAX - 1], '\0');
}

TEST_F(MessageDispatchTest, TruncatedSeqAndMidiMessagesAreDropped) {
    uint8_t small[2] = {0, 1};
    ProcessInterMcuMessage(MSG_SEQ_TRANSPORT, 1, small, sizeof(small));
    ProcessInterMcuMessage(MSG_SEQ_PATTERN_OP, 2, small, sizeof(small));
    ProcessInterMcuMessage(MSG_MIDI_CLOCK_EVENT, 3, small, sizeof(small));
    ProcessInterMcuMessage(MSG_MIDI_CC, 4, small, 1);
    ProcessInterMcuMessage(MSG_VOICE_OP, 5, small, sizeof(small));
    EXPECT_TRUE(GetDispatchRecord().seq_transports.empty());
    EXPECT_TRUE(GetDispatchRecord().seq_pattern_ops.empty());
    EXPECT_TRUE(GetDispatchRecord().midi_clock_events.empty());
    EXPECT_TRUE(GetDispatchRecord().midi_ccs.empty());
    EXPECT_TRUE(GetDispatchRecord().voice_ops.empty());
}

TEST_F(MessageDispatchTest, TruncatedCvMessagesAreDropped) {
    uint8_t small[2] = {0, 1};
    ProcessInterMcuMessage(MSG_CV_CAL_SET, 1, small, sizeof(small));
    ProcessInterMcuMessage(MSG_CV_CAL_GET, 2, small, 1);
    ProcessInterMcuMessage(MSG_CV_TEST, 3, small, sizeof(small));
    EXPECT_TRUE(GetDispatchRecord().cv_cal_sets.empty());
    EXPECT_TRUE(GetDispatchRecord().cv_cal_gets.empty());
    EXPECT_TRUE(GetDispatchRecord().cv_tests.empty());
}

// Truncated payloads must be rejected before touching the subsystem, for
// every newly-wired handler (review H3's bug class, Daisy side).
TEST_F(MessageDispatchTest, TruncatedPayloadsAreDroppedNotDispatched) {
    uint8_t small[2] = {60, 100};

    ProcessInterMcuMessage(MSG_NOTE_ON, 1, small, sizeof(small));
    ProcessInterMcuMessage(MSG_NOTE_OFF, 2, small, sizeof(small));
    ProcessInterMcuMessage(MSG_CONTROL_CHANGE, 3, small, sizeof(small));
    ProcessInterMcuMessage(MSG_SAMPLE_CTRL, 4, small, sizeof(small));

    EXPECT_TRUE(GetDispatchRecord().note_ons.empty());
    EXPECT_TRUE(GetDispatchRecord().note_offs.empty());
    EXPECT_TRUE(GetDispatchRecord().control_changes.empty());
    EXPECT_TRUE(GetDispatchRecord().sample_ctrls.empty());
}

TEST_F(MessageDispatchTest, NullPayloadIsSafeForAllRoutedTypes) {
    const uint8_t types[] = {MSG_NOTE_ON,
                             MSG_NOTE_OFF,
                             MSG_CONTROL_CHANGE,
                             MSG_SAMPLE_CTRL,
                             MSG_SAMPLE_LOAD,
                             MSG_SAMPLE_DATA,
                             MSG_ENVELOPE_REQ,
                             MSG_STATUS_REQUEST,
                             MSG_BROWSE_REQ,
                             MSG_SAMPLE_PLAY_REQ,
                             MSG_SAMPLE_STOP_REQ,
                             MSG_SAMPLE_PLAY_INDEX_REQ};
    for (uint8_t t: types) {
        ProcessInterMcuMessage(t, 1, nullptr, 0);
    }

    const DispatchRecord& r = GetDispatchRecord();
    EXPECT_TRUE(r.note_ons.empty());
    EXPECT_TRUE(r.note_offs.empty());
    EXPECT_TRUE(r.control_changes.empty());
    EXPECT_TRUE(r.sample_ctrls.empty());
    EXPECT_TRUE(r.sample_loads.empty());
    EXPECT_TRUE(r.envelope_reqs.empty());
    EXPECT_TRUE(r.browse_requests.empty());
    EXPECT_TRUE(r.play_requests.empty());
    EXPECT_TRUE(r.stop_requests.empty());
    EXPECT_TRUE(r.play_index_requests.empty());
}

// Sample selection and unload reach the engine.
//
// This is the class of bug the dispatch suite exists for: MSG_NOTE_ON once had
// a log-only stub here and nothing noticed, because every unit test around it
// tested units rather than the routing between them. A new message is not
// wired until a test says the byte on the wire reaches the engine call.
TEST_F(MessageDispatchTest, SampleSelectReachesEngine) {
    WaveX::Protocol::SampleSelectMessage msg(7, 3);
    ProcessInterMcuMessage(
        MSG_SAMPLE_SELECT, 1, reinterpret_cast<const uint8_t*>(&msg), sizeof(msg));

    const DispatchRecord& r = GetDispatchRecord();
    ASSERT_EQ(r.selected_samples.size(), 1u);
    EXPECT_EQ(r.selected_samples[0].sample_id, 7);
    EXPECT_EQ(r.selected_samples[0].slot, 3);
}

TEST_F(MessageDispatchTest, SampleSelectZeroIsForwarded) {
    // 0 is meaningful, not a no-op: it clears that slot's binding.
    WaveX::Protocol::SampleSelectMessage msg(0, 5);
    ProcessInterMcuMessage(
        MSG_SAMPLE_SELECT, 1, reinterpret_cast<const uint8_t*>(&msg), sizeof(msg));

    ASSERT_EQ(GetDispatchRecord().selected_samples.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().selected_samples[0].sample_id, 0);
    EXPECT_EQ(GetDispatchRecord().selected_samples[0].slot, 5);
}

TEST_F(MessageDispatchTest, TrackBindingRequestReachesEngine) {
    WaveX::Protocol::TrackBindingReqMessage msg(9);
    ProcessInterMcuMessage(
        MSG_TRACK_BINDING_REQ, 1, reinterpret_cast<const uint8_t*>(&msg), sizeof(msg));

    const DispatchRecord& r = GetDispatchRecord();
    ASSERT_EQ(r.track_binding_requests.size(), 1u);
    EXPECT_EQ(r.track_binding_requests[0], 9);
}

TEST_F(MessageDispatchTest, SampleUnloadReachesEngine) {
    WaveX::Protocol::SampleUnloadMessage msg(3);
    ProcessInterMcuMessage(
        MSG_SAMPLE_UNLOAD, 1, reinterpret_cast<const uint8_t*>(&msg), sizeof(msg));

    const DispatchRecord& r = GetDispatchRecord();
    ASSERT_EQ(r.unloaded_samples.size(), 1u);
    EXPECT_EQ(r.unloaded_samples[0], 3);
}

TEST_F(MessageDispatchTest, SampleMetaPageRequestReachesEngine) {
    WaveX::Protocol::SampleMetaPageReqMessage msg(40, 8);
    ProcessInterMcuMessage(
        MSG_SAMPLE_META_PAGE_REQ, 1, reinterpret_cast<const uint8_t*>(&msg), sizeof(msg));

    const DispatchRecord& r = GetDispatchRecord();
    ASSERT_EQ(r.meta_page_requests.size(), 1u);
    EXPECT_EQ(r.meta_page_requests[0].first, 40);
    EXPECT_EQ(r.meta_page_requests[0].second, 8);
}

TEST_F(MessageDispatchTest, UndersizedSampleSelectIsRejected) {
    uint8_t truncated[1] = {0};
    ProcessInterMcuMessage(MSG_SAMPLE_SELECT, 1, truncated, sizeof(truncated));
    ProcessInterMcuMessage(MSG_SAMPLE_UNLOAD, 1, truncated, sizeof(truncated));
    ProcessInterMcuMessage(MSG_TRACK_BINDING_REQ, 1, truncated, sizeof(truncated));
    ProcessInterMcuMessage(MSG_SAMPLE_META_PAGE_REQ, 1, truncated, sizeof(truncated));

    EXPECT_TRUE(GetDispatchRecord().selected_samples.empty());
    EXPECT_TRUE(GetDispatchRecord().unloaded_samples.empty());
    EXPECT_TRUE(GetDispatchRecord().track_binding_requests.empty());
    EXPECT_TRUE(GetDispatchRecord().meta_page_requests.empty());
}

// --- Malformed-payload sweep ----------------------------------------------
//
// Everything above is a case test: one message type, one crafted input. Three
// of the August 2026 audit defects were bounds bugs in this dispatcher
// (af359b5 and b34c814 strlen'd a payload with no NUL inside it; 44b0215 was
// the same class one layer down), and case tests did not generalise - 44b0215
// hardened ValidateWaveXPacket and left the identical underflow in two public
// siblings 120 lines away, which survived until this remediation pass.
//
// So this sweeps the whole surface instead: every msg_type value including
// the unrouted ones, every payload length from empty to past the largest
// message struct, and several fill patterns. It is a deterministic cartesian
// product, not a fuzzer - no corpus, no RNG, no flakiness.
//
// TWO DETAILS CARRY THE TEST:
//
// 1. The payload is a heap vector sized EXACTLY to the length under test.
//    Every case test above uses a fixed stack array, so a read past the
//    intended length lands in adjacent stack and returns a plausible byte -
//    which is why BrowsePathWithoutTerminatorIsRejected would have
//    passed against pre-fix code in some builds. One byte past a right-sized
//    heap allocation is an ASan redzone.
// 2. The 0x41 fill contains no NUL anywhere. That is precisely the input
//    class that broke the browse and sample-play handlers: a path field the
//    handler treated as a C string when the frame never terminated it.
//
// Under an ordinary build the assertion is only "did not crash"; under
// `make test-asan` this becomes a real out-of-bounds detector across the
// entire dispatch surface. Run it that way when touching a handler.

namespace {

// Comfortably past the largest routed message struct, so every handler sees
// lengths on both sides of its own boundary. Not UART_MAX_PAYLOAD (2048):
// that would multiply the sweep by 8x for lengths no handler distinguishes.
constexpr size_t kMaxSweptPayload = 300;

const uint8_t kFillPatterns[] = {
    0x00,  // all-zero: NUL-terminated everywhere, the benign case
    0xFF,  // all-ones: maximal enum/index/length values
    0x41,  // 'A': no NUL anywhere, the unterminated-string class
    0x80,  // high bit set: sign-extension and signed-char paths
};

}  // namespace

TEST_F(MessageDispatchTest, MalformedPayloadSweepStaysInsideThePayload) {
    for (unsigned type = 0; type <= 0xFF; ++type) {
        for (uint8_t fill: kFillPatterns) {
            for (size_t len = 0; len <= kMaxSweptPayload; ++len) {
                GetDispatchRecord().Clear();

                // Exact-size heap allocation: byte [len] is a redzone.
                std::vector<uint8_t> payload(len, fill);
                ProcessInterMcuMessage(
                    static_cast<uint8_t>(type), 1, payload.empty() ? nullptr : payload.data(), len);
            }
        }
    }
}

// A zero-length payload cannot satisfy any handler's minimum, so none may
// run. This is the generalised form of the four hand-written Truncated*
// tests above, and it holds for message types that do not exist yet - which
// is how af359b5 got in, a handler written without the length guard that the
// handler directly above it already had.
TEST_F(MessageDispatchTest, EmptyPayloadReachesNoHandlerForAnyMessageType) {
    for (unsigned type = 0; type <= 0xFF; ++type) {
        GetDispatchRecord().Clear();
        ProcessInterMcuMessage(static_cast<uint8_t>(type), 1, nullptr, 0);
        EXPECT_EQ(GetDispatchRecord().TotalCalls(), 0u)
            << "msg_type 0x" << std::hex << type << " dispatched on an empty payload";
    }
}

}  // namespace

TEST_F(MessageDispatchTest, SequencerPageRequestReachesCallbackBoundary) {
    SeqPatternRequestMessage request;
    request.request_id = 0x12345678;
    request.track = 15;
    request.first_step = 48;
    Dispatch(MSG_SEQ_PATTERN_SYNC, request);
    ASSERT_EQ(GetDispatchRecord().seq_pattern_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().seq_pattern_requests[0].request_id, request.request_id);
    EXPECT_EQ(GetDispatchRecord().seq_pattern_requests[0].track, 15);
    EXPECT_EQ(GetDispatchRecord().seq_pattern_requests[0].first_step, 48);
}

TEST_F(MessageDispatchTest, TruncatedSequencerPageRequestsAreDropped) {
    uint8_t payload[sizeof(SeqPatternRequestMessage)] = {};
    for (size_t length = 0; length < sizeof(payload); ++length)
        ProcessInterMcuMessage(MSG_SEQ_PATTERN_SYNC, 1, payload, length);
    EXPECT_TRUE(GetDispatchRecord().seq_pattern_requests.empty());
}

TEST_F(MessageDispatchTest, PatternFileRequestIsDispatchedOnlyAtItsExactWireSize) {
    SeqFileOpMessage request;
    request.request_id = 123;
    request.op = SEQ_FILE_LOAD;
    std::strcpy(request.name, "Night");
    Dispatch(MSG_SEQ_FILE_OP, request);
    ASSERT_EQ(GetDispatchRecord().seq_file_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().seq_file_ops[0].request_id, 123u);
    uint8_t short_payload[sizeof(request)]{};
    for (size_t n = 0; n < sizeof(request); ++n)
        ProcessInterMcuMessage(MSG_SEQ_FILE_OP, 1, short_payload, n);
    EXPECT_EQ(GetDispatchRecord().seq_file_ops.size(), 1u);
}

TEST_F(MessageDispatchTest, PadSoundRequestRoutesOnlyExactPayload) {
    VoicePadSoundOpMessage m{123, 15, 15, PAD_SOUND_CUTOFF, 32, 1250};
    Dispatch(MSG_VOICE_PAD_SOUND_OP, m);
    ASSERT_EQ(GetDispatchRecord().pad_sound_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().pad_sound_ops[0].value, 1250);
    ProcessInterMcuMessage(
        MSG_VOICE_PAD_SOUND_OP, 2, reinterpret_cast<const uint8_t*>(&m), sizeof(m) - 1);
    EXPECT_EQ(GetDispatchRecord().pad_sound_ops.size(), 1u);
}

TEST_F(MessageDispatchTest, TrackStateRequestsRequireExactSize) {
    TrackStateRequest request{123, 15};
    Dispatch(MSG_TRACK_STATE_REQ, request);
    ASSERT_EQ(GetDispatchRecord().track_state_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().track_state_requests[0].request_id, 123u);
    for (size_t size = 0; size < sizeof(request); ++size)
        ProcessInterMcuMessage(
            MSG_TRACK_STATE_REQ, 1, reinterpret_cast<const uint8_t*>(&request), size);
    EXPECT_EQ(GetDispatchRecord().track_state_requests.size(), 1u);
}

TEST_F(MessageDispatchTest, TrackMidiInputCannotWrapAnInvalidWideValue) {
    Dispatch(MSG_TRACK_OP, TrackOpMessage{TRACK_OP_SET_MIDI_IN, 0, 257});
    Dispatch(MSG_TRACK_OP, TrackOpMessage{TRACK_OP_SET_PROGRAM_CHANGE, 0, 2});
    EXPECT_TRUE(GetDispatchRecord().track_ops.empty());
}

TEST_F(MessageDispatchTest, FilteredBrowseRequestReachesFilesystem) {
    uint8_t payload[100]{};
    const auto n = EncodeBrowseRequest(payload, sizeof(payload), "/kits", 20, BrowseFilter::Voices);
    ProcessInterMcuMessage(MSG_BROWSE_REQ, 1, payload, n);
    ASSERT_EQ(GetDispatchRecord().browse_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().browse_requests[0].filter, BrowseFilter::Voices);
    EXPECT_EQ(GetDispatchRecord().browse_requests[0].start_index, 20u);
}

TEST_F(MessageDispatchTest, KeyMapDispatchRequiresExactPayload) {
    VoiceKeyMapOpMessage m;
    m.request_id = 1;
    ProcessInterMcuMessage(
        MSG_VOICE_KEY_MAP_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m) - 1);
    EXPECT_TRUE(GetDispatchRecord().key_map_ops.empty());
    ProcessInterMcuMessage(
        MSG_VOICE_KEY_MAP_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m));
    ASSERT_EQ(GetDispatchRecord().key_map_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().key_map_ops[0].request_id, 1u);
}

TEST_F(MessageDispatchTest, OscillatorDispatchRequiresExactPayload) {
    VoiceOscOpMessage m;
    m.request_id = 1;
    ProcessInterMcuMessage(
        MSG_VOICE_OSC_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m) - 1);
    EXPECT_TRUE(GetDispatchRecord().osc_ops.empty());
    ProcessInterMcuMessage(MSG_VOICE_OSC_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m));
    ASSERT_EQ(GetDispatchRecord().osc_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().osc_ops[0].request_id, 1u);
}

TEST_F(MessageDispatchTest, ModulatorDispatchRequiresExactPayload) {
    VoiceModOpMessage m;
    m.request_id = 1;
    ProcessInterMcuMessage(
        MSG_VOICE_MOD_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m) - 1);
    EXPECT_TRUE(GetDispatchRecord().mod_ops.empty());
    ProcessInterMcuMessage(MSG_VOICE_MOD_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m));
    ASSERT_EQ(GetDispatchRecord().mod_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().mod_ops[0].request_id, 1u);
}

TEST_F(MessageDispatchTest, LfoDispatchRequiresExactPayload) {
    VoiceLfoOpMessage m;
    m.request_id = 1;
    ProcessInterMcuMessage(
        MSG_VOICE_LFO_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m) - 1);
    EXPECT_TRUE(GetDispatchRecord().lfo_ops.empty());
    ProcessInterMcuMessage(MSG_VOICE_LFO_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m));
    ASSERT_EQ(GetDispatchRecord().lfo_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().lfo_ops[0].request_id, 1u);
}

TEST_F(MessageDispatchTest, EditDispatchRequiresExactPayload) {
    VoiceEditOpMessage m;
    m.request_id = 1;
    ProcessInterMcuMessage(
        MSG_VOICE_EDIT_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m) - 1);
    EXPECT_TRUE(GetDispatchRecord().edit_ops.empty());
    ProcessInterMcuMessage(MSG_VOICE_EDIT_OP, 1, reinterpret_cast<const uint8_t*>(&m), sizeof(m));
    ASSERT_EQ(GetDispatchRecord().edit_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().edit_ops[0].request_id, 1u);
}

TEST_F(MessageDispatchTest, ProjectLeaseRoutesStatusButFreezesSessionMutations) {
    ProjectOpMessage request;
    request.request_id = 77;
    request.op = PROJECT_SAVE_COPY;
    std::strcpy(request.name, "Night");
    Dispatch(MSG_PROJECT_OP, request);
    ASSERT_EQ(GetDispatchRecord().project_ops.size(), 1u);
    ProcessInterMcuMessage(
        MSG_PROJECT_OP, 1, reinterpret_cast<const uint8_t*>(&request), sizeof(request) - 1);
    EXPECT_EQ(GetDispatchRecord().project_ops.size(), 1u);
    GetDispatchRecord().project_busy = true;
    Dispatch(MSG_NOTE_ON, NoteMessage(60, 100, 0));
    Dispatch(MSG_SAMPLE_LOAD, SampleLoadMessage{});
    Dispatch(MSG_MIX_OP, MixOpMessage(MIX_OP_SET_GAIN, 0, 0));
    Dispatch(
        MSG_SEQ_TRANSPORT,
        SeqTransportMessage{SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0});
    EXPECT_TRUE(GetDispatchRecord().note_ons.empty());
    EXPECT_TRUE(GetDispatchRecord().sample_loads.empty());
    EXPECT_TRUE(GetDispatchRecord().mix_ops.empty());
    EXPECT_TRUE(GetDispatchRecord().seq_transports.empty());
    Dispatch(
        MSG_SEQ_TRANSPORT,
        SeqTransportMessage{SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0});
    EXPECT_EQ(GetDispatchRecord().seq_transports.size(), 1u);
    Dispatch(MSG_NOTE_OFF, NoteMessage(60, 0, 0));
    EXPECT_EQ(GetDispatchRecord().note_offs.size(), 1u);
    request.op = PROJECT_GET;
    Dispatch(MSG_PROJECT_OP, request);
    EXPECT_EQ(GetDispatchRecord().project_ops.size(), 2u);
}

TEST_F(MessageDispatchTest, PatternSlotsValidateBeforeRoutingAndRemainReadableDuringLease) {
    SeqSlotOpMessage request;
    request.request_id = 42;
    request.slot = 127;
    GetDispatchRecord().project_busy = true;
    for (size_t n = 0; n < sizeof(request); ++n)
        ProcessInterMcuMessage(MSG_SEQ_SLOT_OP, 1, reinterpret_cast<uint8_t*>(&request), n);
    EXPECT_TRUE(GetDispatchRecord().seq_slot_ops.empty());
    request.slot = 128;
    Dispatch(MSG_SEQ_SLOT_OP, request);
    EXPECT_TRUE(GetDispatchRecord().seq_slot_ops.empty());
    request.slot = 127;
    Dispatch(MSG_SEQ_SLOT_OP, request);
    ASSERT_EQ(GetDispatchRecord().seq_slot_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().seq_slot_ops[0].slot, 127);
}

TEST_F(MessageDispatchTest, ScopedPatternEditsRejectMalformedAndProjectLeaseButReadsRemain) {
    SeqSlotEditMessage edit;
    edit.epoch = 8;
    edit.pattern = 127;
    edit.edit = {SEQ_OP_SET_PAD, 15, 63, 2, 99, 0};
    for (size_t n = 0; n < sizeof(edit); ++n)
        ProcessInterMcuMessage(MSG_SEQ_SLOT_EDIT, 1, reinterpret_cast<uint8_t*>(&edit), n);
    EXPECT_TRUE(GetDispatchRecord().seq_slot_edits.empty());
    Dispatch(MSG_SEQ_SLOT_EDIT, edit);
    ASSERT_EQ(GetDispatchRecord().seq_slot_edits.size(), 1u);
    GetDispatchRecord().project_busy = true;
    Dispatch(MSG_SEQ_SLOT_EDIT, edit);
    EXPECT_EQ(GetDispatchRecord().seq_slot_edits.size(), 1u);
    SeqPatternRequestMessage request;
    request.request_id = 4;
    Dispatch(MSG_SEQ_SLOT_PAGE, request);
    EXPECT_EQ(GetDispatchRecord().seq_slot_pages.size(), 1u);
    Dispatch(MSG_MIDI_CLOCK_EVENT,
             MidiClockEventMessage{});  // engine owns allowed clock-event filtering
    EXPECT_EQ(GetDispatchRecord().midi_clock_events.size(), 1u);
}

TEST_F(MessageDispatchTest, SongReadAndStopRemainRoutableAndMalformedCommandsAreRejected) {
    SeqSongOpMessage request;
    request.request_id = 88;
    request.song = 15;
    GetDispatchRecord().project_busy = true;
    for (size_t n = 0; n < sizeof(request); ++n)
        ProcessInterMcuMessage(MSG_SEQ_SONG_OP, 1, reinterpret_cast<uint8_t*>(&request), n);
    EXPECT_TRUE(GetDispatchRecord().seq_song_ops.empty());
    request.song = 16;
    Dispatch(MSG_SEQ_SONG_OP, request);
    EXPECT_TRUE(GetDispatchRecord().seq_song_ops.empty());
    request.song = 15;
    Dispatch(MSG_SEQ_SONG_OP, request);
    request.op = SEQ_SONG_STOP;
    Dispatch(MSG_SEQ_SONG_OP, request);
    ASSERT_EQ(GetDispatchRecord().seq_song_ops.size(), 2u);
    EXPECT_EQ(GetDispatchRecord().seq_song_ops[1].op, SEQ_SONG_STOP);
}

TEST_F(MessageDispatchTest, PlayheadIsReadOnlyAndRejectsMalformedRequests) {
    SamplePlayheadRequest request{123, 500, 4};
    GetDispatchRecord().project_busy = true;
    for (size_t n = 0; n < sizeof(request); ++n)
        ProcessInterMcuMessage(MSG_SAMPLE_PLAYHEAD, 1, reinterpret_cast<uint8_t*>(&request), n);
    EXPECT_TRUE(GetDispatchRecord().playhead_requests.empty());
    Dispatch(MSG_SAMPLE_PLAYHEAD, request);
    ASSERT_EQ(GetDispatchRecord().playhead_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().playhead_requests[0].sample_id, 500);
    request.request_id = 0;
    Dispatch(MSG_SAMPLE_PLAYHEAD, request);
    EXPECT_EQ(GetDispatchRecord().playhead_requests.size(), 1u);
}

TEST_F(MessageDispatchTest, BankCommandsAreExactAndStorageLeaseBlocksMutations) {
    BankOpMessage request;
    request.request_id = 1;
    request.op = BANK_CLEAR_COPY;
    auto* bytes = reinterpret_cast<const uint8_t*>(&request);
    for (size_t n = 0; n < sizeof(request); ++n)
        ProcessInterMcuMessage(MSG_BANK_OP, 1, bytes, n);
    EXPECT_TRUE(GetDispatchRecord().bank_ops.empty());
    request.slot = 128;
    Dispatch(MSG_BANK_OP, request);
    EXPECT_TRUE(GetDispatchRecord().bank_ops.empty());
    request.slot = 127;
    Dispatch(MSG_BANK_OP, request);
    ASSERT_EQ(GetDispatchRecord().bank_ops.size(), 1u);
    GetDispatchRecord().bank_busy = true;
    Dispatch(MSG_NOTE_ON, NoteMessage(60, 100, 0));
    Dispatch(MSG_NOTE_OFF, NoteMessage(60, 0, 0));
    Dispatch(MSG_SEQ_FILE_OP, SeqFileOpMessage{2, SEQ_FILE_SAVE_COPY, {}, "Blocked"});
    EXPECT_TRUE(GetDispatchRecord().note_ons.empty());
    EXPECT_TRUE(GetDispatchRecord().seq_file_ops.empty());
    EXPECT_EQ(GetDispatchRecord().note_offs.size(), 1u);
    request.op = BANK_GET;
    request.request_id = 3;
    Dispatch(MSG_BANK_OP, request);
    EXPECT_EQ(GetDispatchRecord().bank_ops.size(), 2u);
}

TEST_F(MessageDispatchTest, MidiProgramValidatesAndReachesForegroundAdmission) {
    MidiProgramMessage message(127, 15);
    const auto* bytes = reinterpret_cast<const uint8_t*>(&message);
    for (size_t size = 0; size < sizeof(message); ++size)
        ProcessInterMcuMessage(MSG_MIDI_PROGRAM, 1, bytes, size);
    EXPECT_TRUE(GetDispatchRecord().midi_programs.empty());
    message.reserved = 1;
    Dispatch(MSG_MIDI_PROGRAM, message);
    message = MidiProgramMessage(128, 0);
    Dispatch(MSG_MIDI_PROGRAM, message);
    message = MidiProgramMessage(0, 16);
    Dispatch(MSG_MIDI_PROGRAM, message);
    EXPECT_TRUE(GetDispatchRecord().midi_programs.empty());
    message = MidiProgramMessage(127, 15);
    GetDispatchRecord().bank_busy = true;  // session owner rejects, without queuing
    Dispatch(MSG_MIDI_PROGRAM, message);
    ASSERT_EQ(GetDispatchRecord().midi_programs.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().midi_programs[0].program, 127);
    EXPECT_EQ(GetDispatchRecord().midi_programs[0].channel, 15);
}

TEST_F(MessageDispatchTest, SlotTransferValidatesAndReachesBusyAdmission) {
    BankSlotOpMessage request;
    request.request_id = 1;
    request.source_slot = 127;
    const auto* bytes = reinterpret_cast<const uint8_t*>(&request);
    for (size_t size = 0; size < sizeof(request); ++size)
        ProcessInterMcuMessage(MSG_BANK_SLOT_OP, 1, bytes, size);
    EXPECT_TRUE(GetDispatchRecord().bank_slot_ops.empty());
    request.destination_slot = 128;
    Dispatch(MSG_BANK_SLOT_OP, request);
    EXPECT_TRUE(GetDispatchRecord().bank_slot_ops.empty());
    request.destination_slot = 0;
    GetDispatchRecord().bank_busy = true;
    Dispatch(MSG_BANK_SLOT_OP, request);
    ASSERT_EQ(GetDispatchRecord().bank_slot_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().bank_slot_ops[0].source_slot, 127);
}

TEST_F(MessageDispatchTest, BankImportValidatesAndReachesBusyAdmission) {
    BankImportMessage request;
    request.request_id = 1;
    request.op = BANK_IMPORT_REPLACE;
    request.flags = BANK_CONFIRM_REPLACE;
    request.selection[3] = 0x80000000u;
    const auto* bytes = reinterpret_cast<const uint8_t*>(&request);
    for (size_t size = 0; size < sizeof(request); ++size)
        ProcessInterMcuMessage(MSG_BANK_IMPORT, 1, bytes, size);
    EXPECT_TRUE(GetDispatchRecord().bank_imports.empty());
    request.selection[3] = 0;  // empty selection
    Dispatch(MSG_BANK_IMPORT, request);
    EXPECT_TRUE(GetDispatchRecord().bank_imports.empty());
    request.selection[3] = 0x80000000u;
    GetDispatchRecord().bank_busy = true;  // the session owner decides, without queuing
    Dispatch(MSG_BANK_IMPORT, request);
    ASSERT_EQ(GetDispatchRecord().bank_imports.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().bank_imports[0].selection[3], 0x80000000u);
}

TEST_F(MessageDispatchTest, BankExportValidatesAndReachesBusyAdmission) {
    BankExportMessage request;
    request.request_id = 1;
    std::strcpy(request.name, "Gig set");
    const auto* bytes = reinterpret_cast<const uint8_t*>(&request);
    for (size_t size = 0; size < sizeof(request); ++size)
        ProcessInterMcuMessage(MSG_BANK_EXPORT, 1, bytes, size);
    EXPECT_TRUE(GetDispatchRecord().bank_exports.empty());
    request.flags = 1;
    Dispatch(MSG_BANK_EXPORT, request);
    EXPECT_TRUE(GetDispatchRecord().bank_exports.empty());
    request.flags = 0;
    GetDispatchRecord().bank_busy = true;
    Dispatch(MSG_BANK_EXPORT, request);
    ASSERT_EQ(GetDispatchRecord().bank_exports.size(), 1u);
    EXPECT_STREQ(GetDispatchRecord().bank_exports[0].name, "Gig set");
}

TEST_F(MessageDispatchTest, PoolCommandsAndPageReadsReachTheEngineEvenWhileJobsRun) {
    PoolOpMessage op;
    op.request_id = 1;
    op.op = POOL_RENAME;
    op.slot = 127;
    op.id = 9;
    op.revision = 2;
    std::strcpy(op.name, "Lead");
    const auto* bytes = reinterpret_cast<const uint8_t*>(&op);
    for (size_t size = 0; size < sizeof(op); ++size)
        ProcessInterMcuMessage(MSG_POOL_OP, 1, bytes, size);
    EXPECT_TRUE(GetDispatchRecord().pool_ops.empty());
    op.dest = 1;  // Rename takes no destination
    Dispatch(MSG_POOL_OP, op);
    EXPECT_TRUE(GetDispatchRecord().pool_ops.empty());
    op.dest = 0;
    // Busy owners answer through the Pool status, not by dropping the frame.
    GetDispatchRecord().bank_busy = true;
    GetDispatchRecord().project_busy = true;
    Dispatch(MSG_POOL_OP, op);
    ASSERT_EQ(GetDispatchRecord().pool_ops.size(), 1u);
    EXPECT_STREQ(GetDispatchRecord().pool_ops[0].name, "Lead");

    PoolPageReqMessage page;
    page.request_id = 2;
    page.page = POOL_PAGES;
    Dispatch(MSG_POOL_PAGE_REQ, page);
    EXPECT_TRUE(GetDispatchRecord().pool_pages.empty());
    page.page = POOL_PAGES - 1;
    Dispatch(MSG_POOL_PAGE_REQ, page);
    ASSERT_EQ(GetDispatchRecord().pool_pages.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().pool_pages[0].page, POOL_PAGES - 1);
}

TEST_F(MessageDispatchTest, PresetCommandsPagesAndEditsReachTheEngineAsCompleteValidPayloads) {
    PresetOpMessage op;
    op.request_id = 1;
    op.op = PRESET_RENAME;
    op.slot = 127;
    op.id = 9;
    op.revision = 2;
    std::strcpy(op.name, "Strings");
    const auto* bytes = reinterpret_cast<const uint8_t*>(&op);
    for (size_t size = 0; size < sizeof(op); ++size)
        ProcessInterMcuMessage(MSG_PRESET_OP, 1, bytes, size);
    EXPECT_TRUE(GetDispatchRecord().preset_ops.empty());
    op.dest = 1;  // Rename takes no destination
    Dispatch(MSG_PRESET_OP, op);
    EXPECT_TRUE(GetDispatchRecord().preset_ops.empty());
    op.dest = 0;
    // Busy owners answer through the Preset status, not by dropping the frame.
    GetDispatchRecord().bank_busy = true;
    GetDispatchRecord().project_busy = true;
    Dispatch(MSG_PRESET_OP, op);
    ASSERT_EQ(GetDispatchRecord().preset_ops.size(), 1u);
    EXPECT_STREQ(GetDispatchRecord().preset_ops[0].name, "Strings");

    PresetPageReqMessage page;
    page.request_id = 2;
    page.page = PRESET_PAGES;
    Dispatch(MSG_PRESET_PAGE_REQ, page);
    EXPECT_TRUE(GetDispatchRecord().preset_pages.empty());
    page.page = PRESET_PAGES - 1;
    Dispatch(MSG_PRESET_PAGE_REQ, page);
    ASSERT_EQ(GetDispatchRecord().preset_pages.size(), 1u);

    PresetEditOpMessage edit;
    edit.request_id = 3;
    edit.op = PRESET_EDIT_SET_TYPE;
    edit.slot = 4;
    edit.id = 7;
    edit.revision = 1;
    edit.type = 9;  // neither melodic nor drum
    Dispatch(MSG_PRESET_EDIT_OP, edit);
    EXPECT_TRUE(GetDispatchRecord().preset_edits.empty());
    edit.type = PRESET_TYPE_DRUM;
    Dispatch(MSG_PRESET_EDIT_OP, edit);
    ASSERT_EQ(GetDispatchRecord().preset_edits.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().preset_edits[0].type, PRESET_TYPE_DRUM);
}

TEST_F(MessageDispatchTest, AllocationEditsReachEngineOnlyAsCompletePayloadsOutsideProjectLease) {
    AllocationOpMessage op;
    op.request_id = 1;
    op.revision = 2;
    op.op = ALLOC_SET;
    for (size_t size = 0; size < sizeof(op); ++size)
        ProcessInterMcuMessage(MSG_ALLOC_OP, 1, reinterpret_cast<const uint8_t*>(&op), size);
    EXPECT_TRUE(GetDispatchRecord().allocation_ops.empty());
    Dispatch(MSG_ALLOC_OP, op);
    ASSERT_EQ(GetDispatchRecord().allocation_ops.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().allocation_ops[0].request_id, 1u);
    GetDispatchRecord().project_busy = true;
    Dispatch(MSG_ALLOC_OP, op);
    EXPECT_EQ(GetDispatchRecord().allocation_ops.size(), 1u);
}

TEST_F(MessageDispatchTest, MelodicRequestChecksEveryLengthAndUnalignedStep) {
    SeqPatternRequestMessage r{42, 15, 63, 0};
    for (size_t n = 0; n < sizeof(r); ++n)
        ProcessInterMcuMessage(MSG_SEQ_NOTES, 1, reinterpret_cast<uint8_t*>(&r), n);
    EXPECT_TRUE(GetDispatchRecord().seq_notes_requests.empty());
    r.reserved = 1;
    Dispatch(MSG_SEQ_NOTES, r);
    EXPECT_TRUE(GetDispatchRecord().seq_notes_requests.empty());
    r.reserved = 0;
    Dispatch(MSG_SEQ_NOTES, r);
    ASSERT_EQ(GetDispatchRecord().seq_notes_requests.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().seq_notes_requests[0].first_step, 63);
}

TEST_F(MessageDispatchTest, SampleFileValidatesAndStorageLeasePreservesStopAndPolling) {
    SampleFileOpMessage request;
    request.request_id = 42;
    for (size_t n = 0; n < sizeof(request); ++n)
        ProcessInterMcuMessage(MSG_SAMPLE_FILE_OP, 1, reinterpret_cast<uint8_t*>(&request), n);
    EXPECT_TRUE(GetDispatchRecord().sample_file_ops.empty());
    request.op = 255;
    Dispatch(MSG_SAMPLE_FILE_OP, request);
    EXPECT_TRUE(GetDispatchRecord().sample_file_ops.empty());
    request.op = SAMPLE_FILE_GET;
    GetDispatchRecord().sample_file_busy = true;
    Dispatch(MSG_SAMPLE_FILE_OP, request);
    EXPECT_EQ(GetDispatchRecord().sample_file_ops.size(), 1u);
    Dispatch(MSG_SAMPLE_EDIT_SET, SampleEditMessage{});
    Dispatch(MSG_SAMPLE_LOAD, SampleLoadMessage{});
    EXPECT_TRUE(GetDispatchRecord().sample_edits.empty());
    EXPECT_TRUE(GetDispatchRecord().sample_loads.empty());
    Dispatch(MSG_NOTE_OFF, NoteMessage(60, 0, 0));
    EXPECT_EQ(GetDispatchRecord().note_offs.size(), 1u);
}

TEST_F(MessageDispatchTest, StereoSnapRejectsMalformedAndTruncatedRequests) {
    SampleSeamRequest r;
    r.request_id = 99;
    r.expected.sample_id = 1025;
    r.expected.backend_session = WaveX::Comm::BackendSession();
    for (size_t n = 0; n < sizeof(r); ++n)
        ProcessInterMcuMessage(MSG_SAMPLE_SEAM_REQ, 1, reinterpret_cast<uint8_t*>(&r), n);
    EXPECT_TRUE(GetDispatchRecord().sample_seams.empty());
    r.radius = 2049;
    Dispatch(MSG_SAMPLE_SEAM_REQ, r);
    EXPECT_TRUE(GetDispatchRecord().sample_seams.empty());
    r.radius = 512;
    Dispatch(MSG_SAMPLE_SEAM_REQ, r);
    ASSERT_EQ(GetDispatchRecord().sample_seams.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().sample_seams[0].request_id, 99u);
}

TEST_F(MessageDispatchTest, RecordingRejectsTruncatedAndInvalidRequests) {
    RecordOpMessage r;
    r.request_id = 99;
    for (size_t n = 0; n < sizeof(r); ++n)
        ProcessInterMcuMessage(MSG_REC_OP, 1, reinterpret_cast<uint8_t*>(&r), n);
    EXPECT_TRUE(GetDispatchRecord().record_ops.empty());
    r.source = 4;
    Dispatch(MSG_REC_OP, r);
    EXPECT_TRUE(GetDispatchRecord().record_ops.empty());
    r.source = REC_INTERNAL_MIX;
    Dispatch(MSG_REC_OP, r);
    ASSERT_EQ(GetDispatchRecord().record_ops.size(), 1u);
}

TEST_F(MessageDispatchTest, CorrelatedBrowseRetainsRequestIdentityAndRejectsUnknownVersion) {
    BrowsePageRequest request;
    request.request_id = 345;
    request.start_index = 499;
    request.filter = BrowseFilter::Samples;
    std::strcpy(request.path, "/sounds");
    Dispatch(MSG_BROWSE_PAGE_REQ, request);
    ASSERT_EQ(GetDispatchRecord().browse_requests.size(), 1u);
    const auto& call = GetDispatchRecord().browse_requests.front();
    EXPECT_EQ(call.request_id, 345u);
    EXPECT_EQ(call.start_index, 499u);
    EXPECT_EQ(call.path, "/sounds");
    request.version = 1;
    Dispatch(MSG_BROWSE_PAGE_REQ, request);
    EXPECT_EQ(GetDispatchRecord().browse_requests.size(), 1u);
}

TEST_F(MessageDispatchTest, CorrelatedLoadRetainsIdentityAndRejectsMalformedRequests) {
    SampleLoadRequest request;
    request.request_id = 0x12345678;
    std::strcpy(request.sample.path, "/kick.wav");
    Dispatch(MSG_SAMPLE_LOAD_REQ, request);
    ASSERT_EQ(WaveX::Test::GetDispatchRecord().sample_loads.size(), 1u);
    EXPECT_EQ(WaveX::Test::GetDispatchRecord().sample_load_request_ids.back(), request.request_id);
    request.version = 2;
    Dispatch(MSG_SAMPLE_LOAD_REQ, request);
    request.version = 1;
    request.request_id = 0;
    Dispatch(MSG_SAMPLE_LOAD_REQ, request);
    request.request_id = 2;
    std::memset(request.sample.path, 'x', sizeof(request.sample.path));
    Dispatch(MSG_SAMPLE_LOAD_REQ, request);
    EXPECT_EQ(WaveX::Test::GetDispatchRecord().sample_loads.size(), 1u);
}

TEST_F(MessageDispatchTest, CorrelatedLoadReachesEngineForBusyRefusalInsteadOfSilentDrop) {
    SampleLoadRequest request;
    request.request_id = 42;
    std::strcpy(request.sample.path, "/kick.wav");
    GetDispatchRecord().project_busy = true;
    Dispatch(MSG_SAMPLE_LOAD_REQ, request);
    ASSERT_EQ(GetDispatchRecord().sample_load_request_ids.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().sample_load_request_ids.back(), 42u);
}

TEST_F(MessageDispatchTest, UsbStorageValidatesAndAllowsPollingAndCancelDuringLease) {
    UsbStorageOpMessage r;
    r.request_id = 42;
    for (size_t n = 0; n < sizeof(r); ++n)
        ProcessInterMcuMessage(MSG_USB_STORAGE_OP, 1, reinterpret_cast<uint8_t*>(&r), n);
    EXPECT_TRUE(GetDispatchRecord().usb_storage_ops.empty());
    r.op = 255;
    Dispatch(MSG_USB_STORAGE_OP, r);
    EXPECT_TRUE(GetDispatchRecord().usb_storage_ops.empty());
    GetDispatchRecord().sample_file_busy = true;
    r.op = USB_STORAGE_GET;
    Dispatch(MSG_USB_STORAGE_OP, r);
    r.op = USB_STORAGE_CANCEL;
    r.target_id = 41;
    Dispatch(MSG_USB_STORAGE_OP, r);
    ASSERT_EQ(GetDispatchRecord().usb_storage_ops.size(), 2u);
    EXPECT_EQ(GetDispatchRecord().usb_storage_ops.back().target_id, 41u);
    Dispatch(MSG_NOTE_ON, NoteMessage(60, 100, 0));
    EXPECT_TRUE(GetDispatchRecord().note_ons.empty());
    Dispatch(MSG_NOTE_OFF, NoteMessage(60, 0, 0));
    EXPECT_EQ(GetDispatchRecord().note_offs.size(), 1u);
}

TEST_F(MessageDispatchTest, UsbResidentLeaseAllowsNotesAndTransportButExcludesStreamingAndFiles) {
    auto& record = GetDispatchRecord();
    record.sample_file_busy = record.usb_resident_playback = true;
    Dispatch(MSG_NOTE_ON, NoteMessage(60, 100, 0));
    Dispatch(MSG_NOTE_OFF, NoteMessage(60, 0, 0));
    SeqTransportMessage transport;
    transport.command = SEQ_TRANSPORT_PLAY;
    Dispatch(MSG_SEQ_TRANSPORT, transport);
    EXPECT_EQ(record.note_ons.size(), 1u);
    EXPECT_EQ(record.note_offs.size(), 1u);
    EXPECT_EQ(record.seq_transports.size(), 1u);
    VoiceArpOpMessage arp;
    arp.request_id = 7;
    Dispatch(MSG_VOICE_ARP_OP, arp);
    EXPECT_EQ(record.arp_ops.size(), 1u);
    SampleLoadMessage load;
    Dispatch(MSG_SAMPLE_LOAD, load);
    EXPECT_TRUE(record.sample_loads.empty());
    record.project_busy = true;
    Dispatch(MSG_NOTE_ON, NoteMessage(61, 100, 0));
    EXPECT_EQ(record.note_ons.size(), 1u);
}

TEST_F(MessageDispatchTest, ReusedSampleIdRejectsOldBootEditsAndSeamsBeforeEngineMutation) {
    SampleEditMessage edit(1024, 1, -35, 100, 400, 150, 350);
    edit.backend_session = WaveX::Comm::BackendSession();
    SampleSeamRequest seam;
    seam.request_id = 1;
    seam.expected = edit;
    EnvelopeReqMessage envelope(1024, 256, 0, 65536);
    envelope.backend_session = edit.backend_session;
    WaveX::Comm::InitBackendSession(0x87654321, 0xabcdef12);
    Dispatch(MSG_SAMPLE_EDIT_SET, edit);
    Dispatch(MSG_SAMPLE_SEAM_REQ, seam);
    Dispatch(MSG_ENVELOPE_REQ, envelope);
    EXPECT_TRUE(GetDispatchRecord().sample_edits.empty());
    EXPECT_TRUE(GetDispatchRecord().sample_seams.empty());
    EXPECT_TRUE(GetDispatchRecord().envelope_reqs.empty());
    edit.backend_session = WaveX::Comm::BackendSession();
    Dispatch(MSG_SAMPLE_EDIT_SET, edit);
    ASSERT_EQ(GetDispatchRecord().sample_edits.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().sample_edits.back().sample_id, 1024);
    seam.expected = edit;
    envelope.backend_session = edit.backend_session;
    Dispatch(MSG_SAMPLE_SEAM_REQ, seam);
    Dispatch(MSG_ENVELOPE_REQ, envelope);
    ASSERT_EQ(GetDispatchRecord().sample_seams.size(), 1u);
    EXPECT_EQ(GetDispatchRecord().sample_seams.back().expected.backend_session, 0u);
    EXPECT_EQ(GetDispatchRecord().envelope_reqs.size(), 1u);
    WaveX::Comm::InitBackendSession(0, 0);
    edit.backend_session = 0;
    Dispatch(MSG_SAMPLE_EDIT_SET, edit);
    EXPECT_EQ(GetDispatchRecord().sample_edits.size(), 1u);
}
