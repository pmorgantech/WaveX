#include "audio/mixer_control_handoff.hpp"

#include <gtest/gtest.h>

#include "audio/master_gain.hpp"

namespace {
using namespace WaveX;
using namespace WaveX::Protocol;

class MixerControlHandoffTest : public ::testing::Test {
   protected:
    void SetUp() override {
        handoff_.Init();
        mixer_.Reset();
        mixer_.SetSampleRate(48000);
    }
    void Update(uint8_t op, uint8_t track, uint16_t value) {
        MixOpMessage message{};
        message.op = op;
        message.track = track;
        message.value = value;
        handoff_.Update(message);
    }
    AudioEngine::MixerControlHandoff handoff_;
    Mix::TrackMixer mixer_;
};

TEST_F(MixerControlHandoffTest, MainEditsAreInvisibleUntilCallbackAppliesTheCompleteTable) {
    Update(MIX_OP_SET_MUTE_MASK, 0, 0xfffe);
    Update(MIX_OP_SET_GAIN, 3, Mix::GainDbToWire(-6));
    Update(MIX_OP_SET_PAN, 7, Mix::PanToWire(-1));
    for (uint8_t track = 0; track < Mix::kNumTracks; ++track) {
        EXPECT_FALSE(mixer_.Track(track).mute);
    }
    EXPECT_FLOAT_EQ(mixer_.Track(3).gain, 1);
    EXPECT_FLOAT_EQ(mixer_.PanOffsetFor(7), 0);
    handoff_.ApplyTo(mixer_);
    for (uint8_t track = 0; track < Mix::kNumTracks; ++track) {
        EXPECT_EQ(mixer_.Track(track).mute, track != 0);
    }
    EXPECT_FLOAT_EQ(mixer_.Track(3).gain, Mix::DbToLinear(-6));
    EXPECT_FLOAT_EQ(mixer_.PanOffsetFor(7), -1);
}

TEST_F(MixerControlHandoffTest, LaterControlsPreserveTheCallbacksInProgressMuteRamp) {
    Update(MIX_OP_SET_MUTE, 0, 1);
    handoff_.ApplyTo(mixer_);
    mixer_.Tick(48);
    ASSERT_NEAR(mixer_.GainFor(0), 0.8f, 0.0001f);
    Update(MIX_OP_SET_PAN, 1, Mix::PanToWire(1));
    handoff_.ApplyTo(mixer_);
    EXPECT_NEAR(mixer_.GainFor(0), 0.8f, 0.0001f);
    mixer_.Tick(48);
    EXPECT_NEAR(mixer_.GainFor(0), 0.6f, 0.0001f);
    Update(MIX_OP_SET_MUTE_MASK, 0, 0);
    handoff_.ApplyTo(mixer_);
    mixer_.Tick(48);
    EXPECT_NEAR(mixer_.GainFor(0), 0.8f, 0.0001f);
}

TEST_F(MixerControlHandoffTest, InvalidTrackDoesNotReplacePendingValidControls) {
    Update(MIX_OP_SET_MUTE, 15, 1);
    Update(MIX_OP_SET_GAIN, 16, 0);
    Update(MIX_OP_SET_MUTE, 255, 0);
    handoff_.ApplyTo(mixer_);
    EXPECT_TRUE(mixer_.Track(15).mute);
    EXPECT_FLOAT_EQ(mixer_.Track(0).gain, 1);
}
TEST_F(MixerControlHandoffTest, ReadbackUsesAcceptedTargetsAndPreservesTrackIdentity) {
    auto state = handoff_.Read({17, 15});
    ASSERT_TRUE(IsValidMixState(state));
    EXPECT_EQ(state.gain, 6000);
    EXPECT_EQ(state.pan, 32768);
    EXPECT_EQ(state.request_id, 17);
    EXPECT_EQ(state.track, 15);
    for (uint16_t pan: {0, 32767, 32768, 65535}) {
        Update(MIX_OP_SET_PAN, 15, pan);
        EXPECT_EQ(handoff_.Read({18, 15}).pan, pan);
    }
    Update(MIX_OP_SET_GAIN, 15, 5400);
    Update(MIX_OP_SET_MUTE, 15, 1);
    state = handoff_.Read({19, 15});
    EXPECT_EQ(state.gain, 5400);
    EXPECT_EQ(state.mute, 1);
    EXPECT_EQ(handoff_.Read({20, 0}).gain, 6000);
    // Reading main-loop targets does not prematurely mutate the audio state.
    EXPECT_FLOAT_EQ(mixer_.Track(15).gain, 1);
    handoff_.ApplyTo(mixer_);
    EXPECT_FLOAT_EQ(mixer_.Track(15).gain, Mix::DbToLinear(-6));
    EXPECT_FALSE(handoff_.Read({0, 0}).valid);
    EXPECT_FALSE(handoff_.Read({1, 16}).valid);
}

TEST_F(MixerControlHandoffTest, SoloPreservesUserMutesAndEditsMadeWhileSoloed) {
    Update(MIX_OP_SET_MUTE, 2, 1);
    Update(MIX_OP_SET_SOLO_MASK, 0, 1);
    handoff_.ApplyTo(mixer_);
    EXPECT_FALSE(mixer_.Track(0).mute);
    EXPECT_TRUE(mixer_.Track(1).mute);
    EXPECT_TRUE(mixer_.Track(2).mute);
    EXPECT_FALSE(handoff_.Read({1, 1}).mute);
    EXPECT_TRUE(handoff_.Read({2, 2}).mute);
    Update(MIX_OP_SET_MUTE, 2, 0);
    Update(MIX_OP_SET_MUTE, 3, 1);
    Update(MIX_OP_SET_SOLO_MASK, 0, 0);
    handoff_.ApplyTo(mixer_);
    for (uint8_t track = 0; track < Mix::kNumTracks; ++track)
        EXPECT_EQ(mixer_.Track(track).mute, track == 3);
}
TEST_F(MixerControlHandoffTest, SoloSwitchAndClearAreAtomicAndKeepManualMutePriority) {
    Update(MIX_OP_SET_MUTE, 15, 1);
    Update(MIX_OP_SET_SOLO_MASK, 0, 0x8001);
    handoff_.ApplyTo(mixer_);
    EXPECT_FALSE(mixer_.Track(0).mute);
    EXPECT_TRUE(mixer_.Track(1).mute);
    EXPECT_TRUE(mixer_.Track(15).mute);
    Update(MIX_OP_SET_SOLO_MASK, 0, 2);
    EXPECT_FALSE(mixer_.Track(0).mute);
    handoff_.ApplyTo(mixer_);
    EXPECT_TRUE(mixer_.Track(0).mute);
    EXPECT_FALSE(mixer_.Track(1).mute);
    Update(MIX_OP_SET_SOLO_MASK, 0, 0);
    handoff_.ApplyTo(mixer_);
    EXPECT_FALSE(mixer_.Track(0).mute);
    EXPECT_TRUE(mixer_.Track(15).mute);
}

}  // namespace

TEST(MasterGainTest, RampsBothDirectionsAndRetargetsFromCurrentGain) {
    WaveX::AudioEngine::MasterGain gain;
    gain.Init(48000);
    EXPECT_FLOAT_EQ(gain.Next(), 1);
    gain.SetTarget(0);
    for (int i = 0; i < 120; ++i) {
        gain.SetTarget(0);  // block refresh never restarts an unchanged ramp
        EXPECT_NEAR(gain.Next(), 1.0f - (i + 1) / 240.0f, 0.00001f);
    }
    gain.SetTarget(2);
    for (int i = 0; i < 240; ++i)
        EXPECT_NEAR(gain.Next(), 0.5f + (i + 1) * 1.5f / 240, 0.00002f);
    EXPECT_FLOAT_EQ(gain.Next(), 2);
    gain.SetTarget(0);
    for (int i = 0; i < 240; ++i)
        gain.Next();
    EXPECT_FLOAT_EQ(gain.Next(), 0);
}
TEST(MixerMasterTest, ReadbackAndCallbackShareOneTarget) {
    WaveX::AudioEngine::MixerControlHandoff handoff;
    WaveX::Mix::TrackMixer mixer;
    handoff.Init();
    for (uint16_t value: {0, 5400, 6000, 6600}) {
        handoff.Update({MIX_OP_SET_MASTER, 0, value});
        auto state = handoff.Read({42, MIX_MASTER_TRACK});
        ASSERT_TRUE(IsValidMixState(state));
        EXPECT_EQ(state.gain, value);
        handoff.ApplyTo(mixer);
        EXPECT_FLOAT_EQ(mixer.MasterGain(),
                        WaveX::Mix::DbToLinear(WaveX::Mix::WireToGainDb(value)));
    }
}

#include "sequencer/sequencer_scheduler.hpp"
namespace {
class SceneRecallTest : public MixerControlHandoffTest {
   protected:
    void SetUp() override {
        MixerControlHandoffTest::SetUp();
        clock_.Init(48000, 48);
        clock_.SetPattern(&pattern_);
        clock_.SetTempo(120);
        for (auto& t: scene_) {
            t.gain = 0.25f;
            t.pan_offset = -0.5f;
        }
        scene_[15].mute = true;
    }
    void Block() {
        handoff_.ApplyTo(mixer_);
        handoff_.ApplyRecall(mixer_, clock_);
        mixer_.Tick(48);
        Sequencer::TriggerEvent events[Sequencer::kMaxEventsPerTick];
        clock_.Process(events, Sequencer::kMaxEventsPerTick);
    }
    Mix::TrackMix scene_[Mix::kNumTracks];
    Sequencer::Pattern pattern_;
    Sequencer::SequencerScheduler clock_;
};
TEST_F(SceneRecallTest, StoppedRecallIsAtomicPreservesMasterSoloAndAcknowledgesTargets) {
    Update(MIX_OP_SET_MASTER, 0, 5400);
    Update(MIX_OP_SET_SOLO_MASK, 0, 3);
    ASSERT_TRUE(handoff_.BeginRecall(scene_));
    EXPECT_FALSE(handoff_.BeginRecall(scene_));
    EXPECT_FALSE(handoff_.Read({1, 0}).valid);
    Update(MIX_OP_SET_GAIN, 0, 6600);  // a competing edit waits for the recall
    Block();
    for (uint8_t t = 0; t < 16; ++t) {
        EXPECT_FLOAT_EQ(mixer_.Track(t).gain, 0.25f);
        EXPECT_EQ(mixer_.Track(t).mute, t >= 2);
    }
    EXPECT_FLOAT_EQ(mixer_.MasterGain(), Mix::DbToLinear(-6));
    EXPECT_NEAR(mixer_.GainFor(0), 0.85f, 0.00001f);
    EXPECT_NEAR(mixer_.PanOffsetFor(0), -0.1f, 0.00001f);
    EXPECT_FLOAT_EQ(handoff_.Pending().tracks[0].gain, 1);
    bool applied = false;
    ASSERT_TRUE(handoff_.FinishRecall(applied));
    EXPECT_TRUE(applied);
    EXPECT_FLOAT_EQ(handoff_.Pending().tracks[0].gain, 0.25f);
    EXPECT_FALSE(handoff_.Pending().tracks[2].mute);  // solo is not stored as user mute
    EXPECT_TRUE(handoff_.Pending().tracks[15].mute);
    EXPECT_EQ(handoff_.Pending().solo_mask, 3);
    for (unsigned i = 0; i < 4; ++i)
        Block();
    EXPECT_FLOAT_EQ(mixer_.GainFor(0), 0.25f);
    EXPECT_FLOAT_EQ(mixer_.PanOffsetFor(0), -0.5f);
    Block();  // existing floating-point mute slew can settle on the sixth block
    EXPECT_TRUE(mixer_.Settled());
    EXPECT_FALSE(handoff_.FinishRecall(applied));
    const auto revision = handoff_.Revision();
    handoff_.ApplyDeferredEdits();
    EXPECT_GT(handoff_.Revision(), revision);
    EXPECT_FLOAT_EQ(handoff_.Pending().tracks[0].gain, Mix::DbToLinear(Mix::WireToGainDb(6600)));
    EXPECT_FLOAT_EQ(handoff_.Pending().tracks[1].gain, 0.25f);
    Block();
    EXPECT_FLOAT_EQ(mixer_.Track(0).gain, Mix::DbToLinear(Mix::WireToGainDb(6600)));
}
TEST_F(SceneRecallTest, EditsDuringAPlayingRecallAreAppliedAfterItInOrder) {
    clock_.Start();
    Block();
    ASSERT_TRUE(handoff_.BeginRecall(scene_));
    Block();
    Update(MIX_OP_SET_MUTE, 5, 1);
    Update(MIX_OP_SET_MUTE_MASK, 0, 0x0001);  // later mask overrides the single mute
    Update(MIX_OP_SET_MUTE, 9, 1);
    Update(MIX_OP_SET_SOLO_MASK, 0, 0x0004);
    Update(MIX_OP_SET_GAIN, 99, 6600);  // invalid Track: ignored
    handoff_.ApplyDeferredEdits();      // not yet: the recall is still waiting
    EXPECT_FALSE(handoff_.Pending().tracks[0].mute);
    clock_.Stop();
    Block();
    bool applied = true;
    ASSERT_TRUE(handoff_.FinishRecall(applied));
    EXPECT_FALSE(applied);
    handoff_.ApplyDeferredEdits();
    for (uint8_t t = 0; t < 16; ++t)
        EXPECT_EQ(handoff_.Pending().tracks[t].mute, t == 0 || t == 9) << int(t);
    EXPECT_EQ(handoff_.Pending().solo_mask, 4);
    EXPECT_FLOAT_EQ(handoff_.Pending().tracks[0].gain, 1);
    const auto revision = handoff_.Revision();
    handoff_.ApplyDeferredEdits();  // consumed once
    EXPECT_EQ(handoff_.Revision(), revision);
}
TEST_F(SceneRecallTest, PlayingRecallWaitsForBarAndTracksTempoWithoutEarlyApplication) {
    clock_.SetTempo(137);
    clock_.Start();
    for (unsigned i = 0; i < 31; ++i)
        Block();
    ASSERT_TRUE(handoff_.BeginRecall(scene_));
    Block();
    for (unsigned i = 0; i < 100; ++i)
        Block();
    clock_.SetTempo(93);
    const auto frame = clock_.FrameAtTick(4 * Sequencer::kInternalPpqn);
    while (clock_.CurrentFrame() < frame) {
        Block();
        EXPECT_FLOAT_EQ(mixer_.Track(0).gain, 1);
    }
    EXPECT_LT(clock_.CurrentFrame() - frame, 48u);
    Block();
    EXPECT_FLOAT_EQ(mixer_.Track(0).gain, 0.25f);
    bool applied = false;
    ASSERT_TRUE(handoff_.FinishRecall(applied));
    EXPECT_TRUE(applied);
}
TEST_F(SceneRecallTest, StopAndSeekCancelQueuedRecallWithoutChangingTheMix) {
    for (bool seek: {false, true}) {
        clock_.Start();
        ASSERT_TRUE(handoff_.BeginRecall(scene_));
        Block();
        if (seek)
            clock_.Seek(768);
        else
            clock_.Stop();
        Block();
        bool applied = true;
        ASSERT_TRUE(handoff_.FinishRecall(applied));
        EXPECT_FALSE(applied);
        EXPECT_FLOAT_EQ(mixer_.Track(0).gain, 1);
        EXPECT_FLOAT_EQ(handoff_.Pending().tracks[0].gain, 1);
    }
}
TEST_F(SceneRecallTest, RetargetedRecallRampsFromCurrentValuesAndLiveEditsWinAfterAck) {
    ASSERT_TRUE(handoff_.BeginRecall(scene_));
    Block();
    bool applied;
    ASSERT_TRUE(handoff_.FinishRecall(applied));
    for (auto& t: scene_) {
        t.gain = 1.5f;
        t.pan_offset = 0.5f;
    }
    ASSERT_TRUE(handoff_.BeginRecall(scene_));
    Block();
    EXPECT_NEAR(mixer_.GainFor(0), 0.98f, 0.00001f);
    EXPECT_NEAR(mixer_.PanOffsetFor(0), 0.02f, 0.00001f);
    ASSERT_TRUE(handoff_.FinishRecall(applied));
    Update(MIX_OP_SET_GAIN, 0, 6000);
    Block();
    EXPECT_FLOAT_EQ(mixer_.GainFor(0), 1);
    for (unsigned i = 0; i < 6; ++i)
        Block();
    EXPECT_FLOAT_EQ(mixer_.GainFor(0), 1);
    EXPECT_FLOAT_EQ(mixer_.GainFor(1), 1.5f);
}
}  // namespace
