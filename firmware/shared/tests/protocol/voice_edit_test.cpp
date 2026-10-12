#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
#include <limits>
using namespace WaveX::Protocol;
TEST(VoiceEditProtocol, OperationsAndDirtyReadbackRoundTrip) {
    std::array<uint8_t, 256> packet{};
    for (uint8_t op = 0; op <= VOICE_EDIT_FILTER_SETTINGS; ++op) {
        VoiceEditOpMessage in;
        in.request_id = 93;
        in.revision = 12;
        in.voice = 127;
        in.voice_id = 4000000000u;
        in.op = op;
        in.filter_type = op == VOICE_EDIT_FILTER_SETTINGS ? VOICE_FILTER_NOTCH : 0;
        in.sound = {1234.5f, .42f, 1.25f, .35f};
        ASSERT_TRUE(IsValidVoiceEditOp(in));
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_VOICE_EDIT_OP, &in, sizeof(in)),
                  0);
        VoiceEditOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_VOICE_EDIT_OP, &out, sizeof(out)));
        EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    }
    VoiceEditSyncMessage state;
    state.request_id = 44;
    state.completed_request_id = 43;
    state.revision = 19;
    state.voice = 127;
    state.voice_id = 4000000000u;
    state.valid = 1;
    state.dirty = 1;
    state.filter_type = VOICE_FILTER_BP;
    state.sound = {1200, .3f, 0, 1};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_VOICE_EDIT_SYNC, &state, sizeof(state)),
              0);
    VoiceEditSyncMessage out;
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(packet.data(), MSG_VOICE_EDIT_SYNC, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&state, &out, sizeof(out)), 0);
}
TEST(VoiceEditProtocol, RejectsInvalidIdentityAndNonfiniteValues) {
    VoiceEditOpMessage m;
    m.request_id = 1;
    m.voice_id = 1;
    m.revision = 1;
    m.op = VOICE_EDIT_FILTER;
    ASSERT_TRUE(IsValidVoiceEditOp(m));
    auto bad = m;
    bad.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.voice_id = 0;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.op = VOICE_EDIT_FILTER_SETTINGS + 1;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.revision = 0;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.request_id = 0;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.filter_topology = VOICE_FILTER_TOPOLOGY_LADDER;  // only op 5 may carry one
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.op = VOICE_EDIT_AMP;
    bad.sound.gain = 65;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.op = VOICE_EDIT_AMP;
    bad.sound.pan = -1;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.sound.cutoff_hz = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad = m;
    bad.sound.resonance = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    m.op = VOICE_EDIT_GET;
    m.revision = 0;
    EXPECT_TRUE(IsValidVoiceEditOp(m));
}

TEST(VoiceEditProtocol, FilterModesUseReservedBytesWithoutChangingMessageSizes) {
    for (uint8_t mode = VOICE_FILTER_LP; mode <= VOICE_FILTER_NOTCH; ++mode) {
        VoiceEditOpMessage in;
        in.request_id = 47;
        in.revision = 23;
        in.voice = 5;
        in.voice_id = 100 + 5;
        in.op = VOICE_EDIT_FILTER_SETTINGS;
        in.filter_type = mode;
        in.sound.cutoff_hz = 1250;
        in.sound.resonance = .65f;
        ASSERT_TRUE(IsValidVoiceEditOp(in));
        uint8_t bytes[sizeof(in)];
        std::memcpy(bytes, &in, sizeof(in));
        EXPECT_EQ(bytes[14], mode);
        EXPECT_EQ(bytes[15], 0);
        VoiceEditOpMessage out;
        std::memcpy(&out, bytes, sizeof(out));
        EXPECT_EQ(out.filter_type, mode);
        EXPECT_FLOAT_EQ(out.sound.cutoff_hz, 1250);
        VoiceEditSyncMessage state;
        state.filter_type = mode;
        uint8_t snapshot[sizeof(state)];
        std::memcpy(snapshot, &state, sizeof(state));
        EXPECT_EQ(snapshot[21], mode);
        EXPECT_EQ(snapshot[22], 0);
        EXPECT_EQ(snapshot[23], 0);
        in.filter_type = 4;
        EXPECT_FALSE(IsValidVoiceEditOp(in));
        in.filter_type = 1;
        in.op = VOICE_EDIT_FILTER;
        EXPECT_FALSE(IsValidVoiceEditOp(in));
    }
}

TEST(VoiceEditProtocol, FilterTopologyUsesTheRemainingReservedBytes) {
    std::array<uint8_t, 256> packet{};
    for (uint8_t topology = 0; topology < VOICE_FILTER_TOPOLOGY_COUNT; ++topology) {
        VoiceEditOpMessage in;
        in.request_id = 48;
        in.revision = 24;
        in.voice = 6;
        in.voice_id = 100 + 6;
        in.op = VOICE_EDIT_FILTER_SETTINGS;
        in.filter_type = VOICE_FILTER_BP;
        in.filter_topology = topology;
        in.sound.cutoff_hz = 900;
        in.sound.resonance = .2f;
        ASSERT_TRUE(IsValidVoiceEditOp(in));
        uint8_t bytes[sizeof(in)];
        std::memcpy(bytes, &in, sizeof(in));
        EXPECT_EQ(bytes[14], VOICE_FILTER_BP);
        EXPECT_EQ(bytes[15], topology);
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_VOICE_EDIT_OP, &in, sizeof(in)),
                  0);
        VoiceEditOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_VOICE_EDIT_OP, &out, sizeof(out)));
        EXPECT_EQ(out.filter_topology, topology);
        EXPECT_EQ(out.filter_type, VOICE_FILTER_BP);

        VoiceEditSyncMessage state;
        state.filter_type = VOICE_FILTER_HP;
        state.filter_topology = topology;
        uint8_t snapshot[sizeof(state)];
        std::memcpy(snapshot, &state, sizeof(state));
        EXPECT_EQ(snapshot[21], VOICE_FILTER_HP);
        EXPECT_EQ(snapshot[22], topology);
        EXPECT_EQ(snapshot[23], 0);
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_VOICE_EDIT_SYNC, &state, sizeof(state)),
                  0);
        VoiceEditSyncMessage back;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_VOICE_EDIT_SYNC, &back, sizeof(back)));
        EXPECT_EQ(std::memcmp(&state, &back, sizeof(back)), 0);
    }
    VoiceEditOpMessage bad;
    bad.request_id = 1;
    bad.voice_id = 1;
    bad.revision = 1;
    bad.op = VOICE_EDIT_FILTER_SETTINGS;
    bad.filter_topology = VOICE_FILTER_TOPOLOGY_COUNT;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad.filter_topology = VOICE_FILTER_TOPOLOGY_LADDER;
    EXPECT_TRUE(IsValidVoiceEditOp(bad));
    bad.op = VOICE_EDIT_AMP;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
}

TEST(VoiceEditProtocol, SlopeAndDriveTravelWithTheSettingsOpOnly) {
    std::array<uint8_t, 256> packet{};
    for (uint8_t slope = VOICE_FILTER_SLOPE_12; slope <= VOICE_FILTER_SLOPE_24; ++slope) {
        VoiceEditOpMessage in;
        in.request_id = 49;
        in.revision = 25;
        in.voice = 7;
        in.voice_id = 100 + 7;
        in.op = VOICE_EDIT_FILTER_SETTINGS;
        in.filter_type = VOICE_FILTER_LP;
        in.filter_topology = VOICE_FILTER_TOPOLOGY_LADDER;
        in.filter_slope = slope;
        in.filter_drive = .35f;
        in.sound = {800, .1f, 1, .5f};
        ASSERT_TRUE(IsValidVoiceEditOp(in));
        uint8_t bytes[sizeof(in)];
        std::memcpy(bytes, &in, sizeof(in));
        EXPECT_EQ(bytes[32], slope);  // right after the 16-byte sound block
        EXPECT_EQ(bytes[33], 0);
        EXPECT_EQ(bytes[34], 0);
        EXPECT_EQ(bytes[35], 0);
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_VOICE_EDIT_OP, &in, sizeof(in)),
                  0);
        VoiceEditOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_VOICE_EDIT_OP, &out, sizeof(out)));
        EXPECT_EQ(out.filter_slope, slope);
        EXPECT_FLOAT_EQ(out.filter_drive, .35f);

        VoiceEditSyncMessage state;
        state.filter_slope = slope;
        state.filter_drive = .6f;
        uint8_t snapshot[sizeof(state)];
        std::memcpy(snapshot, &state, sizeof(state));
        EXPECT_EQ(snapshot[40], slope);
        EXPECT_EQ(snapshot[41], 0);
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_VOICE_EDIT_SYNC, &state, sizeof(state)),
                  0);
        VoiceEditSyncMessage back;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_VOICE_EDIT_SYNC, &back, sizeof(back)));
        EXPECT_EQ(std::memcmp(&state, &back, sizeof(back)), 0);
    }
    static_assert(sizeof(VoiceEditOpMessage) == 40, "slope/drive grew the edit request");
    static_assert(sizeof(VoiceEditSyncMessage) == 48, "slope/drive grew the sync");
    VoiceEditOpMessage bad;
    bad.request_id = 1;
    bad.voice_id = 1;
    bad.revision = 1;
    bad.op = VOICE_EDIT_FILTER_SETTINGS;
    bad.filter_slope = VOICE_FILTER_SLOPE_24 + 1;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad.filter_slope = VOICE_FILTER_SLOPE_24;
    bad.filter_drive = 1.5f;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad.filter_drive = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad.filter_drive = 1.0f;
    EXPECT_TRUE(IsValidVoiceEditOp(bad));
    bad.reserved[1] = 1;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad.reserved[1] = 0;
    bad.reserved[2] = 1;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad.reserved[2] = 0;
    EXPECT_TRUE(IsValidVoiceEditOp(bad));
    bad.op = VOICE_EDIT_FILTER;  // legacy op: both must be zero
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad.filter_slope = 0;
    EXPECT_FALSE(IsValidVoiceEditOp(bad));
    bad.filter_drive = 0;
    EXPECT_TRUE(IsValidVoiceEditOp(bad));
}

// Protocol 24: every Voice edit message names a Voice Pool slot plus the Voice id.
TEST(VoiceEditProtocol, VoiceAddressRoundTripsOnEveryEditMessage) {
    std::array<uint8_t, 256> packet{};
    const auto send = [&](MessageType type, const void* in, void* out, size_t size) {
        ASSERT_GT(ProtocolHandler::CreatePacket(packet.data(), packet.size(), type, in, size), 0);
        ASSERT_TRUE(ProtocolHandler::ParseMessage(packet.data(), type, out, size));
        EXPECT_EQ(std::memcmp(in, out, size), 0);
    };
    VoiceEditOpMessage edit, edit_out;
    edit.request_id = edit.revision = 1;
    edit.voice = 127;
    edit.voice_id = 0xDEADBEEFu;
    ASSERT_TRUE(IsValidVoiceEditOp(edit));
    send(MSG_VOICE_EDIT_OP, &edit, &edit_out, sizeof(edit));
    EXPECT_EQ(edit_out.voice, 127);
    EXPECT_EQ(edit_out.voice_id, 0xDEADBEEFu);
    VoiceEditSyncMessage edit_sync, edit_sync_out;
    edit_sync.voice = 3;
    edit_sync.voice_id = 33;
    send(MSG_VOICE_EDIT_SYNC, &edit_sync, &edit_sync_out, sizeof(edit_sync));
    EXPECT_EQ(edit_sync_out.voice, 3);
    EXPECT_EQ(edit_sync_out.voice_id, 33u);
    VoiceOscOpMessage osc, osc_out;
    osc.request_id = osc.revision = 1;
    osc.voice = 2;
    osc.voice_id = 22;
    ASSERT_TRUE(IsValidVoiceOscOp(osc));
    send(MSG_VOICE_OSC_OP, &osc, &osc_out, sizeof(osc));
    EXPECT_EQ(osc_out.voice, 2);
    EXPECT_EQ(osc_out.voice_id, 22u);
    osc.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidVoiceOscOp(osc));
    osc.voice = 2;
    osc.voice_id = 0;
    EXPECT_FALSE(IsValidVoiceOscOp(osc));
    VoiceOscSyncMessage osc_sync, osc_sync_out;
    osc_sync.voice = 5;
    osc_sync.voice_id = 55;
    send(MSG_VOICE_OSC_SYNC, &osc_sync, &osc_sync_out, sizeof(osc_sync));
    EXPECT_EQ(osc_sync_out.voice, 5);
    EXPECT_EQ(osc_sync_out.voice_id, 55u);
    VoiceLfoOpMessage lfo, lfo_out;
    lfo.request_id = lfo.revision = 1;
    lfo.voice = 4;
    lfo.voice_id = 44;
    ASSERT_TRUE(IsValidVoiceLfoOp(lfo));
    send(MSG_VOICE_LFO_OP, &lfo, &lfo_out, sizeof(lfo));
    EXPECT_EQ(lfo_out.voice, 4);
    EXPECT_EQ(lfo_out.voice_id, 44u);
    VoiceLfoSyncMessage lfo_sync, lfo_sync_out;
    lfo_sync.voice = 6;
    lfo_sync.voice_id = 66;
    send(MSG_VOICE_LFO_SYNC, &lfo_sync, &lfo_sync_out, sizeof(lfo_sync));
    EXPECT_EQ(lfo_sync_out.voice, 6);
    EXPECT_EQ(lfo_sync_out.voice_id, 66u);
    VoiceModOpMessage mod, mod_out;
    mod.request_id = mod.revision = 1;
    mod.voice = 1;
    mod.voice_id = 11;
    ASSERT_TRUE(IsValidVoiceModOp(mod));
    send(MSG_VOICE_MOD_OP, &mod, &mod_out, sizeof(mod));
    EXPECT_EQ(mod_out.voice, 1);
    EXPECT_EQ(mod_out.voice_id, 11u);
    VoiceModSyncMessage mod_sync, mod_sync_out;
    mod_sync.voice = 7;
    mod_sync.voice_id = 77;
    send(MSG_VOICE_MOD_SYNC, &mod_sync, &mod_sync_out, sizeof(mod_sync));
    EXPECT_EQ(mod_sync_out.voice, 7);
    EXPECT_EQ(mod_sync_out.voice_id, 77u);
    AllocationSyncMessage alloc_sync;
    alloc_sync.request_id = 1;
    alloc_sync.voice = 2;
    alloc_sync.voice_id = 22;
    EXPECT_TRUE(IsValidAllocationSync(alloc_sync));
    alloc_sync.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidAllocationSync(alloc_sync));
}

TEST(VoiceEditProtocol, VoiceAddressRule) {
    EXPECT_TRUE(IsValidVoiceAddress(0, 1));
    EXPECT_TRUE(IsValidVoiceAddress(WaveX::kVoicePoolCapacity - 1, 0xFFFFFFFFu));
    EXPECT_FALSE(IsValidVoiceAddress(WaveX::kVoicePoolCapacity, 1));
    EXPECT_FALSE(IsValidVoiceAddress(255, 1));
    EXPECT_FALSE(IsValidVoiceAddress(0, 0));
}
