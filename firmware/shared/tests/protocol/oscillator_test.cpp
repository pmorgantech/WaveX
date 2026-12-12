
#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
#include <limits>
#include <string>
using namespace WaveX::Protocol;
TEST(OscillatorProtocol, SettingsAndReadbackRoundTrip) {
    std::array<uint8_t, 128> wire{};
    for (uint8_t op = VOICE_OSC_GET; op <= VOICE_OSC_SET_PLAYBACK; ++op) {
        VoiceOscOpMessage in;
        in.request_id = 123;
        in.revision = 456;
        in.voice = 127;
        in.voice_id = 4000000000u;
        in.op = op;
        in.value = {1.75f, -48, 100, 0, 1};
        ASSERT_TRUE(IsValidVoiceOscOp(in));
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      wire.data(), wire.size(), MSG_VOICE_OSC_OP, &in, sizeof(in)),
                  0);
        VoiceOscOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_OSC_OP, &out, sizeof(out)));
        EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    }
    VoiceOscSyncMessage in;
    in.request_id = 123;
    in.completed_request_id = 122;
    in.revision = 789;
    in.voice = 127;
    in.voice_id = 4000000000u;
    in.valid = 1;
    in.zones = 32;
    in.playback = 2;
    in.value = {0.25f, 48, -100, 1, 1};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  wire.data(), wire.size(), MSG_VOICE_OSC_SYNC, &in, sizeof(in)),
              0);
    VoiceOscSyncMessage out;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(wire.data(), MSG_VOICE_OSC_SYNC, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
}
TEST(OscillatorProtocol, RejectsInvalidIdentityRangesAndNonFiniteValues) {
    VoiceOscOpMessage m;
    m.request_id = 1;
    m.voice_id = 1;
    m.revision = 2;
    m.op = VOICE_OSC_SET;
    ASSERT_TRUE(IsValidVoiceOscOp(m));
    auto bad = m;
    bad.request_id = 0;
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.revision = 0;
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.voice_id = 0;
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.value.level = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.value.level = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.value.level = 64.01f;
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.value.keytrack = 2;
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.op = VOICE_OSC_SET_PLAYBACK + 1;
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
    bad = m;
    bad.playback = 1;  // only VOICE_OSC_SET_PLAYBACK carries a playback choice
    EXPECT_FALSE(IsValidVoiceOscOp(bad));
}

TEST(OscillatorProtocol, PreservesCompleteStoredSettingsRange) {
    VoiceOscOpMessage m;
    m.request_id = 1;
    m.voice_id = 1;
    m.revision = 1;
    m.op = VOICE_OSC_SET;
    m.value.level = 64;
    m.value.coarse = -128;
    m.value.fine = 127;
    EXPECT_TRUE(IsValidVoiceOscOp(m));
}

TEST(OscillatorProtocol, MonoDefaultsOffAndRejectsNonBooleanValues) {
    VoiceOscOpMessage m;
    EXPECT_EQ(m.value.mono, 0);
    m.request_id = m.revision = 1;
    m.voice_id = 1;
    m.op = VOICE_OSC_SET;
    m.value.mono = 1;
    EXPECT_TRUE(IsValidVoiceOscOp(m));
    m.value.mono = 2;
    EXPECT_FALSE(IsValidVoiceOscOp(m));
}

TEST(OscillatorProtocol, Dss1ResolutionsShareThePlaybackByte) {
    namespace P = WaveX::Audio::Playback;
    namespace D = WaveX::Audio::Dss1Playback;
    EXPECT_EQ(P::Last, 8);
    const uint8_t bits[] = {12, 10, 8, 7, 6};
    for (uint8_t i = 0; i < D::ResolutionCount; ++i) {
        const uint8_t mode = P::Dss1 + i;
        EXPECT_TRUE(P::IsDss1(mode));
        EXPECT_TRUE(P::Clocked(mode));
        EXPECT_EQ(P::Dss1Bits(mode), bits[i]);
        EXPECT_EQ(P::Next(mode), P::Interpolated);  // the family cycle leaves DSS-1
        EXPECT_EQ(P::NextResolution(mode), i + 1 < D::ResolutionCount ? mode + 1 : P::Dss1);
        EXPECT_EQ(std::string(P::Name(mode)), "DSS-1 " + std::to_string(bits[i]) + "-bit");
    }
    EXPECT_EQ(P::Next(P::Eii), P::Dss1);
    EXPECT_EQ(P::NextResolution(P::Held), P::Dss1);
    EXPECT_FALSE(P::IsDss1(P::Eii));
    EXPECT_FALSE(P::IsDss1(P::Last + 1));
    EXPECT_EQ(P::Dss1Bits(P::Eii), 16);
    // Truncation floors two's complement: low (16 - bits) bits cleared.
    EXPECT_EQ(D::Mask(16), -1);
    EXPECT_EQ(int16_t(1500 & D::Mask(12)), 1488);
    EXPECT_EQ(int16_t(1500 & D::Mask(6)), 1024);
    EXPECT_EQ(int16_t(-1500 & D::Mask(6)), -2048);
    EXPECT_EQ(int16_t(32767 & D::Mask(6)), 31744);
}

TEST(OscillatorProtocol, PlaybackModeIsIndependentAndRejectsUnknownModes) {
    VoiceOscOpMessage m;
    m.request_id = m.revision = 1;
    m.voice_id = 1;
    m.op = VOICE_OSC_SET_PLAYBACK;
    for (uint8_t mode = 0; mode <= WaveX::Audio::Playback::Last; ++mode) {
        m.playback = mode;
        ASSERT_TRUE(IsValidVoiceOscOp(m));
        std::array<uint8_t, 128> wire{};
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      wire.data(), wire.size(), MSG_VOICE_OSC_OP, &m, sizeof(m)),
                  0);
        VoiceOscOpMessage decoded;
        ASSERT_TRUE(ProtocolHandler::ParseMessage(
            wire.data(), MSG_VOICE_OSC_OP, &decoded, sizeof(decoded)));
        EXPECT_EQ(std::memcmp(&m, &decoded, sizeof(m)), 0);
    }
    m.playback = WaveX::Audio::Playback::Last + 1;
    EXPECT_FALSE(IsValidVoiceOscOp(m));
    m.playback = 1;
    m.revision = 0;
    EXPECT_FALSE(IsValidVoiceOscOp(m));
}
