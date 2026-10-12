
#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
#include <limits>
using namespace WaveX::Protocol;
TEST(VoiceLfoProtocol, BothSettingsAndOperationsRoundTrip) {
    VoiceLfoOpMessage in;
    in.request_id = 33;
    in.revision = 10;
    in.voice = 127;
    in.voice_id = 4000000000u;
    in.index = 1;
    in.op = VOICE_LFO_SET;
    in.value = {4, 7, 0, 1, 19.5f, 600, 0.123456f};
    ASSERT_TRUE(IsValidVoiceLfoOp(in));
    std::array<uint8_t, 512> bytes{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  bytes.data(), bytes.size(), MSG_VOICE_LFO_OP, &in, sizeof(in)),
              0);
    VoiceLfoOpMessage out;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(bytes.data(), MSG_VOICE_LFO_OP, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    VoiceLfoSyncMessage state;
    state.request_id = 34;
    state.completed_request_id = 33;
    state.revision = 11;
    state.voice = 127;
    state.voice_id = 4000000000u;
    state.valid = 1;
    state.values[1] = in.value;
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  bytes.data(), bytes.size(), MSG_VOICE_LFO_SYNC, &state, sizeof(state)),
              0);
    VoiceLfoSyncMessage received;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(
        bytes.data(), MSG_VOICE_LFO_SYNC, &received, sizeof(received)));
    EXPECT_EQ(std::memcmp(&state, &received, sizeof(state)), 0);
}
TEST(VoiceLfoProtocol, RejectsInvalidIdentityAndSettings) {
    VoiceLfoOpMessage m;
    m.request_id = 1;
    m.voice_id = 1;
    m.revision = 1;
    m.op = VOICE_LFO_SET;
    ASSERT_TRUE(IsValidVoiceLfoOp(m));
    auto bad = m;
    bad.index = 2;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.voice_id = 0;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.revision = 0;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.voice = WaveX::kVoicePoolCapacity - 1;  // any Pool slot, assigned or not
    EXPECT_TRUE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.value.wave = 5;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.value.sync_div = WaveX::LfoControl::kDivisionCount;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.value.pitch_follow = 2;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.value.retrigger = 2;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.value.fade_s = 601;
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.value.rate_hz = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
    bad = m;
    bad.value.delay_s = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(IsValidVoiceLfoOp(bad));
}

TEST(VoiceLfoProtocol, ExtendedRatesAndDottedDivisionRoundTrip) {
    for (float rate: {.01f, .1f, 100.f}) {
        VoiceLfoOpMessage in;
        in.request_id = in.revision = 1;
        in.voice_id = 1;
        in.op = VOICE_LFO_SET;
        in.value.rate_hz = rate;
        in.value.sync_div = 8;
        ASSERT_TRUE(IsValidVoiceLfoOp(in));
        std::array<uint8_t, 512> bytes{};
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      bytes.data(), bytes.size(), MSG_VOICE_LFO_OP, &in, sizeof(in)),
                  0u);
        VoiceLfoOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(bytes.data(), MSG_VOICE_LFO_OP, &out, sizeof(out)));
        EXPECT_FLOAT_EQ(out.value.rate_hz, rate);
        EXPECT_EQ(out.value.sync_div, 8);
    }
}
