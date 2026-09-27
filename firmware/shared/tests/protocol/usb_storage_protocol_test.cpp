#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
using namespace WaveX::Protocol;
template <class T>
void UsbRoundTrip(MessageType type, const T& m) {
    std::array<uint8_t, 1024> wire{};
    T result{};
    ASSERT_GT(ProtocolHandler::CreatePacket(wire.data(), wire.size(), type, &m, sizeof(m)), 0);
    ASSERT_TRUE(ProtocolHandler::ParseMessage(wire.data(), type, &result, sizeof(result)));
    EXPECT_EQ(std::memcmp(&m, &result, sizeof(m)), 0);
}
TEST(UsbStorageWire, ControlAndListingRoundTrip) {
    UsbStorageOpMessage op;
    op.request_id = 12;
    op.op = USB_STORAGE_COPY;
    op.media = 2;
    std::strcpy(op.path, "1:/Drums/Kick.wav");
    ASSERT_TRUE(IsValidUsbStorageOp(op));
    UsbRoundTrip(MSG_USB_STORAGE_OP, op);
    UsbStorageStatusMessage s;
    s.request_id = 12;
    s.operation_id = 12;
    s.media = 2;
    s.state = USB_STORAGE_READY;
    s.count = 8;
    std::strcpy(s.path, "1:/Drums");
    for (auto& e: s.entries)
        std::strcpy(e.name, "Kick.wav");
    ASSERT_TRUE(IsValidUsbStorageStatus(s));
    UsbRoundTrip(MSG_USB_STORAGE_STATUS, s);
    s.count = 9;
    EXPECT_FALSE(IsValidUsbStorageStatus(s));
    s.count = 1;
    s.entries[0].directory = 2;
    EXPECT_FALSE(IsValidUsbStorageStatus(s));
}
TEST(UsbStorageWire, RejectsForeignPathsTraversalAndUnterminatedNames) {
    UsbStorageOpMessage op;
    op.request_id = 1;
    op.op = USB_STORAGE_BROWSE;
    for (const char* path: {"0:/", "1:/../x", "1:/a/../x", "1://a", "1:/a/", "1:/a./x", "1:/a:b"}) {
        std::strcpy(op.path, path);
        EXPECT_FALSE(IsValidUsbStorageOp(op)) << path;
    }
    std::strcpy(op.path, "1:/");
    EXPECT_TRUE(IsValidUsbStorageOp(op));
    std::memset(op.path, 'x', sizeof(op.path));
    EXPECT_FALSE(IsValidUsbStorageOp(op));
    op.op = USB_STORAGE_CANCEL;
    EXPECT_FALSE(IsValidUsbStorageOp(op));
    op.target_id = 8;
    EXPECT_TRUE(IsValidUsbStorageOp(op));
}

TEST(UsbStorageWire, PreparationAndFinalizationRemainCorrelated) {
    UsbStorageStatusMessage s;
    s.request_id = 7;
    s.operation_id = 5;
    s.total = s.copied = 2044;
    for (auto state: {USB_STORAGE_PREPARING, USB_STORAGE_COPYING, USB_STORAGE_FINALIZING}) {
        s.state = state;
        ASSERT_TRUE(IsValidUsbStorageStatus(s));
        UsbRoundTrip(MSG_USB_STORAGE_STATUS, s);
    }
    s.error = USB_STORAGE_RESTART_REQUIRED;
    EXPECT_TRUE(IsValidUsbStorageStatus(s));
    UsbRoundTrip(MSG_USB_STORAGE_STATUS, s);
    s.state = USB_STORAGE_FINALIZING + 1;
    EXPECT_FALSE(IsValidUsbStorageStatus(s));
}
