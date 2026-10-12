#include "ui/pad_sound_model.h"

#include <gtest/gtest.h>
using namespace WaveX::Protocol;
using wavex_ui::PadSoundModel;

TEST(PadSoundModel, RapidEditsSurviveOlderReadbackAndSerializeFields) {
    PadSoundModel model;
    model.Reset(2, 21, 15);
    model.Expect(1);
    VoicePadSoundSyncMessage state{1, 0, 2, 21, 6, 15, 1, 0, 0, 0, 23, 20000, 1, 50, 800};
    ASSERT_TRUE(model.Accept(state));
    ASSERT_TRUE(model.Set(0, 3000));
    VoicePadSoundOpMessage request;
    ASSERT_TRUE(model.Next(2, request));
    EXPECT_EQ(request.sample_id, 23);
    EXPECT_EQ(request.value, 3000);
    EXPECT_EQ(request.voice, 2);  // addresses the Voice slot, id and revision
    EXPECT_EQ(request.voice_id, 21u);
    EXPECT_EQ(request.revision, 6u);
    EXPECT_TRUE(IsValidPadSoundOp(request));
    ASSERT_TRUE(model.Set(0, 700));
    ASSERT_TRUE(model.Set(2, 200));
    model.Expect(3);
    state.request_id = 3;
    state.completed_request_id = 2;
    state.cutoff_hz = 3000;
    state.own = 1;
    ASSERT_TRUE(model.Accept(state));
    EXPECT_EQ(model.Value(0), 700);
    ASSERT_TRUE(model.Next(4, request));
    EXPECT_EQ(request.value, 700);
    EXPECT_EQ(request.op, PAD_SOUND_CUTOFF);
    state.request_id = 4;
    state.completed_request_id = 4;
    state.cutoff_hz = 700;
    ASSERT_TRUE(model.Accept(state));
    ASSERT_TRUE(model.Next(5, request));
    EXPECT_EQ(request.op, PAD_SOUND_DECAY);
    state.request_id = 5;
    state.completed_request_id = 5;
    state.decay_ms = 200;
    ASSERT_TRUE(model.Accept(state));
    EXPECT_TRUE(model.Ready());
    EXPECT_EQ(model.Value(0), 700);
    EXPECT_EQ(model.Value(2), 200);
}
TEST(PadSoundModel, WrongIdentityDoesNotUnlockPendingAndFailureRestoresReadback) {
    PadSoundModel model;
    model.Reset(0, 20, 0);
    model.Expect(1);
    VoicePadSoundSyncMessage s{1, 0, 0, 20, 6, 0, 1, 0, 0, 0, 10, 20000, 1, 50, 800};
    ASSERT_TRUE(model.Accept(s));
    ASSERT_TRUE(model.Set(1, 250));
    VoicePadSoundOpMessage request;
    ASSERT_TRUE(model.Next(2, request));
    s.request_id = 1;
    s.completed_request_id = 2;
    EXPECT_FALSE(model.Accept(s));
    s.request_id = 2;
    s.pad = 1;
    EXPECT_FALSE(model.Accept(s));
    EXPECT_TRUE(model.Pending());
    s.pad = 0;
    s.error = VOICE_ERROR_BUSY;
    ASSERT_TRUE(model.Accept(s));
    EXPECT_FALSE(model.Pending());
    EXPECT_EQ(model.Value(1), 1);
    EXPECT_EQ(model.Error(), VOICE_ERROR_BUSY);
}
TEST(PadSoundModel, InheritWaitsForAcknowledgementAndSelectionChangeDropsLocalEdits) {
    PadSoundModel model;
    model.Reset(0, 20, 0);
    model.Expect(1);
    VoicePadSoundSyncMessage s{1, 0, 0, 20, 6, 0, 1, 0, 0, 1, 10, 700, 1, 50, 800};
    ASSERT_TRUE(model.Accept(s));
    ASSERT_TRUE(model.Inherit());
    EXPECT_FALSE(model.Set(0, 900));
    VoicePadSoundOpMessage request;
    ASSERT_TRUE(model.Next(2, request));
    EXPECT_EQ(request.op, PAD_SOUND_INHERIT);
    s.request_id = 2;
    s.completed_request_id = 2;
    s.own = 0;
    s.cutoff_hz = 20000;
    ASSERT_TRUE(model.Accept(s));
    EXPECT_TRUE(model.Ready());
    ASSERT_TRUE(model.Set(0, 900));
    ASSERT_TRUE(model.Next(3, request));
    s.request_id = 3;
    s.sample_id = 99;
    ASSERT_TRUE(model.Accept(s));
    EXPECT_FALSE(model.Pending());
    EXPECT_EQ(model.Value(0), 20000);
    model.Reset(1, 21, 0);
    EXPECT_FALSE(model.Accept(s));
    EXPECT_FALSE(model.Valid());
}

TEST(PadSoundModel, AllocationFieldsReadSendAndRejectOutOfRangeReadback) {
    PadSoundModel model;
    model.Reset(1, 21, 4);
    model.Expect(1);
    VoicePadSoundSyncMessage s{1, 0, 1, 21, 6, 4, 1, 0, 0, 0, 10, 20000, 1, 50, 800, 2, 3, 1};
    ASSERT_TRUE(model.Accept(s));
    EXPECT_EQ(model.Value(4), 2);
    EXPECT_EQ(model.Value(5), 3);
    EXPECT_EQ(model.Value(6), 1);
    EXPECT_FALSE(model.Set(4, 9));
    EXPECT_FALSE(model.Set(6, 2));
    EXPECT_FALSE(model.Set(7, 0));
    ASSERT_TRUE(model.Set(5, 8));
    EXPECT_EQ(model.Value(5), 8);
    VoicePadSoundOpMessage request;
    ASSERT_TRUE(model.Next(2, request));
    EXPECT_EQ(request.op, PAD_SOUND_STEAL);
    EXPECT_EQ(request.value, 8);
    s.request_id = 2;
    s.completed_request_id = 2;
    s.steal_group = 8;
    ASSERT_TRUE(model.Accept(s));
    EXPECT_FALSE(model.Pending());
    model.Expect(3);
    s.request_id = 3;
    s.pad_limit = 9;
    EXPECT_FALSE(model.Accept(s));
    s.pad_limit = 0;
    s.protect = 2;
    EXPECT_FALSE(model.Accept(s));
}

TEST(PadSoundModel, ReadbackForAnotherVoiceOrReusedSlotIsRejected) {
    PadSoundModel model;
    model.Reset(9, 77, 3);  // an unassigned Voice: no Track involved
    model.Expect(1);
    VoicePadSoundSyncMessage s{1, 0, 9, 77, 4, 3, 1, 0, 0, 0, 10, 20000, 1, 50, 800};
    ASSERT_TRUE(model.Accept(s));
    s.voice_id = 78;  // the slot now holds a different Voice
    EXPECT_FALSE(model.Accept(s));
    s.voice_id = 77;
    s.voice = 8;
    EXPECT_FALSE(model.Accept(s));
    ASSERT_TRUE(model.Set(1, 250));
    VoicePadSoundOpMessage request;
    ASSERT_TRUE(model.Next(2, request));
    EXPECT_EQ(request.voice, 9);
    EXPECT_EQ(request.voice_id, 77u);
    EXPECT_EQ(request.revision, 4u);
}
