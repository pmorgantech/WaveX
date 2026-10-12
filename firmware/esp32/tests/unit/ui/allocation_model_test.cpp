#include "ui/allocation_model.h"

#include <gtest/gtest.h>
using namespace WaveX::Protocol;
using wavex_ui::AllocationModel;
TEST(AllocationModel, CorrelatesReadsEditsAndRetainedCompletions) {
    AllocationModel m;
    m.Reset(ALLOC_TRACK, 3, 0, 0);
    m.Expect(9);
    AllocationSyncMessage state;
    state.request_id = 9;
    state.track = 3;
    state.scope = ALLOC_TRACK;
    state.valid = 1;
    state.revision = 2;
    ASSERT_TRUE(m.Accept(state));
    ASSERT_TRUE(m.Ready());
    AllocationOpMessage request;
    ASSERT_TRUE(m.Begin(10, ALLOC_SET, {}, false, request));
    EXPECT_FALSE(m.Ready());
    EXPECT_EQ(request.revision, 2u);
    m.Expect(11);
    state.request_id = 11;
    ASSERT_TRUE(m.Accept(state));
    EXPECT_TRUE(m.Pending());
    m.Expect(12);
    state.request_id = 12;
    state.revision = 3;
    state.completed_request_id = 10;
    ASSERT_TRUE(m.Accept(state));
    EXPECT_FALSE(m.Pending());
    EXPECT_TRUE(m.Ready());
    state.request_id = 10;
    state.revision = 2;
    EXPECT_FALSE(m.Accept(state));
}
TEST(AllocationModel, RejectsOtherScopeTrackMalformedAndStaleSnapshots) {
    AllocationModel m;
    m.Reset(ALLOC_SOUND, 0, 1, 40);
    m.Expect(8);
    AllocationSyncMessage s;
    s.request_id = 8;
    s.voice = 1;
    s.voice_id = 40;
    s.valid = 1;
    s.revision = 5;
    auto bad = s;
    bad.scope = ALLOC_TRACK;
    EXPECT_FALSE(m.Accept(bad));
    bad = s;
    bad.voice = 2;
    EXPECT_FALSE(m.Accept(bad));
    bad = s;
    bad.voice_id = 41;
    EXPECT_FALSE(m.Accept(bad));
    bad = s;
    bad.sound.limit = 9;
    EXPECT_FALSE(m.Accept(bad));
    ASSERT_TRUE(m.Accept(s));
    m.Expect(9);
    s.request_id = 9;
    s.revision = 4;
    EXPECT_FALSE(m.Accept(s));
    m.Reset(ALLOC_SOUND, 0, 2, 40);
    EXPECT_FALSE(m.Accept(s));
    EXPECT_FALSE(m.Ready());
}
TEST(AllocationModel, EffectivePolicyRespectsInheritanceAndCannotInheritAtSoundScope) {
    AllocationModel m;
    m.Reset(ALLOC_TRACK, 0, 0, 0);
    m.Expect(1);
    AllocationSyncMessage s;
    s.request_id = 1;
    s.scope = ALLOC_TRACK;
    s.valid = 1;
    s.revision = 1;
    s.sound.mode = WaveX::Allocation::PlayMode::Mono;
    s.track_policy.limit = 3;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_EQ(m.Effective(), s.sound);
    m.Expect(2);
    s.request_id = 2;
    s.inherited = 0;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_EQ(m.Effective(), s.track_policy);
    m.Reset(ALLOC_SOUND, 0, 5, 50);
    m.Expect(3);
    s.request_id = 3;
    s.scope = ALLOC_SOUND;
    s.voice = 5;
    s.voice_id = 50;
    ASSERT_TRUE(m.Accept(s));
    AllocationOpMessage out;
    EXPECT_FALSE(m.Begin(4, ALLOC_SET, {}, true, out));
}
// Stage 7a: Sound scope addresses a Voice (an unassigned one included), Track scope a Track.
TEST(AllocationModel, SoundScopeAddressesTheVoiceAndTrackScopeTheTrack) {
    AllocationModel m;
    m.Reset(ALLOC_SOUND, 6, 9, 77);  // the Track is ignored at Sound scope
    m.Expect(8);
    AllocationSyncMessage state;
    state.request_id = 8;
    state.scope = ALLOC_SOUND;
    state.valid = 1;
    state.revision = 2;
    state.voice = 9;
    state.voice_id = 78;
    EXPECT_FALSE(m.Accept(state));  // right slot, another Voice's id
    state.voice_id = 77;
    ASSERT_TRUE(m.Accept(state));
    AllocationOpMessage request;
    ASSERT_TRUE(m.Begin(9, ALLOC_SET, {}, false, request));
    EXPECT_EQ(request.voice, 9);
    EXPECT_EQ(request.voice_id, 77u);
    EXPECT_EQ(request.track, 0);
    EXPECT_EQ(request.revision, 2u);

    m.Reset(ALLOC_TRACK, 6, 9, 77);  // the Voice is ignored at Track scope
    m.Expect(10);
    state = {};
    state.request_id = 10;
    state.scope = ALLOC_TRACK;
    state.valid = 1;
    state.revision = 3;
    state.track = 6;
    ASSERT_TRUE(m.Accept(state));
    ASSERT_TRUE(m.Begin(11, ALLOC_SET, {}, false, request));
    EXPECT_EQ(request.track, 6);
    EXPECT_EQ(request.voice, 0);
    EXPECT_EQ(request.voice_id, 0u);
}
