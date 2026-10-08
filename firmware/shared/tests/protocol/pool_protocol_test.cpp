#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
using namespace WaveX::Protocol;
namespace {
template <typename T>
T RoundTrip(MessageType type, const T& message) {
    std::array<uint8_t, 1024> packet{};
    EXPECT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), type, &message, sizeof(message)),
              0u);
    T read;
    EXPECT_TRUE(ProtocolHandler::ParseMessage(packet.data(), type, &read, sizeof(read)));
    EXPECT_EQ(std::memcmp(&read, &message, sizeof(read)), 0);
    return read;
}
PoolOpMessage Op(uint8_t op) {
    PoolOpMessage m;
    m.request_id = 7;
    m.op = op;
    if (op != POOL_NEW) {
        m.slot = 3;
        m.id = 40;
        m.revision = 2;
    }
    if (op == POOL_DUPLICATE || op == POOL_RENAME || op == POOL_NEW)
        std::strcpy(m.name, "Bass 2");
    if (op == POOL_DUPLICATE || op == POOL_NEW)
        m.dest = POOL_FIRST_FREE;
    if (op == POOL_MOVE)
        m.dest = 9;
    if (op == POOL_ASSIGN || op == POOL_UNASSIGN)
        m.track = 15;
    return m;
}
}  // namespace

TEST(PoolProtocol, PageRequestAndPageRoundTrip) {
    PoolPageReqMessage request;
    request.request_id = 11;
    request.page = 7;
    EXPECT_TRUE(IsValidPoolPageReq(RoundTrip(MSG_POOL_PAGE_REQ, request)));
    request.page = POOL_PAGES;
    EXPECT_FALSE(IsValidPoolPageReq(request));
    request.page = 0;
    request.request_id = 0;
    EXPECT_FALSE(IsValidPoolPageReq(request));

    PoolPageMessage page;
    page.request_id = 11;
    page.generation = 0x12345678;
    page.page = 7;
    page.count = 128;
    page.entries[15].id = 99;
    page.entries[15].revision = 4;
    page.entries[15].tracks = 0x8001;
    page.entries[15].mode = POOL_MODE_KIT;
    page.entries[15].zones = 64;
    std::strcpy(page.entries[15].name, "Kit 909");
    EXPECT_TRUE(IsValidPoolPage(RoundTrip(MSG_POOL_PAGE, page)));
    auto bad = page;
    bad.count = 129;
    EXPECT_FALSE(IsValidPoolPage(bad));
    bad = page;
    bad.entries[15].zones = 65;
    EXPECT_FALSE(IsValidPoolPage(bad));
    bad = page;
    bad.entries[0].name[0] = 'X';  // an empty slot carries nothing
    EXPECT_FALSE(IsValidPoolPage(bad));
    bad = page;
    std::memset(bad.entries[15].name, 'A', sizeof(bad.entries[15].name));
    EXPECT_FALSE(IsValidPoolPage(bad));
}

TEST(PoolProtocol, EveryOperationRoundTripsWithItsOwnFields) {
    for (uint8_t op = POOL_ASSIGN; op <= POOL_NEW; ++op) {
        SCOPED_TRACE(op);
        auto m = Op(op);
        m.flags = POOL_CONFIRM;
        EXPECT_TRUE(IsValidPoolOp(RoundTrip(MSG_POOL_OP, m)));
        auto bad = m;
        bad.flags = 2;
        EXPECT_FALSE(IsValidPoolOp(bad));
        bad = m;
        bad.reserved[1] = 1;
        EXPECT_FALSE(IsValidPoolOp(bad));
        bad = m;
        bad.request_id = 0;
        EXPECT_FALSE(IsValidPoolOp(bad));
    }
    auto m = Op(POOL_NEW);
    m.op = POOL_NEW + 1;
    EXPECT_FALSE(IsValidPoolOp(m));
    m.op = 0;
    EXPECT_FALSE(IsValidPoolOp(m));
}

TEST(PoolProtocol, RejectsFieldsAnOperationDoesNotUse) {
    auto assign = Op(POOL_ASSIGN);
    assign.dest_id = 41;  // the Track's current sound
    EXPECT_TRUE(IsValidPoolOp(assign));
    assign.track = 16;
    EXPECT_FALSE(IsValidPoolOp(assign));
    assign = Op(POOL_ASSIGN);
    std::strcpy(assign.name, "X");
    EXPECT_FALSE(IsValidPoolOp(assign));
    assign = Op(POOL_ASSIGN);
    assign.revision = 0;
    EXPECT_FALSE(IsValidPoolOp(assign));

    auto unassign = Op(POOL_UNASSIGN);
    unassign.dest_id = 1;
    EXPECT_FALSE(IsValidPoolOp(unassign));

    auto copy = Op(POOL_DUPLICATE);
    copy.dest = 3;  // onto itself
    EXPECT_FALSE(IsValidPoolOp(copy));
    copy.dest = 4;
    copy.dest_id = 77;  // replaces the sound now at dest
    EXPECT_TRUE(IsValidPoolOp(copy));
    copy.dest = POOL_FIRST_FREE;  // a free slot cannot expect a sound
    EXPECT_FALSE(IsValidPoolOp(copy));
    copy = Op(POOL_DUPLICATE);
    copy.dest = 128;
    EXPECT_FALSE(IsValidPoolOp(copy));
    copy = Op(POOL_DUPLICATE);
    std::strcpy(copy.name, " bad");
    EXPECT_FALSE(IsValidPoolOp(copy));

    auto move = Op(POOL_MOVE);
    move.dest = POOL_FIRST_FREE;
    EXPECT_FALSE(IsValidPoolOp(move));
    move.dest = 3;
    EXPECT_FALSE(IsValidPoolOp(move));

    auto rename = Op(POOL_RENAME);
    rename.name[0] = 0;
    EXPECT_FALSE(IsValidPoolOp(rename));

    auto remove = Op(POOL_REMOVE);
    remove.track = 1;
    EXPECT_FALSE(IsValidPoolOp(remove));

    auto created = Op(POOL_NEW);
    created.mode = POOL_MODE_KIT;
    EXPECT_TRUE(IsValidPoolOp(created));
    created.mode = 2;
    EXPECT_FALSE(IsValidPoolOp(created));
    created = Op(POOL_NEW);
    created.id = 1;
    EXPECT_FALSE(IsValidPoolOp(created));
    created = Op(POOL_NEW);
    created.dest = 127;
    EXPECT_TRUE(IsValidPoolOp(created));
    created.dest_id = 5;  // New never replaces a sound
    EXPECT_FALSE(IsValidPoolOp(created));
}

TEST(PoolProtocol, StatusRoundTripAndBounds) {
    PoolStatusMessage status;
    status.request_id = 7;
    status.id = 50;
    status.generation = 3;
    status.op = POOL_DUPLICATE;
    status.slot = 127;
    status.tracks = 0xFFFF;
    EXPECT_TRUE(IsValidPoolStatus(RoundTrip(MSG_POOL_STATUS, status)));
    status.slot = 0xFF;
    status.error = POOL_NO_MEMORY;
    EXPECT_TRUE(IsValidPoolStatus(status));
    status.error = POOL_NO_MEMORY + 1;
    EXPECT_FALSE(IsValidPoolStatus(status));
    status.error = POOL_OK;
    status.slot = 128;
    EXPECT_FALSE(IsValidPoolStatus(status));
    status.slot = 0;
    status.op = POOL_NEW + 1;
    EXPECT_FALSE(IsValidPoolStatus(status));
}
