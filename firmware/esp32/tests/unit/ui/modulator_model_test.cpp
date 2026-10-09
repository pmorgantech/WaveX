
#include "ui/modulator_model.h"

#include <gtest/gtest.h>

#include <limits>
using namespace WaveX::Protocol;
using wavex_ui::ModulatorModel;
namespace {
VoiceModSyncMessage snapshot() {
    VoiceModSyncMessage s;
    s.voice = 3;
    s.voice_id = 77;
    s.request_id = 10;
    s.revision = 7;
    s.valid = 1;
    s.envelopes[2].attack_s = .123456f;
    s.slots[7].source = 16;
    s.slots[7].destination = 3;
    s.slots[7].depth = -12000;
    return s;
}
ModulatorModel model() {
    ModulatorModel m;
    m.Reset(3, 77);
    m.Expect(10);
    EXPECT_TRUE(m.Accept(snapshot()));
    return m;
}
}  // namespace
TEST(ModulatorModel, IdentityAndNonfiniteEnvelopeCannotReplaceState) {
    auto m = model();
    auto s = snapshot();
    s.request_id++;
    EXPECT_FALSE(m.Accept(s));
    s = snapshot();
    s.voice++;
    EXPECT_FALSE(m.Accept(s));
    s = snapshot();
    s.envelopes[2].sustain = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(m.Accept(s));
    EXPECT_EQ(m.Snapshot().revision, 7u);
}
TEST(ModulatorModel, DraftSurvivesPollingButExternalRevisionDiscardsIt) {
    auto m = model();
    ASSERT_TRUE(m.Select(true, 2));
    ASSERT_TRUE(m.Set(3, 600000));
    EXPECT_FALSE(m.Select(false, 7));
    auto r = m.Request(11);
    EXPECT_FLOAT_EQ(r.envelope.attack_s, .123456f);
    EXPECT_FLOAT_EQ(r.envelope.release_s, 600);
    EXPECT_TRUE(IsValidVoiceModOp(r));
    m.Expect(12);
    auto s = snapshot();
    s.request_id = 12;
    EXPECT_FALSE(m.Accept(s));
    EXPECT_TRUE(m.Dirty());
    s.revision++;
    EXPECT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Dirty());
    EXPECT_TRUE(m.Conflict());
}
TEST(ModulatorModel, PendingMutationRequiresRetainedCompletionAndRejectionUsesReadback) {
    auto m = model();
    ASSERT_TRUE(m.Select(false, 7));
    ASSERT_TRUE(m.Set(2, 32767));
    m.MutationSent(11);
    EXPECT_TRUE(m.Set(0, 3));
    EXPECT_FALSE(m.Select(true, 0));
    m.Expect(12);
    auto s = snapshot();
    s.request_id = 12;
    s.busy = 1;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_TRUE(m.Pending());
    s.busy = 0;
    s.completed_request_id = 11;
    s.error = VOICE_ERROR_BAD_FILE;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Pending());
    EXPECT_FALSE(m.Dirty());
    EXPECT_EQ(m.Value(2), -12000);
    ASSERT_TRUE(m.Set(2, -32767));
    auto r = m.Request(13);
    EXPECT_EQ(r.index, 7);
    EXPECT_EQ(r.op, VOICE_MOD_SET_SLOT);
    EXPECT_TRUE(IsValidVoiceModOp(r));
}
TEST(ModulatorModel, UnknownRoutesRemainReadableAndCanBeExplicitlyCleared) {
    auto m = model();
    auto s = snapshot();
    s.revision++;
    s.slots[7].source = 200;
    ASSERT_TRUE(m.Accept(s));
    ASSERT_TRUE(m.Select(true, 2));
    EXPECT_TRUE(m.Set(2, 450));
    EXPECT_TRUE(IsValidVoiceModOp(m.Request(11)));
    m.Revert();
    ASSERT_TRUE(m.Select(false, 7));
    EXPECT_EQ(m.Value(0), 200);
    EXPECT_FALSE(IsValidVoiceModOp(m.Request(12)));
    EXPECT_TRUE(m.Clear());
    EXPECT_TRUE(IsValidVoiceModOp(m.Request(13)));
    m.Revert();
    EXPECT_EQ(m.Value(0), 200);
}

TEST(ModulatorModel, LaterEnvelopeMotionSurvivesEarlierAcknowledgement) {
    auto m = model();
    ASSERT_TRUE(m.Select(true, 2));
    ASSERT_TRUE(m.Set(0, 250));
    m.MutationSent(11);
    ASSERT_TRUE(m.Set(0, 900));
    ASSERT_TRUE(m.Set(3, 700));
    auto s = snapshot();
    s.request_id = s.completed_request_id = 11;
    s.revision++;
    s.envelopes[2].attack_s = .25f;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_TRUE(m.Dirty());
    EXPECT_EQ(m.Value(0), 900);
    EXPECT_EQ(m.Value(3), 700);
    auto request = m.Request(12);
    EXPECT_EQ(request.revision, s.revision);
    m.MutationSent(12);
    s.request_id = s.completed_request_id = 12;
    s.revision++;
    s.envelopes[2] = request.envelope;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Dirty());
}

TEST(ModulatorModel, ResonanceDestinationPreviewsAndReadsBackWithFutureIdsRejected) {
    auto m = model();
    ASSERT_TRUE(m.Select(false, 7));
    ASSERT_TRUE(m.Set(1, VOICE_MOD_RESONANCE));
    EXPECT_FALSE(m.Set(1, VOICE_MOD_DEST_COUNT));
    auto r = m.Request(11);
    ASSERT_TRUE(IsValidVoiceModOp(r));
    EXPECT_EQ(r.slot.destination, VOICE_MOD_RESONANCE);
    m.MutationSent(11);
    auto s = snapshot();
    s.request_id = 11;
    s.completed_request_id = 11;
    s.revision++;
    s.slots[7] = r.slot;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Dirty());
    EXPECT_FALSE(m.Pending());
    EXPECT_EQ(m.Value(1), VOICE_MOD_RESONANCE);
}

TEST(ModulatorModel, OscillatorPitchDestinationPreviewsAndRetainsAuthoritativeReadback) {
    const auto destination = VOICE_MOD_OSC1_PITCH;
    auto m = model();
    ASSERT_TRUE(m.Select(false, 7));
    ASSERT_TRUE(m.Set(1, destination));
    EXPECT_FALSE(m.Set(1, VOICE_MOD_DEST_COUNT));
    auto request = m.Request(11);
    ASSERT_TRUE(IsValidVoiceModOp(request));
    EXPECT_EQ(request.slot.destination, destination);
    m.MutationSent(11);
    auto s = snapshot();
    s.request_id = s.completed_request_id = 11;
    s.revision++;
    s.slots[7] = request.slot;
    ASSERT_TRUE(m.Accept(s));
    EXPECT_FALSE(m.Dirty());
    EXPECT_FALSE(m.Pending());
    EXPECT_EQ(m.Value(1), destination);
}

TEST(ModulatorModel, RetiredDestinationIdsCannotBeSelected) {
    auto m = model();
    ASSERT_TRUE(m.Select(false, 7));
    EXPECT_FALSE(m.Set(1, 7));
    EXPECT_FALSE(m.Set(1, 8));
    EXPECT_TRUE(m.Set(1, VOICE_MOD_LFO1_RATE));
}
// Stage 7a: the model addresses a Voice (slot + boot-scoped id), not a Track layer.
TEST(ModulatorModel, AddressesAnUnassignedVoiceAndRejectsAnotherId) {
    ModulatorModel m;
    m.Reset(9, 77);
    m.Expect(10);
    auto s = snapshot();
    EXPECT_FALSE(m.Accept(s));  // another Voice's snapshot
    s.voice = 9;
    s.voice_id = 78;
    EXPECT_FALSE(m.Accept(s));  // right slot, reused by another Voice
    s.voice_id = 77;
    ASSERT_TRUE(m.Accept(s));
    const auto request = m.Request(11, true);
    EXPECT_EQ(request.voice, 9);
    EXPECT_EQ(request.voice_id, 77u);
    EXPECT_EQ(request.revision, 7u);
    EXPECT_TRUE(IsValidVoiceModOp(request));
}
