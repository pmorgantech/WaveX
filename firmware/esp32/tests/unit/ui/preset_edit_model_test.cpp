#include "ui/preset_edit_model.h"

#include <gtest/gtest.h>

#include <cstring>

using namespace WaveX::Protocol;
using wavex_ui::PresetEditModel;
using F = PresetEditModel;

namespace {
// The Daisy's Preset: two refs over Voice slots 4 and 9.
PresetEditSyncMessage Preset(uint32_t request, uint32_t revision, uint8_t error = 0) {
    PresetEditSyncMessage s;
    s.request_id = request;
    s.id = 0x77;
    s.revision = revision;
    s.slot = 6;
    s.error = error;
    s.type = PRESET_TYPE_MELODIC;
    s.count = 2;
    std::strcpy(s.name, "Stack");
    s.refs[0].voice = 4;
    s.refs[1].voice = 9;
    s.refs[1].key_lo = 60;
    return s;
}
PresetEditModel Opened() {
    PresetEditModel m;
    m.Reset(6);
    PresetEditOpMessage get;
    EXPECT_TRUE(m.Get(1, get));
    EXPECT_TRUE(IsValidPresetEditOp(get));
    EXPECT_EQ(get.slot, 6);
    EXPECT_TRUE(m.Accept(Preset(1, 5)));
    return m;
}
}  // namespace

TEST(PresetEditModel, AnsweredReadFillsTheEditableCopy) {
    auto m = Opened();
    EXPECT_TRUE(m.Ready());
    EXPECT_EQ(m.Count(), 2);
    EXPECT_EQ(m.Ref(1).voice, 9);
    EXPECT_EQ(m.Value(1, F::KeyLo), 60);
    EXPECT_EQ(m.Value(0, F::Volume), 100);  // unity gain shows as 100%
    EXPECT_STREQ(m.Name(), "Stack");
}

TEST(PresetEditModel, OnlyTheNewestRequestsReplyIsAccepted) {
    PresetEditModel m;
    m.Reset(6);
    PresetEditOpMessage get;
    ASSERT_TRUE(m.Get(7, get));
    EXPECT_FALSE(m.Accept(Preset(6, 5)));  // a reply to something older
    auto other_slot = Preset(7, 5);
    other_slot.slot = 7;
    EXPECT_FALSE(m.Accept(other_slot));
    EXPECT_FALSE(m.Valid());
    EXPECT_TRUE(m.Accept(Preset(7, 5)));
    EXPECT_FALSE(m.Accept(Preset(7, 5)));  // consumed
}

TEST(PresetEditModel, RapidEditsToOneFieldSendOnlyTheFinalValueWithTheRevision) {
    auto m = Opened();
    ASSERT_TRUE(m.Adjust(1, F::Volume, -30));
    ASSERT_TRUE(m.Adjust(1, F::Volume, -20));
    EXPECT_EQ(m.Value(1, F::Volume), 50);
    EXPECT_TRUE(m.Dirty());
    PresetEditOpMessage op;
    ASSERT_TRUE(m.Next(2, op));
    EXPECT_TRUE(IsValidPresetEditOp(op));
    EXPECT_EQ(op.op, PRESET_EDIT_SET_REF);
    EXPECT_EQ(op.index, 1);
    EXPECT_EQ(op.id, 0x77u);
    EXPECT_EQ(op.revision, 5u);  // the revision the Daisy last confirmed
    EXPECT_FLOAT_EQ(op.ref.volume, 0.5f);
    EXPECT_EQ(op.ref.voice, 9);
    EXPECT_EQ(op.ref.key_lo, 60);  // the rest of the row is carried unchanged
    // Nothing else goes out while it is outstanding, however much more is edited.
    ASSERT_TRUE(m.Adjust(1, F::Volume, -10));
    EXPECT_FALSE(m.Next(3, op));
    auto reply = Preset(2, 6);
    reply.refs[1].volume = 0.5f;
    reply.refs[1].key_lo = 60;
    ASSERT_TRUE(m.Accept(reply));
    EXPECT_FALSE(m.Pending());
    EXPECT_EQ(m.Value(1, F::Volume), 40);  // the edit made in flight survives
    ASSERT_TRUE(m.Next(3, op));
    EXPECT_EQ(op.revision, 6u);
    EXPECT_FLOAT_EQ(op.ref.volume, 0.4f);
    reply = Preset(3, 7);
    reply.refs[1].volume = 0.4f;
    reply.refs[1].key_lo = 60;
    ASSERT_TRUE(m.Accept(reply));
    EXPECT_TRUE(m.Ready());
    EXPECT_FALSE(m.Next(4, op));
}

TEST(PresetEditModel, GlobalsAndTypeAreTheirOwnEdits) {
    auto m = Opened();
    ASSERT_TRUE(m.Adjust(0, F::Transpose, 7));
    ASSERT_TRUE(m.Adjust(0, F::Send, 25));
    ASSERT_TRUE(m.Set(0, F::Type, 1));
    PresetEditOpMessage op;
    ASSERT_TRUE(m.Next(2, op));
    EXPECT_TRUE(IsValidPresetEditOp(op));
    EXPECT_EQ(op.op, PRESET_EDIT_SET_GLOBALS);
    EXPECT_EQ(op.transpose, 7);
    EXPECT_FLOAT_EQ(op.effect_send, 0.25f);
    EXPECT_FLOAT_EQ(op.master_volume, 1.0f);
    auto reply = Preset(2, 6);
    reply.transpose = 7;
    reply.effect_send = 0.25f;
    ASSERT_TRUE(m.Accept(reply));
    ASSERT_TRUE(m.Next(3, op));
    EXPECT_EQ(op.op, PRESET_EDIT_SET_TYPE);
    EXPECT_EQ(op.type, PRESET_TYPE_DRUM);
    EXPECT_TRUE(IsValidPresetEditOp(op));
}

TEST(PresetEditModel, RangesStayOrderedAndInsideTheirLimits) {
    auto m = Opened();
    ASSERT_TRUE(m.Adjust(0, F::KeyHi, -200));  // down to the low end, never past it
    EXPECT_EQ(m.Value(0, F::KeyHi), 0);
    EXPECT_FALSE(m.Adjust(0, F::KeyHi, -1));
    ASSERT_TRUE(m.Adjust(1, F::KeyLo, 200));
    EXPECT_EQ(m.Value(1, F::KeyLo), 127);
    EXPECT_FALSE(m.Adjust(0, F::VelLo, -5));  // velocity starts at 1
    EXPECT_EQ(m.Value(0, F::VelLo), 1);
    ASSERT_TRUE(m.Adjust(0, F::Volume, 1000));
    EXPECT_EQ(m.Value(0, F::Volume), 400);
    ASSERT_TRUE(m.Adjust(0, F::Pan, -1000));
    EXPECT_EQ(m.Value(0, F::Pan), -100);
    ASSERT_TRUE(m.Adjust(0, F::Coarse, 99));
    EXPECT_EQ(m.Value(0, F::Coarse), 48);
    ASSERT_TRUE(m.Adjust(0, F::Fine, -999));
    EXPECT_EQ(m.Value(0, F::Fine), -100);
    EXPECT_FALSE(m.Adjust(2, F::Volume, 1));  // no third ref yet
    // Every edit the model builds is one the Daisy's own check accepts.
    PresetEditOpMessage op;
    ASSERT_TRUE(m.Next(10, op));
    EXPECT_TRUE(IsValidPresetEditOp(op));
}

TEST(PresetEditModel, ARefusedEditFallsBackToTheDaisysPresetAndReportsTheReason) {
    auto m = Opened();
    ASSERT_TRUE(m.Adjust(0, F::KeyLo, 10));
    PresetEditOpMessage op;
    ASSERT_TRUE(m.Next(2, op));
    ASSERT_TRUE(m.Accept(Preset(2, 5, PRESET_TOO_MANY_KEYS)));
    EXPECT_EQ(m.Error(), PRESET_TOO_MANY_KEYS);
    EXPECT_EQ(m.Value(0, F::KeyLo), 0);  // back to what the Daisy holds
    EXPECT_FALSE(m.Dirty());
    EXPECT_TRUE(m.Ready());
    ASSERT_TRUE(m.Adjust(0, F::KeyLo, 1));  // the next edit clears the reason
    EXPECT_EQ(m.Error(), 0);
}

TEST(PresetEditModel, APresetChangedUnderUsDiscardsUnsentEdits) {
    auto m = Opened();
    ASSERT_TRUE(m.Adjust(0, F::Volume, -50));
    // A read answers with a newer revision: a Voice was removed elsewhere.
    m.Expect(5);
    auto changed = Preset(5, 9);
    changed.count = 1;
    ASSERT_TRUE(m.Accept(changed));
    EXPECT_EQ(m.Count(), 1);
    EXPECT_EQ(m.Value(0, F::Volume), 100);
    EXPECT_FALSE(m.Dirty());
    // And an emptied slot reads as gone.
    m.Expect(6);
    PresetEditSyncMessage gone;
    gone.request_id = 6;
    gone.slot = 6;
    gone.error = PRESET_EMPTY_SLOT;
    ASSERT_TRUE(m.Accept(gone));
    EXPECT_FALSE(m.Present());
    EXPECT_FALSE(m.Adjust(0, F::Volume, 1));
}

TEST(PresetEditModel, StructuralEditsWaitForAnIdleModelAndReloadTheRows) {
    auto m = Opened();
    PresetEditOpMessage op;
    ASSERT_TRUE(m.AddRef(2, 33, op));
    EXPECT_TRUE(IsValidPresetEditOp(op));
    EXPECT_EQ(op.op, PRESET_EDIT_SET_REF);
    EXPECT_EQ(op.index, 2);  // appended past the last ref
    EXPECT_EQ(op.ref.voice, 33);
    EXPECT_TRUE(m.Restructuring());
    EXPECT_FALSE(m.Adjust(0, F::Volume, 1));  // the row set is changing
    EXPECT_FALSE(m.RemoveRef(3, 0, op));      // one outstanding request at a time
    auto grown = Preset(2, 6);
    grown.count = 3;
    grown.refs[2].voice = 33;
    ASSERT_TRUE(m.Accept(grown));
    EXPECT_EQ(m.Count(), 3);
    EXPECT_FALSE(m.Restructuring());
    ASSERT_TRUE(m.RemoveRef(3, 1, op));
    EXPECT_EQ(op.op, PRESET_EDIT_REMOVE_REF);
    EXPECT_EQ(op.index, 1);
    EXPECT_TRUE(IsValidPresetEditOp(op));
    ASSERT_FALSE(m.ReplaceVoice(4, 0, 77, op));  // still waiting for the remove
    auto shrunk = Preset(3, 7);
    shrunk.count = 2;
    shrunk.refs[1].voice = 33;
    ASSERT_TRUE(m.Accept(shrunk));
    ASSERT_TRUE(m.ReplaceVoice(4, 0, 77, op));
    EXPECT_EQ(op.index, 0);
    EXPECT_EQ(op.ref.voice, 77);
    EXPECT_EQ(op.ref.key_hi, 127);  // ranges and gain stay as they were
}

TEST(PresetEditModel, AFullPresetTakesNoMoreRefs) {
    PresetEditModel m;
    m.Reset(6);
    PresetEditOpMessage op;
    ASSERT_TRUE(m.Get(1, op));
    auto full = Preset(1, 5);
    full.count = WaveX::kMaxPresetRefs;
    for (uint8_t i = 0; i < full.count; ++i)
        full.refs[i].voice = i;
    ASSERT_TRUE(m.Accept(full));
    EXPECT_FALSE(m.AddRef(2, 1, op));
    EXPECT_TRUE(m.RemoveRef(2, 7, op));
}

TEST(PresetEditModel, ALostReplyIsRecoveredByResettingAndReading) {
    auto m = Opened();
    ASSERT_TRUE(m.Adjust(0, F::Volume, -10));
    PresetEditOpMessage op;
    ASSERT_TRUE(m.Next(2, op));
    EXPECT_TRUE(m.Pending());
    m.SendFailed();  // the link refused the frame
    EXPECT_FALSE(m.Pending());
    ASSERT_TRUE(m.Next(3, op));  // the edit is still wanted
    EXPECT_EQ(op.revision, 5u);
}
