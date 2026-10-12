#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
using namespace WaveX::Protocol;
namespace A = WaveX::Allocation;
TEST(AllocationProtocol, AllOperationsAndScopesRoundTrip) {
    std::array<uint8_t, 64> packet{};
    for (uint8_t scope = 0; scope < 2; ++scope)
        for (uint8_t op = 0; op <= ALLOC_REVERT; ++op) {
            AllocationOpMessage in;
            in.request_id = 42;
            in.revision = 123;
            // Sound scope names a Voice; the Track override names a Track.
            in.track = scope == ALLOC_SOUND ? 0 : 15;
            in.voice = scope == ALLOC_SOUND ? 127 : 0;
            in.voice_id = scope == ALLOC_SOUND ? 4000000000u : 0;
            in.scope = scope;
            in.op = op;
            in.inherit = scope;
            in.policy = {A::PlayMode::Mono, 8, A::StealFrom::OwnFirst};
            ASSERT_TRUE(IsValidAllocationOp(in));
            ASSERT_GT(ProtocolHandler::CreatePacket(
                          packet.data(), packet.size(), MSG_ALLOC_OP, &in, sizeof(in)),
                      0);
            AllocationOpMessage out;
            ASSERT_TRUE(
                ProtocolHandler::ParseMessage(packet.data(), MSG_ALLOC_OP, &out, sizeof(out)));
            EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
        }
    AllocationSyncMessage in;
    in.request_id = 4;
    in.completed_request_id = 3;
    in.revision = 18;
    in.track = 15;  // Track scope: Track address, no Voice
    in.valid = 1;
    in.loaded = 1;
    in.scope = ALLOC_TRACK;
    in.dirty = 1;
    in.sound = {A::PlayMode::Mono, 2, A::StealFrom::OwnOnly};
    ASSERT_TRUE(IsValidAllocationSync(in));
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_ALLOC_SYNC, &in, sizeof(in)),
              0);
    AllocationSyncMessage out;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(packet.data(), MSG_ALLOC_SYNC, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
}
TEST(AllocationProtocol, RejectsMalformedEditsBeforeMutation) {
    AllocationOpMessage good;
    good.request_id = 1;
    good.voice_id = 1;
    good.revision = 2;
    good.op = ALLOC_SET;
    ASSERT_TRUE(IsValidAllocationOp(good));
    auto bad = good;
    bad.policy.mode = static_cast<A::PlayMode>(2);
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.policy.limit = 9;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.policy.steal = static_cast<A::StealFrom>(3);
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.track = 16;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.revision = 0;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.inherit = 1;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad.voice = WaveX::kVoicePoolCapacity - 1;  // a Sound edit may address any Pool slot
    EXPECT_TRUE(IsValidAllocationOp(bad));
    bad = good;
    bad.voice_id = 0;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.track = 3;  // the Sound scope names no Track
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.scope = ALLOC_TRACK;  // the Track override names a Track, not a Voice
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad.voice = 0;
    bad.voice_id = 0;
    EXPECT_TRUE(IsValidAllocationOp(bad));
    bad.track = 15;
    EXPECT_TRUE(IsValidAllocationOp(bad));
    bad.track = 16;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.scope = 2;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.op = 4;
    EXPECT_FALSE(IsValidAllocationOp(bad));
    bad = good;
    bad.request_id = 0;
    EXPECT_FALSE(IsValidAllocationOp(bad));
}
TEST(AllocationProtocol, AddressRuleSeparatesSoundVoicesFromTrackOverrides) {
    EXPECT_TRUE(IsValidAllocationAddress(ALLOC_SOUND, 0, 0, 1));
    EXPECT_TRUE(IsValidAllocationAddress(ALLOC_SOUND, 0, WaveX::kVoicePoolCapacity - 1, 9));
    EXPECT_FALSE(IsValidAllocationAddress(ALLOC_SOUND, 0, WaveX::kVoicePoolCapacity, 9));
    EXPECT_FALSE(IsValidAllocationAddress(ALLOC_SOUND, 0, 3, 0));
    EXPECT_FALSE(IsValidAllocationAddress(ALLOC_SOUND, 1, 3, 9));
    EXPECT_TRUE(IsValidAllocationAddress(ALLOC_TRACK, 15, 0, 0));
    EXPECT_FALSE(IsValidAllocationAddress(ALLOC_TRACK, 16, 0, 0));
    EXPECT_FALSE(IsValidAllocationAddress(ALLOC_TRACK, 2, 1, 0));
    EXPECT_FALSE(IsValidAllocationAddress(ALLOC_TRACK, 2, 0, 5));
    AllocationSyncMessage sync;
    sync.request_id = 1;
    sync.scope = ALLOC_SOUND;
    sync.voice = 5;
    sync.voice_id = 77;
    EXPECT_TRUE(IsValidAllocationSync(sync));
    sync.voice_id = 0;
    EXPECT_FALSE(IsValidAllocationSync(sync));
}
