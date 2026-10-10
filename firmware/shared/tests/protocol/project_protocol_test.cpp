#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include "spi_protocol/project_flow.hpp"
#include <array>
#include <cstring>
using namespace WaveX::Protocol;
TEST(ProjectProtocol, EveryOperationAndRetainedStatusRoundTrip) {
    std::array<uint8_t, 128> packet{};
    for (uint8_t op = PROJECT_GET; op <= PROJECT_SAVE; ++op) {
        ProjectOpMessage request;
        request.request_id = 0x87654321;
        request.op = op;
        request.flags = op == PROJECT_LOAD || op == PROJECT_NEW ? PROJECT_DISCARD_CHANGES : 0;
        std::strcpy(request.name, "Night project");
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_PROJECT_OP, &request, sizeof(request)),
                  0u);
        ProjectOpMessage parsed;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_PROJECT_OP, &parsed, sizeof(parsed)));
        EXPECT_EQ(std::memcmp(&request, &parsed, sizeof(parsed)), 0);
        EXPECT_TRUE(IsValidProjectOp(parsed));
    }
    for (uint8_t error = PROJECT_OK; error <= PROJECT_PARTIAL; ++error) {
        ProjectStatusMessage status;
        status.request_id = 555;
        status.active_request_id = 444;
        status.completed_request_id = 333;
        status.busy = 1;
        status.error = error;
        status.active_op = PROJECT_LOAD;
        status.completed_op = PROJECT_SAVE_COPY;
        status.progress = 73;
        status.failed_track = 15;
        status.dirty = error % 4;
        std::strcpy(status.name, "Earlier project");
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_PROJECT_STATUS, &status, sizeof(status)),
                  0u);
        ProjectStatusMessage parsed;
        ASSERT_TRUE(ProtocolHandler::ParseMessage(
            packet.data(), MSG_PROJECT_STATUS, &parsed, sizeof(parsed)));
        EXPECT_EQ(std::memcmp(&status, &parsed, sizeof(parsed)), 0);
        EXPECT_TRUE(IsValidProjectStatus(parsed));
    }
}
TEST(ProjectProtocol, RejectsInvalidIdsBoundsAndUnterminatedStatus) {
    ProjectOpMessage request;
    EXPECT_FALSE(IsValidProjectOp(request));
    request.request_id = 1;
    EXPECT_TRUE(IsValidProjectOp(request));
    request.reserved[1] = 1;
    EXPECT_FALSE(IsValidProjectOp(request));
    request.reserved[1] = 0;
    request.flags = 2;  // only PROJECT_DISCARD_CHANGES exists
    EXPECT_FALSE(IsValidProjectOp(request));
    request.flags = PROJECT_DISCARD_CHANGES;
    EXPECT_TRUE(IsValidProjectOp(request));
    request.op = PROJECT_SAVE + 1;
    EXPECT_FALSE(IsValidProjectOp(request));
    ProjectStatusMessage status;
    status.request_id = 1;
    EXPECT_TRUE(IsValidProjectStatus(status));
    status.busy = 1;
    EXPECT_FALSE(IsValidProjectStatus(status));
    status.active_request_id = 2;
    status.active_op = PROJECT_LOAD;
    EXPECT_TRUE(IsValidProjectStatus(status));
    status.progress = 101;
    EXPECT_FALSE(IsValidProjectStatus(status));
    status.progress = 99;
    status.failed_track = 16;
    EXPECT_FALSE(IsValidProjectStatus(status));
    status.failed_track = 0xff;
    status.dirty = 4;  // only the sounds and sequence bits exist
    EXPECT_FALSE(IsValidProjectStatus(status));
    status.dirty = PROJECT_DIRTY_SOUNDS | PROJECT_DIRTY_SEQUENCE;
    EXPECT_TRUE(IsValidProjectStatus(status));
    status.reserved = 1;
    EXPECT_FALSE(IsValidProjectStatus(status));
    status.reserved = 0;
    status.error = PROJECT_PARTIAL + 1;
    EXPECT_FALSE(IsValidProjectStatus(status));
    status.error = PROJECT_OK;
    std::memset(status.name, 'x', sizeof(status.name));
    EXPECT_FALSE(IsValidProjectStatus(status));
}
TEST(ProjectProtocol, SizesAreUnchangedAndTheNewOpAndErrorsKeepTheirValues) {
    EXPECT_EQ(sizeof(ProjectOpMessage), 32u);
    EXPECT_EQ(sizeof(ProjectStatusMessage), 44u);
    EXPECT_EQ(PROJECT_SAVE, 4);
    EXPECT_EQ(PROJECT_AUDIO_BUSY, 11);  // earlier values do not move
    EXPECT_EQ(PROJECT_UNSAVED, 12);
    EXPECT_EQ(PROJECT_SOUNDS_MISSING, 13);
    EXPECT_EQ(PROJECT_SOUNDS_REFUSED, 14);
    EXPECT_EQ(PROJECT_PARTIAL, 15);
    EXPECT_EQ(PROTOCOL_VERSION, 25u);
}
// The ESP32's Save / Discard / Cancel decision: the Daisy owns the dirty state.
TEST(ProjectFlow, OnlyUnsavedWorkAsksAndEachAnswerHasOneOutcome) {
    ProjectStatusMessage status;
    status.request_id = 1;
    EXPECT_FALSE(ProjectNeedsUnsavedPrompt(status));
    for (const uint8_t dirty: {PROJECT_DIRTY_SOUNDS,
                               PROJECT_DIRTY_SEQUENCE,
                               uint8_t{PROJECT_DIRTY_SOUNDS | PROJECT_DIRTY_SEQUENCE}}) {
        status.dirty = dirty;
        EXPECT_TRUE(ProjectNeedsUnsavedPrompt(status)) << int(dirty);
    }
    // A named Project saves in place; one never saved asks for a name first.
    EXPECT_FALSE(ProjectIsNamed(status));
    EXPECT_EQ(ResolveUnsaved(UnsavedChoice::Save, status), UnsavedAction::SaveAsThenGo);
    std::strcpy(status.name, "Night set");
    EXPECT_TRUE(ProjectIsNamed(status));
    EXPECT_EQ(ResolveUnsaved(UnsavedChoice::Save, status), UnsavedAction::SaveThenGo);
    EXPECT_EQ(ResolveUnsaved(UnsavedChoice::Discard, status), UnsavedAction::GoDiscarding);
    EXPECT_EQ(ResolveUnsaved(UnsavedChoice::Cancel, status), UnsavedAction::Abort);
    EXPECT_EQ(ResolveUnsaved(UnsavedChoice::Cancel, ProjectStatusMessage{}), UnsavedAction::Abort);
    // Only a discard carries the flag; a Load after a Save needs none.
    EXPECT_EQ(ProjectFlagsFor(UnsavedAction::GoDiscarding), PROJECT_DISCARD_CHANGES);
    EXPECT_EQ(ProjectFlagsFor(UnsavedAction::SaveThenGo), 0);
    EXPECT_EQ(ProjectFlagsFor(UnsavedAction::SaveAsThenGo), 0);
    EXPECT_EQ(ProjectFlagsFor(UnsavedAction::Abort), 0);
}
TEST(ProjectFlow, AFailedSaveNeverContinuesToTheLoadOrNew) {
    EXPECT_TRUE(ProjectSaveAllowsContinuing(PROJECT_OK));
    for (uint8_t error = PROJECT_BUSY; error <= PROJECT_PARTIAL; ++error)
        EXPECT_FALSE(ProjectSaveAllowsContinuing(error)) << int(error);
}
