#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
#include <limits>
using namespace WaveX::Protocol;
TEST(VoiceModulatorProtocol, TypedEditsAndSnapshotRoundTrip) {
    for (uint8_t op = VOICE_MOD_GET; op <= VOICE_MOD_SET_SLOT; ++op) {
        VoiceModOpMessage in;
        in.request_id = 123;
        in.revision = 45;
        in.voice = 127;
        in.voice_id = 4000000000u;
        in.index = 2;
        in.op = op;
        in.envelope = {0, 600, .123456f, 2.5f};
        in.slot = {16, 3, -32767, 2, 1};
        ASSERT_TRUE(IsValidVoiceModOp(in));
        std::array<uint8_t, 512> wire{};
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      wire.data(), wire.size(), MSG_VOICE_MOD_OP, &in, sizeof(in)),
                  0);
        VoiceModOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_MOD_OP, &out, sizeof(out)));
        EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    }
    VoiceModSyncMessage in;
    in.request_id = 9;
    in.completed_request_id = 8;
    in.revision = 7;
    in.voice = 127;
    in.voice_id = 4000000000u;
    in.valid = 1;
    in.envelopes[2] = {1.5f, 3, .33f, 600};
    in.slots[7] = {16, 3, 32000, 1, 0};
    std::array<uint8_t, 512> wire{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  wire.data(), wire.size(), MSG_VOICE_MOD_SYNC, &in, sizeof(in)),
              0);
    VoiceModSyncMessage out;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_MOD_SYNC, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
}
TEST(VoiceModulatorProtocol, RejectsInvalidIdentityRangesAndNonFiniteValues) {
    VoiceModOpMessage m;
    m.request_id = 1;
    m.voice_id = 1;
    m.revision = 2;
    m.op = VOICE_MOD_SET_ENV;
    ASSERT_TRUE(IsValidVoiceModOp(m));
    auto bad = m;
    bad.index = 3;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.revision = 0;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.voice_id = 0;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.envelope.attack_s = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.envelope.release_s = 601;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.envelope.sustain = 1.01f;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    m.op = VOICE_MOD_SET_SLOT;
    ASSERT_TRUE(IsValidVoiceModOp(m));
    bad = m;
    bad.index = 8;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.slot.source = VOICE_MOD_SOURCE_COUNT;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.slot.destination = VOICE_MOD_DEST_COUNT;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.slot.depth = -32768;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
    bad = m;
    bad.slot.flags = 2;
    EXPECT_FALSE(IsValidVoiceModOp(bad));
}

TEST(VoiceModulatorProtocol, DestinationsRoundTripAndFutureIdsRemainRejected) {
    static_assert(VOICE_MOD_RESONANCE == 5 && VOICE_MOD_OSC1_PITCH == 6 &&
                  VOICE_MOD_LFO1_RATE == 9 && VOICE_MOD_LFO2_RATE == 10 &&
                  VOICE_MOD_DEST_COUNT == 11);
    for (uint8_t destination = 0; destination <= 13; ++destination) {
        VoiceModOpMessage in;
        in.request_id = 1;
        in.voice_id = 1;
        in.revision = 2;
        in.op = VOICE_MOD_SET_SLOT;
        in.slot = {17, destination, -12345, 1, 0};
        // Ids 7 and 8 (the retired Osc 2 pitch and Osc mix) are rejected.
        const bool supported =
            destination < VOICE_MOD_DEST_COUNT && destination != 7 && destination != 8;
        EXPECT_EQ(IsValidVoiceModOp(in), supported);
        if (!supported)
            continue;
        std::array<uint8_t, 512> wire{};
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      wire.data(), wire.size(), MSG_VOICE_MOD_OP, &in, sizeof(in)),
                  0);
        VoiceModOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_MOD_OP, &out, sizeof(out)));
        EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
        VoiceModSyncMessage sync;
        sync.slots[7] = in.slot;
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      wire.data(), wire.size(), MSG_VOICE_MOD_SYNC, &sync, sizeof(sync)),
                  0);
        VoiceModSyncMessage read;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_MOD_SYNC, &read, sizeof(read)));
        EXPECT_EQ(std::memcmp(&sync, &read, sizeof(sync)), 0);
    }
}
