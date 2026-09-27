#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>

using namespace WaveX::Protocol;

TEST(SceneProtocol, OperationsAndFullSlotStatusRoundTrip) {
    std::array<uint8_t, 512> packet{};
    for (uint8_t op = SCENE_GET; op <= SCENE_CLEAR; ++op) {
        SceneOpMessage request;
        request.request_id = 100 + op;
        request.op = op;
        request.slot = 7;
        std::strcpy(request.name, "Outro");
        ASSERT_TRUE(IsValidSceneOp(request));
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_SCENE_OP, &request, sizeof(request)),
                  0u);
        SceneOpMessage restored;
        ASSERT_TRUE(ProtocolHandler::ParseMessage(
            packet.data(), MSG_SCENE_OP, &restored, sizeof(restored)));
        EXPECT_EQ(std::memcmp(&request, &restored, sizeof(request)), 0);
    }
    SceneStatusMessage status;
    status.request_id = 88;
    status.completed_request_id = 87;
    status.completed_op = SCENE_STORE;
    status.used_mask = 0x81;
    status.active_scene = 0;
    status.queued_scene = 7;
    std::strcpy(status.names[0], "Verse");
    std::strcpy(status.names[7], "Outro");
    ASSERT_TRUE(IsValidSceneStatus(status));
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_SCENE_STATUS, &status, sizeof(status)),
              0u);
    SceneStatusMessage restored;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(
        packet.data(), MSG_SCENE_STATUS, &restored, sizeof(restored)));
    EXPECT_EQ(std::memcmp(&status, &restored, sizeof(status)), 0);
}

TEST(SceneProtocol, RejectsInvalidIdentitySlotAndState) {
    SceneOpMessage request;
    EXPECT_FALSE(IsValidSceneOp(request));
    request.request_id = 1;
    EXPECT_TRUE(IsValidSceneOp(request));
    request.slot = SCENE_CAPACITY;
    EXPECT_FALSE(IsValidSceneOp(request));
    request.slot = 0;
    request.op = SCENE_CLEAR + 1;
    EXPECT_FALSE(IsValidSceneOp(request));
    request.op = SCENE_STORE;
    std::memset(request.name, 'x', sizeof(request.name));
    EXPECT_FALSE(IsValidSceneOp(request));

    SceneStatusMessage status;
    EXPECT_FALSE(IsValidSceneStatus(status));
    status.request_id = 1;
    EXPECT_TRUE(IsValidSceneStatus(status));
    status.queued_scene = SCENE_CAPACITY;
    EXPECT_FALSE(IsValidSceneStatus(status));
    status.queued_scene = SCENE_NONE;
    status.busy = 1;
    EXPECT_FALSE(IsValidSceneStatus(status));
    status.active_request_id = 2;
    EXPECT_TRUE(IsValidSceneStatus(status));
    std::memset(status.names[7], 'x', sizeof(status.names[7]));
    EXPECT_FALSE(IsValidSceneStatus(status));
}

TEST(SceneProtocol, CancelledRecallRoundTrip) {
    SceneStatusMessage status;
    status.request_id = 12;
    status.completed_request_id = 11;
    status.completed_op = SCENE_RECALL;
    status.error = SCENE_CANCELLED;
    ASSERT_TRUE(IsValidSceneStatus(status));
    std::array<uint8_t, 512> packet{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_SCENE_STATUS, &status, sizeof(status)),
              0u);
    SceneStatusMessage restored;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(
        packet.data(), MSG_SCENE_STATUS, &restored, sizeof(restored)));
    EXPECT_EQ(std::memcmp(&status, &restored, sizeof(status)), 0);
    status.error = SCENE_CANCELLED + 1;
    EXPECT_FALSE(IsValidSceneStatus(status));
}
