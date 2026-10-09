#include "ui/preset_bridge.h"

#include <gtest/gtest.h>

#include <cstring>

using namespace wavex_ui;
using namespace WaveX::Protocol;

namespace {
TrackBindingMessage Playing(uint8_t track, uint8_t preset_slot, uint32_t id, uint32_t revision) {
    TrackBindingMessage binding(track, TRACK_BINDING_PATCH);
    binding.preset_slot = preset_slot;
    binding.preset_id = id;
    binding.preset_revision = revision;
    return binding;
}
}  // namespace

TEST(PresetBridge, AssignToAnEmptyTrackIsOneNewPresetFromTheVoiceBoundToTheTrack) {
    const auto op = PresetBridge::AssignVoice(41, 9, 3, nullptr);
    EXPECT_TRUE(IsValidPresetOp(op));
    EXPECT_EQ(op.request_id, 41u);
    EXPECT_EQ(op.op, PRESET_NEW);
    EXPECT_EQ(op.voice, 9);  // the Voice Pool slot
    EXPECT_EQ(op.track, 3);
    EXPECT_EQ(op.track_id, 0u);  // the Track plays nothing now
    EXPECT_EQ(op.dest, PRESET_FIRST_FREE);
    EXPECT_EQ(op.flags, 0);
    EXPECT_EQ(op.name[0], 0);  // the Daisy names the Preset after the Voice
    EXPECT_EQ(op.type, 0);     // and takes its type from the Voice's mode
    EXPECT_EQ(op.id, 0u);
    EXPECT_EQ(op.slot, 0);
}

TEST(PresetBridge, AnEmptyBindingNeedsNoConfirmation) {
    const TrackBindingMessage empty(3, TRACK_BINDING_EMPTY);
    EXPECT_FALSE(PresetBridge::HasPreset(empty));
    const auto op = PresetBridge::AssignVoice(1, 0, 3, &empty);
    EXPECT_EQ(op.track_id, 0u);
    EXPECT_EQ(op.flags, 0);
    EXPECT_TRUE(IsValidPresetOp(op));
}

TEST(PresetBridge, ReplacingATracksPresetNamesItAndCarriesTheUsersConfirmation) {
    const auto binding = Playing(7, 31, 0x1234, 5);
    EXPECT_TRUE(PresetBridge::HasPreset(binding));
    const auto op = PresetBridge::AssignVoice(2, 127, 7, &binding);
    EXPECT_TRUE(IsValidPresetOp(op));
    EXPECT_EQ(op.track_id, 0x1234u);  // the Track must still be playing this Preset
    EXPECT_EQ(op.flags, PRESET_CONFIRM);
    EXPECT_EQ(op.voice, 127);
}

TEST(PresetBridge, EveryVoiceSlotAndTrackBuildsAValidCommand) {
    for (uint8_t voice = 0; voice < 128; ++voice)
        for (uint8_t track = 0; track < 16; ++track)
            ASSERT_TRUE(IsValidPresetOp(PresetBridge::AssignVoice(1, voice, track, nullptr)))
                << int(voice) << "/" << int(track);
    EXPECT_FALSE(IsValidPresetOp(PresetBridge::AssignVoice(1, 128, 0, nullptr)));
    EXPECT_FALSE(IsValidPresetOp(PresetBridge::AssignVoice(1, 0, 16, nullptr)));
    EXPECT_FALSE(IsValidPresetOp(PresetBridge::AssignVoice(0, 0, 0, nullptr)));
}

TEST(PresetBridge, UnassignNamesTheTracksPresetByIdentityAndRevision) {
    const auto binding = Playing(4, 12, 77, 9);
    PresetOpMessage op;
    ASSERT_TRUE(PresetBridge::UnassignTrack(5, 4, binding, &op));
    EXPECT_EQ(op.op, PRESET_UNASSIGN);
    EXPECT_EQ(op.slot, 12);
    EXPECT_EQ(op.id, 77u);
    EXPECT_EQ(op.revision, 9u);
    EXPECT_EQ(op.track, 4);
    EXPECT_EQ(op.track_id, 0u);
    EXPECT_TRUE(IsValidPresetOp(op));
}

TEST(PresetBridge, UnassignNeedsABindingThatNamesAPreset) {
    PresetOpMessage op;
    const TrackBindingMessage empty(4, TRACK_BINDING_EMPTY);
    EXPECT_FALSE(PresetBridge::UnassignTrack(5, 4, empty, &op));
    auto no_id = Playing(4, 12, 0, 9);
    EXPECT_FALSE(PresetBridge::UnassignTrack(5, 4, no_id, &op));
    auto no_slot = Playing(4, 0xFF, 77, 9);
    EXPECT_FALSE(PresetBridge::UnassignTrack(5, 4, no_slot, &op));
    EXPECT_FALSE(PresetBridge::UnassignTrack(5, 4, Playing(4, 12, 77, 9), nullptr));
    auto no_revision = Playing(4, 12, 77, 0);
    // ... and neither does a revision-less one: the command would be invalid.
    EXPECT_FALSE(PresetBridge::UnassignTrack(5, 4, no_revision, &op));
}
