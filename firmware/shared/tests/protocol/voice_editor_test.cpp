#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
using namespace WaveX::Protocol;

// Kit pads use the General MIDI drum range: pad 1 is the GM kick, pad 16 the
// ride cymbal 1, in GM order. Remapping and a second pad bank are deferred.
TEST(VoiceEditorProtocol, KitPadsOccupyTheGeneralMidiDrumRange) {
    EXPECT_EQ(VOICE_PAD_COUNT, 16);
    EXPECT_EQ(VOICE_PAD_FIRST_NOTE, 36);
    EXPECT_EQ(VOICE_PAD_FIRST_NOTE + 2, 38);  // snare
    EXPECT_EQ(VOICE_PAD_FIRST_NOTE + 6, 42);  // closed hi-hat
    EXPECT_EQ(VOICE_PAD_FIRST_NOTE + VOICE_PAD_COUNT - 1, 51);
}
TEST(VoiceEditorProtocol, NewPadSaveAndReadRequestsRoundTrip) {
    for (uint8_t op = VOICE_OP_NEW; op <= VOICE_OP_SET_TAGS; ++op) {
        VoiceOpMessage in(0x12345678, 15, op, "Bench kit");
        in.tags = 0xA5;
        in.revision = 0xABCDEF34;
        in.pad_index = 15;
        in.pad_choke = 7;
        in.pad_sample_id = 0x7654;
        in.voice_id = 0xCAFEF00Du;
        std::array<uint8_t, 512> wire{};
        ASSERT_GT(
            ProtocolHandler::CreatePacket(wire.data(), wire.size(), MSG_VOICE_OP, &in, sizeof(in)),
            0);
        VoiceOpMessage out;
        ASSERT_TRUE(ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_OP, &out, sizeof(out)));
        EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    }
}
TEST(VoiceEditorProtocol, PadIdentityAndMutationOutcomeRoundTrip) {
    VoiceZoneSyncMessage in;
    in.request_id = 0x1234;
    in.completed_request_id = 0xABCD;
    in.voice = 127;
    in.voice_id = 0x8765ABCDu;
    in.tags = 0x93;
    in.revision = 0xDCBA9876;
    in.loaded = 1;
    in.mode = 1;
    in.editable = 1;
    in.error = VOICE_ERROR_NO_SPACE;
    std::strcpy(in.name, "Sparse kit");
    in.pads[15] = {65530, 9, 75};
    std::array<uint8_t, 128> wire{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  wire.data(), wire.size(), MSG_VOICE_ZONE_SYNC, &in, sizeof(in)),
              0);
    VoiceZoneSyncMessage out;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_ZONE_SYNC, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
}
TEST(VoiceEditorProtocol, NamesCannotEscapeVoiceDirectoryOrTruncate) {
    EXPECT_TRUE(IsValidVoiceName("Kit 12-a_b"));
    EXPECT_FALSE(IsValidVoiceName(""));
    EXPECT_FALSE(IsValidVoiceName("../kit"));
    EXPECT_FALSE(IsValidVoiceName("0:/kit"));
    EXPECT_FALSE(IsValidVoiceName("bad.name"));
    EXPECT_FALSE(IsValidVoiceName(" trailing "));
    EXPECT_FALSE(IsValidVoiceName("123456789012345678901234"));
    char unterminated[VOICE_NAME_BYTES];
    std::memset(unterminated, 'x', sizeof(unterminated));
    EXPECT_FALSE(IsValidVoiceName(unterminated));
}

TEST(VoiceEditorProtocol, PadSoundOperationsAndEffectiveReplyRoundTrip) {
    for (uint8_t op = PAD_SOUND_GET; op <= PAD_SOUND_SUSTAIN; ++op) {
        VoicePadSoundOpMessage in{0x12345678,
                                  127,
                                  0xCAFEF00Du,
                                  0xABCDEF34u,
                                  15,
                                  op,
                                  65530,
                                  static_cast<uint16_t>(op <= PAD_SOUND_INHERIT ? 0 : 999)};
        ASSERT_TRUE(IsValidPadSoundOp(in));
        std::array<uint8_t, 128> wire{};
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      wire.data(), wire.size(), MSG_VOICE_PAD_SOUND_OP, &in, sizeof(in)),
                  0);
        VoicePadSoundOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_PAD_SOUND_OP, &out, sizeof(out)));
        EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    }
    VoicePadSoundSyncMessage in{100,
                                99,
                                127,
                                0xCAFEF00Du,
                                0xABCDEF34u,
                                15,
                                1,
                                0,
                                VOICE_ERROR_BUSY,
                                1,
                                65530,
                                4321,
                                25,
                                750,
                                350};
    std::array<uint8_t, 128> wire{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  wire.data(), wire.size(), MSG_VOICE_PAD_SOUND_SYNC, &in, sizeof(in)),
              0);
    VoicePadSoundSyncMessage out;
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_PAD_SOUND_SYNC, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
}
TEST(VoiceEditorProtocol, PadAllocationOperationsValidateRangesAndSyncRoundTrips) {
    EXPECT_EQ(PROTOCOL_VERSION, 26u);
    const auto op = [](uint8_t kind, uint16_t value) {
        return VoicePadSoundOpMessage{7, 3, 99, 5, 15, kind, 12, value};
    };
    for (uint16_t v = 0; v <= 8; ++v) {
        EXPECT_TRUE(IsValidPadSoundOp(op(PAD_SOUND_LIMIT, v))) << v;
        EXPECT_TRUE(IsValidPadSoundOp(op(PAD_SOUND_STEAL, v))) << v;
    }
    EXPECT_FALSE(IsValidPadSoundOp(op(PAD_SOUND_LIMIT, 9)));
    EXPECT_FALSE(IsValidPadSoundOp(op(PAD_SOUND_STEAL, 9)));
    EXPECT_FALSE(IsValidPadSoundOp(op(PAD_SOUND_LIMIT, 0xFFFF)));
    EXPECT_TRUE(IsValidPadSoundOp(op(PAD_SOUND_PROTECT, 0)));
    EXPECT_TRUE(IsValidPadSoundOp(op(PAD_SOUND_PROTECT, 1)));
    EXPECT_FALSE(IsValidPadSoundOp(op(PAD_SOUND_PROTECT, 2)));
    EXPECT_FALSE(IsValidPadSoundOp(op(PAD_SOUND_PROTECT + 1, 0)));
    auto no_sample = op(PAD_SOUND_LIMIT, 1);
    no_sample.sample_id = 0;
    EXPECT_FALSE(IsValidPadSoundOp(no_sample));
    VoicePadSoundSyncMessage in{
        100, 99, 127, 0xCAFEF00Du, 0xABCDEF34u, 15, 1, 0, 0, 0, 65530, 4321, 25, 750, 350, 8, 7, 1};
    EXPECT_EQ(sizeof(in), 35u);
    std::array<uint8_t, 128> wire{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  wire.data(), wire.size(), MSG_VOICE_PAD_SOUND_SYNC, &in, sizeof(in)),
              0);
    VoicePadSoundSyncMessage out;
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_PAD_SOUND_SYNC, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    EXPECT_EQ(out.pad_limit, 8);
    EXPECT_EQ(out.steal_group, 7);
    EXPECT_EQ(out.protect, 1);
}
TEST(VoiceEditorProtocol, PadSoundRejectsMalformedIdentityAndRanges) {
    const VoicePadSoundOpMessage valid{1, 0, 1, 1, 0, PAD_SOUND_CUTOFF, 1, 20000};
    auto bad = valid;
    bad.request_id = 0;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.voice_id = 0;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.revision = 0;  // every mutation names the expected Voice revision
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad.op = PAD_SOUND_GET;  // a read does not
    EXPECT_TRUE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.pad = 16;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.reserved = 1;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.sample_id = 0;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.value = 19;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.value = 20001;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad = valid;
    bad.op = PAD_SOUND_SUSTAIN;
    bad.value = 1001;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad.op = PAD_SOUND_ATTACK;
    bad.value = 10001;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad.op = PAD_SOUND_INHERIT;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
    bad.op = 255;
    EXPECT_FALSE(IsValidPadSoundOp(bad));
}

TEST(VoiceEditorProtocol, TrackSettingsAndRequestIdentityRoundTrip) {
    TrackStateRequest request{0x12345678, 15}, decoded_request{};
    std::array<uint8_t, 128> wire{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  wire.data(), wire.size(), MSG_TRACK_STATE_REQ, &request, sizeof(request)),
              0);
    ASSERT_TRUE(ProtocolHandler::ParseMessage(
        wire.data(), MSG_TRACK_STATE_REQ, &decoded_request, sizeof(decoded_request)));
    EXPECT_EQ(std::memcmp(&request, &decoded_request, sizeof(request)), 0);
    TrackStateMessage state{}, decoded{};
    state.request_id = request.request_id;
    state.track = 15;
    state.valid = state.loaded = 1;
    state.mode = 1;
    state.midi_in = TRACK_MIDI_IN_OMNI;
    state.poly_limit = 8;
    state.priority = 99;
    state.program_change = 1;
    state.sample_id = 65530;
    std::strcpy(state.name, "Keyboard");
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  wire.data(), wire.size(), MSG_TRACK_STATE, &state, sizeof(state)),
              0);
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(wire.data(), MSG_TRACK_STATE, &decoded, sizeof(decoded)));
    EXPECT_EQ(std::memcmp(&state, &decoded, sizeof(state)), 0);
}
TEST(VoiceEditorProtocol, TrackEditsRejectWideValuesBeforeNarrowing) {
    for (uint16_t value: {0, 1, 16, 255})
        EXPECT_TRUE(IsValidTrackOp({TRACK_OP_SET_MIDI_IN, 15, value}));
    for (uint16_t value: {17, 254, 256, 257, 65535})
        EXPECT_FALSE(IsValidTrackOp({TRACK_OP_SET_MIDI_IN, 15, value}));
    EXPECT_FALSE(IsValidTrackOp({TRACK_OP_SET_MIDI_IN, 16, 1}));
    EXPECT_FALSE(IsValidTrackOp({TRACK_OP_SET_PROGRAM_CHANGE, 0, 2}));
    EXPECT_FALSE(IsValidTrackOp({TRACK_OP_SET_PRIORITY, 0, 256}));
    EXPECT_FALSE(IsValidTrackOp({0, 0, 0}));
}
