#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
using namespace WaveX::Protocol;
TEST(SampleProcessProtocol, RoundTripEveryOperationAndStatus) {
    std::array<uint8_t, 512> packet{};
    for (uint8_t op = 0; op <= SAMPLE_PROCESS_LAST; ++op) {
        SampleProcessOpMessage in;
        in.request_id = 123;
        in.revision = 456;
        in.sample_id = 789;
        in.voice = 127;
        in.voice_id = 4000000000u;
        in.zone = 31;
        in.op = op;
        ASSERT_TRUE(IsValidSampleProcessOp(in));
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_SAMPLE_PROCESS_OP, &in, sizeof(in)),
                  0u);
        SampleProcessOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_SAMPLE_PROCESS_OP, &out, sizeof(out)));
        EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    }
    SampleProcessStatusMessage in;
    in.request_id = 1;
    in.voice = 127;
    in.voice_id = 4000000000u;
    in.sample_id = 4321;
    in.revision = 23;
    in.undo = 1;
    in.unsaved = 1;
    in.completed_op = SAMPLE_PROCESS_LAST;
    ASSERT_TRUE(IsValidSampleProcessStatus(in));
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_SAMPLE_PROCESS_STATUS, &in, sizeof(in)),
              0u);
    SampleProcessStatusMessage out;
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(packet.data(), MSG_SAMPLE_PROCESS_STATUS, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    in.completed_op = SAMPLE_PROCESS_LAST + 1;
    EXPECT_FALSE(IsValidSampleProcessStatus(in));
}
TEST(SampleProcessProtocol, RejectsUnaddressedMutationAndInvalidBounds) {
    SampleProcessOpMessage r;
    r.request_id = 1;
    r.voice_id = 1;
    EXPECT_TRUE(IsValidSampleProcessOp(r));
    r.op = SAMPLE_PROCESS_NORMALIZE;
    EXPECT_FALSE(IsValidSampleProcessOp(r));
    r.sample_id = 1;
    r.revision = 1;
    EXPECT_TRUE(IsValidSampleProcessOp(r));
    r.zone = 32;
    EXPECT_FALSE(IsValidSampleProcessOp(r));
    r.zone = 0;
    r.voice = WaveX::kVoicePoolCapacity;
    EXPECT_FALSE(IsValidSampleProcessOp(r));
    r.voice = 0;
    r.voice_id = 0;
    EXPECT_FALSE(IsValidSampleProcessOp(r));
    r.voice_id = 1;
    r.op = SAMPLE_PROCESS_LAST + 1;
    EXPECT_FALSE(IsValidSampleProcessOp(r));
    r.op = SAMPLE_PROCESS_EMAX;
    EXPECT_TRUE(IsValidSampleProcessOp(r));
    std::memset(r.name, 'x', sizeof(r.name));
    EXPECT_FALSE(IsValidSampleProcessOp(r));
}
TEST(SampleProcessProtocol, DssResolutionAndEmaxRateVariantsAreCaptures) {
    for (uint8_t op = SAMPLE_PROCESS_DSS1_10; op <= SAMPLE_PROCESS_DSS1_6; ++op) {
        EXPECT_TRUE(IsSampleProcessCapture(op));
        EXPECT_TRUE(IsSampleProcessRender(op));
    }
    for (uint8_t op = SAMPLE_PROCESS_EMAX_10K; op <= SAMPLE_PROCESS_EMAX_42K; ++op) {
        EXPECT_TRUE(IsSampleProcessCapture(op));
        EXPECT_TRUE(IsSampleProcessRender(op));
    }
}
TEST(SampleProcessProtocol, SwapIsAControlNotARenderAndAbIsBounded) {
    EXPECT_FALSE(IsSampleProcessRender(SAMPLE_PROCESS_SWAP));
    EXPECT_FALSE(IsSampleProcessCapture(SAMPLE_PROCESS_SWAP));
    SampleProcessStatusMessage s;
    s.request_id = 1;
    s.ab = SAMPLE_PROCESS_AB_PROCESSED;
    EXPECT_TRUE(IsValidSampleProcessStatus(s));
    s.ab = SAMPLE_PROCESS_AB_PROCESSED + 1;
    EXPECT_FALSE(IsValidSampleProcessStatus(s));
}
