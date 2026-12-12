#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>

using namespace WaveX::Protocol;
TEST(SampleFileProtocol, OperationsAndRetainedCompletionRoundTrip) {
    std::array<uint8_t, 512> packet{};
    for (uint8_t op = SAMPLE_FILE_GET; op <= SAMPLE_FILE_RENDER_LOOP; ++op) {
        SampleFileOpMessage in;
        in.request_id = 0x12345678;
        in.sample_id = 4567;
        in.op = op;
        std::strcpy(in.name, "Kick copy");
        ASSERT_TRUE(IsValidSampleFileOp(in));
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_SAMPLE_FILE_OP, &in, sizeof(in)),
                  0u);
        SampleFileOpMessage out;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_SAMPLE_FILE_OP, &out, sizeof(out)));
        EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
    }
    SampleFileStatusMessage in;
    in.request_id = 91;
    in.active_request_id = 82;
    in.completed_request_id = 73;
    in.sample_id = 6543;
    in.busy = 1;
    in.completed_op = SAMPLE_FILE_RENDER_LOOP;
    in.error = SAMPLE_FILE_NO_SPACE;
    in.progress = 64;
    std::strcpy(in.path, "0:/samples/Kick copy.wav");
    ASSERT_TRUE(IsValidSampleFileStatus(in));
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_SAMPLE_FILE_STATUS, &in, sizeof(in)),
              0u);
    SampleFileStatusMessage out;
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(packet.data(), MSG_SAMPLE_FILE_STATUS, &out, sizeof(out)));
    EXPECT_EQ(std::memcmp(&in, &out, sizeof(in)), 0);
}
TEST(SampleFileProtocol, RejectsMalformedRequestsAndStatus) {
    SampleFileOpMessage r;
    EXPECT_FALSE(IsValidSampleFileOp(r));
    r.request_id = 1;
    EXPECT_TRUE(IsValidSampleFileOp(r));
    r.op = SAMPLE_FILE_SAVE;
    EXPECT_FALSE(IsValidSampleFileOp(r));
    r.sample_id = 1234;
    EXPECT_TRUE(IsValidSampleFileOp(r));
    r.reserved = 1;
    EXPECT_FALSE(IsValidSampleFileOp(r));  // SAVE cannot print fades
    r.op = SAMPLE_FILE_COPY;
    EXPECT_TRUE(IsValidSampleFileOp(r));
    r.reserved = 8;
    EXPECT_FALSE(IsValidSampleFileOp(r));
    r.reserved = SAMPLE_FILE_FLAG_PRINT_FADES;
    std::array<uint8_t, 512> packet{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_SAMPLE_FILE_OP, &r, sizeof(r)),
              0u);
    SampleFileOpMessage faded;
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(packet.data(), MSG_SAMPLE_FILE_OP, &faded, sizeof(faded)));
    EXPECT_EQ(faded.reserved, SAMPLE_FILE_FLAG_PRINT_FADES);
    r.reserved = SAMPLE_FILE_FLAG_PRINT_FADES | SAMPLE_FILE_FLAG_REVERSE;
    EXPECT_TRUE(IsValidSampleFileOp(r));
    r.op = SAMPLE_FILE_RENDER_LOOP;
    EXPECT_FALSE(IsValidSampleFileOp(r));  // standalone loop render has no print flags
    r.reserved = 0;
    EXPECT_TRUE(IsValidSampleFileOp(r));
    r.op = SAMPLE_FILE_RENDER_LOOP + 1;
    EXPECT_FALSE(IsValidSampleFileOp(r));
    r.reserved = SAMPLE_FILE_FLAG_REVERSE;
    r.op = SAMPLE_FILE_GET;
    EXPECT_FALSE(IsValidSampleFileOp(r));
    r.reserved = 0;
    std::memset(r.name, 'a', sizeof(r.name));
    EXPECT_FALSE(IsValidSampleFileOp(r));
    SampleFileStatusMessage s;
    s.request_id = 1;
    s.busy = 1;
    EXPECT_FALSE(IsValidSampleFileStatus(s));
    s.active_request_id = 2;
    EXPECT_TRUE(IsValidSampleFileStatus(s));
    s.progress = 101;
    EXPECT_FALSE(IsValidSampleFileStatus(s));
}

TEST(SampleFileProtocol, RenderFlagsRoundTripAndRejectNonRenderOperations) {
    SampleFileOpMessage request(19, 2048, SAMPLE_FILE_COPY, "Faded copy");
    request.reserved = SAMPLE_FILE_FLAG_PRINT_FADES;
    std::array<uint8_t, 512> packet{};
    ASSERT_TRUE(IsValidSampleFileOp(request));
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_SAMPLE_FILE_OP, &request, sizeof(request)),
              0u);
    SampleFileOpMessage decoded;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(
        packet.data(), MSG_SAMPLE_FILE_OP, &decoded, sizeof(decoded)));
    EXPECT_EQ(decoded.reserved, SAMPLE_FILE_FLAG_PRINT_FADES);
    for (uint8_t op:
         {SAMPLE_FILE_GET, SAMPLE_FILE_SAVE, SAMPLE_FILE_CANCEL, SAMPLE_FILE_RENDER_LOOP}) {
        request.op = op;
        EXPECT_FALSE(IsValidSampleFileOp(request));
    }
    for (uint8_t op = SAMPLE_FILE_COPY; op < SAMPLE_FILE_CANCEL; ++op) {
        request.op = op;
        request.reserved = SAMPLE_FILE_FLAG_PRINT_FADES | SAMPLE_FILE_FLAG_REVERSE;
        EXPECT_TRUE(IsValidSampleFileOp(request));
        request.reserved = 1u << 2;  // the retired EII preparation bit
        EXPECT_FALSE(IsValidSampleFileOp(request));
    }
}
