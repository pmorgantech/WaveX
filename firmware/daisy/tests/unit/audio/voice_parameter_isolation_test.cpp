#include <gtest/gtest.h>

#include "audio/track_live_updates.hpp"
#include "audio/voice_manager.hpp"
#include <array>
#include <cmath>
#include <memory>

namespace {
using namespace WaveX::AudioEngine;

class VoiceParameterIsolationTest : public ::testing::Test {
   protected:
    void SetUp() override {
        voices_.Init(48000);
        for (size_t i = 0; i < sample_.size(); ++i) {
            sample_[i] = (i / 3) % 2 ? 16000 : -16000;
        }
    }
    void Trigger(uint8_t track) {
        VoiceTriggerParams params;
        params.sample = sample_.data();
        params.sample_frames = static_cast<uint32_t>(sample_.size());
        params.track = track;
        params.note = static_cast<uint8_t>(60 + track);
        params.root_note = params.note;
        params.attack_s = 0;
        params.decay_s = 0;
        params.sustain_level = 1;
        voices_.Trigger(params);
    }
    void Pitch(uint8_t track, float semitones) {
        VoiceLiveParams params;
        params.track = track;
        params.pitch_semitones = semitones;
        voices_.ApplyLiveParams(PreparedVoiceLiveParams{params});
    }
    float RenderPeak() {
        voices_.Render(left_.data(), right_.data(), left_.size());
        float peak = 0;
        for (size_t i = 48; i < left_.size(); ++i) {
            peak = std::max(peak, std::fabs(left_[i]));
        }
        return peak;
    }
    static const ModSlot* Resolve(const void* context, uint8_t) {
        return static_cast<const ModSlot*>(context);
    }
    std::array<int16_t, 4096> sample_{};
    std::array<float, 64> left_{}, right_{};
    VoiceManager voices_;
};

TEST_F(VoiceParameterIsolationTest, NewNotesUseTheirOwnTracksPitch) {
    Pitch(0, 12);
    Trigger(1);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 1.0f);
    Trigger(0);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(1).increment, 2.0f);
    Pitch(1, -12);
    Trigger(0);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(2).increment, 2.0f);
}

TEST_F(VoiceParameterIsolationTest, PendingEditsForDifferentTracksBothReachSoundingVoices) {
    Trigger(0);
    Trigger(1);
    auto storage = std::make_unique<TrackLiveUpdates::Storage>();
    TrackLiveUpdates updates;
    updates.Init(*storage);
    VoiceLiveParams params;
    params.track = 0;
    params.pitch_semitones = 7;
    updates.Publish(params);
    params.pitch_semitones = 12;
    updates.Publish(params);
    params.track = 1;
    params.pitch_semitones = -12;
    updates.Publish(params);
    updates.ApplyTo(voices_);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 2.0f);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(1).increment, 0.5f);
    // An unchanged block must not reapply old values over callback state.
    Pitch(0, 0);
    updates.ApplyTo(voices_);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 1.0f);
}

// A stacked Preset plays several layers on one Track; a live edit addressed to
// (Track, layer) must move only the voice instances admitted from that layer.
TEST_F(VoiceParameterIsolationTest, LiveEditsAreKeyedByTrackAndLayer) {
    const auto trigger_layer = [&](uint8_t track, uint8_t layer, uint8_t note) {
        VoiceTriggerParams params;
        params.sample = sample_.data();
        params.sample_frames = static_cast<uint32_t>(sample_.size());
        params.track = track;
        params.layer = layer;
        params.note = note;
        params.root_note = note;
        params.attack_s = 0;
        params.decay_s = 0;
        params.sustain_level = 1;
        voices_.Trigger(params);
    };
    trigger_layer(2, 0, 60);
    trigger_layer(2, 1, 61);
    trigger_layer(2, 1, 62);
    trigger_layer(3, 1, 63);  // another Track's layer 1
    for (uint8_t i = 0; i < 4; ++i)
        ASSERT_EQ(voices_.GetVoiceInstance(i).layer, i == 0 ? 0 : 1);
    VoiceLiveParams params;
    params.track = 2;
    params.layer = 1;
    params.pitch_semitones = 12;
    voices_.ApplyLiveParams(PreparedVoiceLiveParams{params});
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 1.0f);  // Track 2, layer 0
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(1).increment, 2.0f);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(2).increment, 2.0f);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(3).increment, 1.0f);  // Track 3, layer 1
    // Layer 0xFF addresses every layer of the Track.
    params.layer = 0xFF;
    params.pitch_semitones = -12;
    voices_.ApplyLiveParams(PreparedVoiceLiveParams{params});
    for (uint8_t i = 0; i < 3; ++i)
        EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(i).increment, 0.5f) << int(i);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(3).increment, 1.0f);
}

TEST_F(VoiceParameterIsolationTest, PendingEditsForDifferentLayersOfOneTrackBothArrive) {
    const auto trigger_layer = [&](uint8_t layer) {
        VoiceTriggerParams params;
        params.sample = sample_.data();
        params.sample_frames = static_cast<uint32_t>(sample_.size());
        params.track = 4;
        params.layer = layer;
        params.note = 60;
        params.root_note = 60;
        params.attack_s = 0;
        params.decay_s = 0;
        params.sustain_level = 1;
        voices_.Trigger(params);
    };
    trigger_layer(0);
    trigger_layer(5);
    auto storage = std::make_unique<TrackLiveUpdates::Storage>();
    TrackLiveUpdates updates;
    updates.Init(*storage);
    VoiceLiveParams params;
    params.track = 4;
    params.layer = 0;
    params.pitch_semitones = 12;
    updates.Publish(params);
    params.layer = 5;
    params.pitch_semitones = -12;
    updates.Publish(params);  // must not replace layer 0's unconsumed update
    params.layer = 8;         // no such layer: ignored, never wraps onto another
    params.pitch_semitones = 7;
    updates.Publish(params);
    updates.ApplyTo(voices_);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 2.0f);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(1).increment, 0.5f);
    // Nothing is pending now; a second block must not reapply stale values.
    Pitch(4, 0);
    updates.ApplyTo(voices_);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 1.0f);
}

TEST_F(VoiceParameterIsolationTest, PublishingToEveryLayerReachesAllOfThem) {
    auto storage = std::make_unique<TrackLiveUpdates::Storage>();
    TrackLiveUpdates unattached;
    VoiceLiveParams params;
    params.track = 1;
    unattached.Publish(params);  // no storage yet: harmless
    unattached.ApplyTo(voices_);
    TrackLiveUpdates updates;
    updates.Init(*storage);
    for (uint8_t layer: {uint8_t{0}, uint8_t{3}, uint8_t{7}}) {
        VoiceTriggerParams t;
        t.sample = sample_.data();
        t.sample_frames = static_cast<uint32_t>(sample_.size());
        t.track = 1;
        t.layer = layer;
        t.note = 60;
        t.root_note = 60;
        voices_.Trigger(t);
    }
    params.pitch_semitones = 12;  // layer defaults to 0xFF: every layer
    updates.Publish(params);
    updates.ApplyTo(voices_);
    for (uint8_t i = 0; i < 3; ++i)
        EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(i).increment, 2.0f) << int(i);
}

TEST_F(VoiceParameterIsolationTest, PreparedUpdateOwnsMatchingSettingsAndPitch) {
    Trigger(0);
    Trigger(1);
    VoiceLiveParams params;
    params.track = 0;
    params.pitch_semitones = 12;
    params.pan = .25f;
    const PreparedVoiceLiveParams prepared{params};
    params.track = 1;
    params.pitch_semitones = -12;
    params.pan = .75f;
    voices_.ApplyLiveParams(prepared);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 2.f);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).pan, .25f);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(1).increment, 1.f);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(1).pan, .5f);
}

TEST_F(VoiceParameterIsolationTest, MailboxResetDiscardsStalePreparedPitch) {
    auto storage = std::make_unique<TrackLiveUpdates::Storage>();
    TrackLiveUpdates updates;
    updates.Init(*storage);
    VoiceLiveParams params;
    params.track = 0;
    params.pitch_semitones = 12;
    updates.Publish(params);
    updates.Init(*storage);
    updates.ApplyTo(voices_);
    Trigger(0);
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 1.f);
    // Default preparation must preserve unity and the broadcast convention.
    voices_.ApplyLiveParams(PreparedVoiceLiveParams{});
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 1.f);
}

TEST_F(VoiceParameterIsolationTest, ReturningPitchModulationToZeroRestoresTheBaseRate) {
    Trigger(0);
    ModSlot slots[kMaxModSlots]{};
    slots[0].source = SRC_MACRO_1;
    slots[0].dest = DEST_PITCH;
    slots[0].depth = 32767;
    const ModSlotResolver resolver{slots, &Resolve};
    ModSources global;
    global.macro[0] = 1;
    voices_.TickModulation(resolver, global, 64);
    RenderPeak();
    ASSERT_GT(voices_.GetVoiceInstance(0).increment, 1.0f);
    global.macro[0] = 0;
    voices_.TickModulation(resolver, global, 64);
    RenderPeak();
    EXPECT_FLOAT_EQ(voices_.GetVoiceInstance(0).increment, 1.0f);
}

TEST_F(VoiceParameterIsolationTest, RemovingCutoffModulationReopensTheFilter) {
    Trigger(0);
    const float open = RenderPeak();
    ModSlot slots[kMaxModSlots]{};
    slots[0].source = SRC_MACRO_1;
    slots[0].dest = DEST_CUTOFF;
    slots[0].depth = -32767;
    const ModSlotResolver resolver{slots, &Resolve};
    ModSources global;
    global.macro[0] = 1;
    voices_.TickModulation(resolver, global, 64);
    RenderPeak();
    const float closed = RenderPeak();
    ASSERT_LT(closed, open * 0.2f);
    slots[0] = ModSlot{};
    voices_.TickModulation(resolver, global, 64);
    RenderPeak();
    EXPECT_GT(RenderPeak(), closed * 4);
}
}  // namespace
