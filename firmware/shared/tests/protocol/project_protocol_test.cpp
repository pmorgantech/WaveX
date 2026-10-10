#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include "spi_protocol/project_flow.hpp"
#include <array>
#include <cstring>
using namespace WaveX::Protocol;
TEST(ProjectProtocol, EveryOperationAndRetainedStatusRoundTrip) {
    std::array<uint8_t, 128> packet{};
    for (uint8_t op = PROJECT_GET; op <= PROJECT_CLEAR_SOUNDS; ++op) {
        ProjectOpMessage request;
        request.request_id = 0x87654321;
        request.op = op;
        request.flags = op == PROJECT_LOAD || op == PROJECT_NEW || op == PROJECT_CLEAR_SOUNDS
                            ? PROJECT_DISCARD_CHANGES
                            : 0;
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
    request.op = PROJECT_CLEAR_SOUNDS + 1;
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
    status.completed_op = PROJECT_CLEAR_SOUNDS;  // the new op reports like any other
    EXPECT_TRUE(IsValidProjectStatus(status));
    status.completed_op = PROJECT_CLEAR_SOUNDS + 1;
    EXPECT_FALSE(IsValidProjectStatus(status));
    status.completed_op = PROJECT_GET;
    std::memset(status.name, 'x', sizeof(status.name));
    EXPECT_FALSE(IsValidProjectStatus(status));
}
TEST(ProjectProtocol, SizesAreUnchangedAndTheNewOpAndErrorsKeepTheirValues) {
    EXPECT_EQ(sizeof(ProjectOpMessage), 32u);
    EXPECT_EQ(sizeof(ProjectStatusMessage), 44u);
    EXPECT_EQ(PROJECT_SAVE, 4);
    EXPECT_EQ(PROJECT_CLEAR_SOUNDS, 5);
    EXPECT_EQ(PROJECT_AUDIO_BUSY, 11);  // earlier values do not move
    EXPECT_EQ(PROJECT_UNSAVED, 12);
    EXPECT_EQ(PROJECT_SOUNDS_MISSING, 13);
    EXPECT_EQ(PROJECT_SOUNDS_REFUSED, 14);
    EXPECT_EQ(PROJECT_PARTIAL, 15);
    EXPECT_EQ(PROTOCOL_VERSION, 26u);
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
TEST(ProjectFlow, ClearAllAsksOnlyForUnsavedSoundsAndEachAnswerHasOneOutcome) {
    ProjectStatusMessage status;
    EXPECT_FALSE(ClearNeedsUnsavedChoice(status));
    status.dirty = PROJECT_DIRTY_SEQUENCE;  // unsaved Track edits do not make the sounds unsaved
    EXPECT_FALSE(ClearNeedsUnsavedChoice(status));
    status.dirty = PROJECT_DIRTY_SOUNDS;
    EXPECT_TRUE(ClearNeedsUnsavedChoice(status));
    status.dirty = PROJECT_DIRTY_SOUNDS | PROJECT_DIRTY_SEQUENCE;
    EXPECT_TRUE(ClearNeedsUnsavedChoice(status));
    // Unsaved: Save as Bank / Clear / Cancel. Clear is then a deliberate discard.
    EXPECT_EQ(ResolveClear(ClearChoice::SaveAsBank, true), ClearAction::SaveThenClear);
    EXPECT_EQ(ResolveClear(ClearChoice::Clear, true), ClearAction::ClearDiscarding);
    EXPECT_EQ(ResolveClear(ClearChoice::Cancel, true), ClearAction::Abort);
    // Saved: Clear / Cancel, and Clear carries no flag, so a stale view is refused.
    EXPECT_EQ(ResolveClear(ClearChoice::Clear, false), ClearAction::Clear);
    EXPECT_EQ(ResolveClear(ClearChoice::Cancel, false), ClearAction::Abort);
    EXPECT_EQ(ResolveClear(ClearChoice::SaveAsBank, false), ClearAction::Abort);  // not offered
    EXPECT_EQ(ProjectFlagsFor(ClearAction::Clear), 0);
    EXPECT_EQ(ProjectFlagsFor(ClearAction::Abort), 0);
    EXPECT_EQ(ProjectFlagsFor(ClearAction::ClearDiscarding), PROJECT_DISCARD_CHANGES);
    EXPECT_EQ(ProjectFlagsFor(ClearAction::SaveThenClear), PROJECT_DISCARD_CHANGES);
}
TEST(ProjectFlow, ClearAllSummaryNamesTheCountsAndTheTracksThatGoSilent) {
    char text[160];
    FormatClearSummary(text, sizeof(text), 12, 9, 0x000F, false);
    EXPECT_STREQ(text, "Clear 12 Voices and 9 Presets? Tracks 1-4 go silent.");
    FormatClearSummary(text, sizeof(text), 1, 1, 0x0004, false);
    EXPECT_STREQ(text, "Clear 1 Voice and 1 Preset? Track 3 goes silent.");
    FormatClearSummary(text, sizeof(text), 2, 2, 0x0003, false);
    EXPECT_STREQ(text, "Clear 2 Voices and 2 Presets? Tracks 1, 2 go silent.");
    FormatClearSummary(text, sizeof(text), 5, 4, 0x8035, false);  // 1, 3, 5-6, 16
    EXPECT_STREQ(text, "Clear 5 Voices and 4 Presets? Tracks 1, 3, 5, 6, 16 go silent.");
    FormatClearSummary(text, sizeof(text), 3, 0, 0, false);
    EXPECT_STREQ(text, "Clear 3 Voices and 0 Presets? No Track plays a Preset.");
    FormatClearSummary(text, sizeof(text), 2, 1, 0x0001, true);
    EXPECT_STREQ(text,
                 "Clear 2 Voices and 1 Preset? Track 1 goes silent.\n"
                 "The sounds have unsaved changes. Save as Bank first, or they are lost.");
    char small[24];  // truncates, always terminated
    const size_t n = FormatClearSummary(small, sizeof(small), 12, 9, 0x00FF, true);
    EXPECT_EQ(n, std::strlen(small));
    EXPECT_LT(n, sizeof(small));
}
