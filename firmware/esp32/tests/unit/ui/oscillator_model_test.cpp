#include "ui/oscillator_model.h"

#include <gtest/gtest.h>

#include <limits>
using namespace WaveX::Protocol;
using wavex_ui::OscillatorModel;
namespace {
VoiceOscSyncMessage snapshot() {
    VoiceOscSyncMessage s;
    s.request_id = 10;
    s.revision = 3;
    s.voice = 2;
    s.voice_id = 77;
    s.valid = 1;
    s.zones = 4;
    return s;
}
OscillatorModel model() {
    OscillatorModel m;
    m.Reset(2, 77);
    m.Expect(10);
    EXPECT_TRUE(m.Accept(snapshot()));
    return m;
}
}  // namespace
TEST(OscillatorModel, RejectsStaleIdentityAndInvalidSnapshot) {
    auto m = model();
    auto s = snapshot();
    s.request_id = 9;
    EXPECT_FALSE(m.Accept(s));
    s = snapshot();
    s.voice = 3;
    s.voice_id = 77;
    EXPECT_FALSE(m.Accept(s));
    s = snapshot();
    s.value.level = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(m.Accept(s));
    EXPECT_EQ(m.Snapshot().revision, 3u);
}
TEST(OscillatorModel, DraftSurvivesReadsButNotReplacement) {
    auto m = model();
    ASSERT_TRUE(m.Set(1, 17));
    auto s = snapshot();
    s.request_id = 11;
    m.Expect(11);
    ASSERT_TRUE(m.Accept(s));
    EXPECT_TRUE(m.Dirty());
    EXPECT_EQ(m.Value(1), 17);
    s.revision++;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Dirty());
    EXPECT_TRUE(m.Conflict());
    EXPECT_EQ(m.Value(1), 0);
}
TEST(OscillatorModel, AcknowledgementAndRejectionRestoreAuthoritativeValues) {
    auto m = model();
    ASSERT_TRUE(m.Set(0, 500));
    const auto request = m.Request(12, VOICE_OSC_SET);
    EXPECT_EQ(request.revision, 3u);
    EXPECT_FLOAT_EQ(request.value.level, .5f);
    m.MutationSent(12);
    EXPECT_FALSE(m.Ready());
    auto s = snapshot();
    s.request_id = s.completed_request_id = 12;
    s.revision++;
    s.value.level = .5f;
    EXPECT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Pending());
    EXPECT_FALSE(m.Dirty());
    EXPECT_FALSE(m.Conflict());
    EXPECT_EQ(m.Value(0), 500);
    m.Set(0, 250);
    m.MutationSent(13);
    s.request_id = s.completed_request_id = 13;
    s.error = VOICE_ERROR_BAD_FILE;
    EXPECT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Pending());
    EXPECT_EQ(m.Value(0), 500);
}
TEST(OscillatorModel, PreservesUntouchedFloatsAndFullStoredRanges) {
    auto m = model();
    auto s = snapshot();
    s.value.level = 63.12345f;
    s.revision++;
    ASSERT_TRUE(m.Accept(s));
    ASSERT_TRUE(m.Set(1, -128));
    ASSERT_TRUE(m.Set(2, 127));
    auto r = m.Request(12, VOICE_OSC_SET);
    EXPECT_FLOAT_EQ(r.value.level, s.value.level);
    EXPECT_EQ(r.value.coarse, -128);
    EXPECT_EQ(r.value.fine, 127);
    EXPECT_TRUE(IsValidVoiceOscOp(r));
    m.Revert();
    EXPECT_FALSE(m.Dirty());
    r = m.Request(13, VOICE_OSC_GET);
    EXPECT_EQ(r.playback, 0);
}

TEST(OscillatorModel, CoalescesFinalMotionIncludingReturningToOriginalValue) {
    auto m = model();
    ASSERT_TRUE(m.Set(0, 500));
    m.MutationSent(12);
    ASSERT_TRUE(m.Set(0, 0));
    auto s = snapshot();
    s.request_id = s.completed_request_id = 12;
    s.revision++;
    s.value.level = .5f;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_TRUE(m.Ready());
    EXPECT_TRUE(m.Dirty());
    EXPECT_EQ(m.Value(0), 0);
    m.MutationSent(13);
    s.request_id = s.completed_request_id = 13;
    s.revision++;
    s.value.level = 0;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Dirty());
    auto stale = s;
    stale.revision--;
    EXPECT_FALSE(m.Accept(stale));
}

TEST(OscillatorModel, MonoRoundTripAndUndoKeepAuthoritativeState) {
    auto m = model();
    EXPECT_EQ(m.Value(4), 0);
    ASSERT_TRUE(m.Set(4, 1));
    const auto request = m.Request(12, VOICE_OSC_SET);
    EXPECT_EQ(request.value.mono, 1);
    m.MutationSent(12);
    auto s = snapshot();
    s.request_id = s.completed_request_id = 12;
    s.revision++;
    s.value.mono = 1;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Dirty());
    ASSERT_TRUE(m.Set(4, 0));
    m.Revert();
    EXPECT_EQ(m.Value(4), 1);
    s.value.mono = 2;
    EXPECT_FALSE(m.Accept(s));
}

TEST(OscillatorModel, PlaybackHasIndependentNextNoteRequestAndValidatedReadback) {
    auto m = model();
    auto r = m.Request(11, VOICE_OSC_SET_PLAYBACK);
    EXPECT_EQ(r.playback, 1);
    EXPECT_TRUE(IsValidVoiceOscOp(r));
    m.MutationSent(11);
    auto s = snapshot();
    s.request_id = s.completed_request_id = 11;
    s.revision = 4;
    s.playback = 1;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Pending());
    EXPECT_FALSE(m.Dirty());
    EXPECT_EQ(m.Request(12, VOICE_OSC_SET_PLAYBACK).playback, 2);
    EXPECT_EQ(m.Request(12, VOICE_OSC_SET_PLAYBACK, 0).playback, 0);
    m.Expect(12);
    s.request_id = 12;
    s.playback = 2;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_EQ(m.Request(13, VOICE_OSC_SET_PLAYBACK).playback, 3);     // EII
    EXPECT_EQ(m.Request(13, VOICE_OSC_SET_PLAYBACK, 6).playback, 6);  // DSS-1 8-bit
    m.Expect(13);
    s.request_id = 13;
    s.playback = WaveX::Audio::Playback::Eii;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_EQ(m.Request(14, VOICE_OSC_SET_PLAYBACK).playback, 4);  // DSS-1 12-bit
    m.Expect(14);
    s.request_id = 14;
    s.playback = WaveX::Audio::Playback::Last;  // DSS-1 6-bit
    ASSERT_TRUE(m.Accept(s));
    EXPECT_EQ(m.Request(15, VOICE_OSC_SET_PLAYBACK).playback, 0);  // leaves DSS-1, wraps
    s.playback = WaveX::Audio::Playback::Last + 1;
    EXPECT_FALSE(m.Accept(s));
    EXPECT_EQ(m.Snapshot().playback, WaveX::Audio::Playback::Last);
}
// Stage 7a: the model addresses a Voice (slot + boot-scoped id), not a Track layer.
TEST(OscillatorModel, AddressesAnUnassignedVoiceAndRejectsAnotherId) {
    OscillatorModel m;
    m.Reset(9, 77);
    m.Expect(10);
    auto s = snapshot();
    s.voice = 9;
    s.voice_id = 78;
    EXPECT_FALSE(m.Accept(s));  // right slot, a different Voice
    s.voice_id = 77;
    ASSERT_TRUE(m.Accept(s));
    const auto request = m.Request(11, VOICE_OSC_GET);
    EXPECT_EQ(request.voice, 9);
    EXPECT_EQ(request.voice_id, 77u);
    EXPECT_EQ(request.revision, 3u);
    EXPECT_TRUE(IsValidVoiceOscOp(request));
}
