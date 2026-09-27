#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
using namespace WaveX::Protocol;
template <class T>
void RoundTrip(MessageType type, const T& m) {
    std::array<uint8_t, 1024> wire{};
    ASSERT_GT(ProtocolHandler::CreatePacket(wire.data(), wire.size(), type, &m, sizeof(m)), 0);
    T copy{};
    ASSERT_TRUE(ProtocolHandler::ParseMessage(wire.data(), type, &copy, sizeof(copy)));
    EXPECT_EQ(std::memcmp(&m, &copy, sizeof(m)), 0);
}
TEST(UsbImportProtocol, RoundTripAndBounds) {
    ImportOpMessage op;
    op.request_id = 42;
    op.total_bytes = 4096;
    op.op = IMPORT_BEGIN;
    std::strcpy(op.name, "Drum 1.WAV");
    ASSERT_TRUE(IsValidImportOp(op));
    RoundTrip(MSG_IMPORT_OP, op);
    std::strcpy(op.name, "../bad.wav");
    EXPECT_FALSE(IsValidImportOp(op));
    std::memset(op.name, 'x', sizeof(op.name));
    EXPECT_FALSE(IsValidImportOp(op));
    ImportDataMessage data;
    data.request_id = 42;
    data.offset = 512;
    data.size = 512;
    data.bytes[511] = 173;
    ASSERT_TRUE(IsValidImportData(data));
    RoundTrip(MSG_IMPORT_DATA, data);
    data.size = 513;
    EXPECT_FALSE(IsValidImportData(data));
    data.size = 512;
    data.offset = UINT32_MAX;
    EXPECT_FALSE(IsValidImportData(data));
    ImportStatusMessage status{42, 42, 4096, 4096, IMPORT_DONE, IMPORT_OK};
    ASSERT_TRUE(IsValidImportStatus(status));
    RoundTrip(MSG_IMPORT_STATUS, status);
    status.received++;
    EXPECT_FALSE(IsValidImportStatus(status));
}
