#include "ui/preset_commands.h"

#include <gtest/gtest.h>

#include <cstring>

using namespace wavex_ui;
using namespace WaveX::Protocol;
namespace C = wavex_ui::PresetCommands;

namespace {
PresetPageEntry Entry(uint32_t id, uint32_t revision, const char* name, uint16_t tracks = 0) {
    PresetPageEntry e;
    e.id = id;
    e.revision = revision;
    e.tracks = tracks;
    e.refs = 2;
    std::strcpy(e.name, name);
    return e;
}
TrackBindingMessage Playing(uint8_t track, uint8_t slot, uint32_t id) {
    TrackBindingMessage b(track, TRACK_BINDING_PATCH);
    b.preset_slot = slot;
    b.preset_id = id;
    b.preset_revision = 4;
    return b;
}
}  // namespace

TEST(PresetCommands, NewEmptyNamesTheSlotItWillFillAndBindsNoTrack) {
    const auto op = C::NewEmpty(5, 17, "Layered pad");
    EXPECT_TRUE(IsValidPresetOp(op));
    EXPECT_EQ(op.op, PRESET_NEW);
    EXPECT_EQ(op.dest, 17);
    EXPECT_EQ(op.voice, PRESET_NONE);
    EXPECT_EQ(op.track, PRESET_NONE);
    EXPECT_STREQ(op.name, "Layered pad");
    EXPECT_TRUE(IsValidPresetOp(C::NewEmpty(6, PRESET_FIRST_FREE, "Kit", PRESET_TYPE_DRUM)));
}

TEST(PresetCommands, NewFromVoiceLeavesTheNamingToTheDaisy) {
    const auto op = C::NewFromVoice(5, 42, PRESET_FIRST_FREE);
    EXPECT_TRUE(IsValidPresetOp(op));
    EXPECT_EQ(op.voice, 42);
    EXPECT_EQ(op.track, PRESET_NONE);  // no Track is touched
    EXPECT_EQ(op.name[0], 0);
}

TEST(PresetCommands, DuplicateRenameAndRemoveNameTheSourceByIdentityAndRevision) {
    const auto entry = Entry(0xAB, 9, "Rhodes", 1u << 2);
    const auto copy = C::Duplicate(1, 12, entry, "Rhodes");
    EXPECT_TRUE(IsValidPresetOp(copy));
    EXPECT_EQ(copy.slot, 12);
    EXPECT_EQ(copy.id, 0xABu);
    EXPECT_EQ(copy.revision, 9u);
    EXPECT_EQ(copy.dest, PRESET_FIRST_FREE);
    const auto rename = C::Rename(2, 12, entry, "Rhodes 2");
    EXPECT_TRUE(IsValidPresetOp(rename));
    EXPECT_STREQ(rename.name, "Rhodes 2");
    const auto remove = C::Remove(3, 12, entry);
    EXPECT_TRUE(IsValidPresetOp(remove));
    EXPECT_EQ(remove.flags, PRESET_CONFIRM);  // the UI has named the Tracks and asked
}

TEST(PresetCommands, CopiesOfImportedNamesBecomeValidNames) {
    const auto entry = Entry(1, 1, "x");
    EXPECT_TRUE(IsValidPresetOp(C::Duplicate(1, 0, entry, "Bad/name:1 ")));
    char name[PRESET_NAME_BYTES];
    C::CopyName("Bad/name:1 ", name);
    EXPECT_STREQ(name, "Bad_name_1");
    C::CopyName("   ", name);
    EXPECT_STREQ(name, "Copy");
}

TEST(PresetCommands, AssignToAnEmptyTrackNeedsNoConfirmation) {
    const auto entry = Entry(0xCD, 3, "Pad");
    const TrackBindingMessage empty(4, TRACK_BINDING_EMPTY);
    for (const TrackBindingMessage* current:
         {static_cast<const TrackBindingMessage*>(nullptr), &empty}) {
        const auto op = C::Assign(8, 30, entry, 4, current);
        EXPECT_TRUE(IsValidPresetOp(op));
        EXPECT_EQ(op.op, PRESET_ASSIGN);
        EXPECT_EQ(op.slot, 30);
        EXPECT_EQ(op.id, 0xCDu);
        EXPECT_EQ(op.revision, 3u);
        EXPECT_EQ(op.track, 4);
        EXPECT_EQ(op.track_id, 0u);
        EXPECT_EQ(op.flags, 0);
    }
}

TEST(PresetCommands, ReplacingATracksPresetNamesItAndCarriesTheConfirmation) {
    const auto entry = Entry(0xCD, 3, "Pad");
    const auto playing = Playing(4, 11, 0x99);
    const auto op = C::Assign(8, 30, entry, 4, &playing);
    EXPECT_TRUE(IsValidPresetOp(op));
    EXPECT_EQ(op.track_id, 0x99u);  // the Track must still be playing this one
    EXPECT_EQ(op.flags, PRESET_CONFIRM);
}

TEST(PresetCommands, EveryRefusalHasAnExplanationAndTheKeyLimitIsNamed) {
    for (uint8_t e = PRESET_BUSY; e <= PRESET_BAD_REF; ++e) {
        ASSERT_NE(C::ErrorText(e), nullptr);
        EXPECT_GT(std::strlen(C::ErrorText(e)), 10u) << int(e);
    }
    EXPECT_NE(std::strstr(C::ErrorText(PRESET_TOO_MANY_KEYS), "128"), nullptr);
}
