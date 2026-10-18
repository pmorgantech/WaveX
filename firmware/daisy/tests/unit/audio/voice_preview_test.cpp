#include "audio/voice_preview.hpp"

#include <gtest/gtest.h>

#include "audio/live_note_runtime.hpp"
#include "audio/voice_preview_target.hpp"
#include <memory>
using namespace WaveX::AudioEngine;
namespace {
class VoicePreviewTest : public ::testing::Test {
   protected:
    VoicePreview preview;
    VoicePreview::Payload payload;
    VoiceManager voices;
    int16_t pcm[256]{};
    void SetUp() override {
        voices.Init(48000);
        preview.Init(&payload);
        payload.keys.count = 1;
        payload.keys.keys[0].key_hi = 127;
        payload.keys.keys[0].vel_hi = 127;
        auto& p = payload.keys.zones[0];
        p.sample = pcm;
        p.sample_frames = 256;
        p.loop = true;
        p.loop_end = 256;
        p.track = VoicePreview::kOwner;
        p.one_shot = false;
    }
    void Start() {
        ASSERT_TRUE(preview.Publish(1));
        preview.BeginBlock(voices, 48);
    }
    bool Press(uint8_t note = 60, uint32_t serial = 1, uint8_t velocity = 100) {
        LiveNoteEvent event;
        event.id = {serial, 0, note};
        event.velocity = velocity;
        event.preview = preview.Token();
        return preview.Note(event, voices);
    }
};
}  // namespace
TEST_F(VoicePreviewTest, CancelNeedsAnAcknowledgedStopEvenBeforeFirstCallback) {
    ASSERT_TRUE(preview.Publish(1));
    preview.Detach();
    EXPECT_FALSE(preview.Detached());
    EXPECT_FALSE(preview.Publish(2));
    preview.BeginBlock(voices, 48);
    EXPECT_TRUE(preview.Detached());
    EXPECT_TRUE(preview.Publish(2));
}
TEST_F(VoicePreviewTest, IndependentOwnerAndExactLiveRelease) {
    Start();
    ASSERT_TRUE(Press());
    const auto& voice = voices.GetVoiceInstance(0);
    EXPECT_EQ(voice.track, VoicePreview::kOwner);
    EXPECT_TRUE(voice.preview);
    voices.ReleaseLive({1, 0, 61});
    EXPECT_FALSE(voice.envelope.IsReleasing());
    voices.ReleaseLive({1, 0, 60});
    EXPECT_TRUE(voice.envelope.IsReleasing());
}
TEST_F(VoicePreviewTest, DetachKillsTailsAndOldQueuedPressCannotResurrect) {
    Start();
    ASSERT_TRUE(Press());
    const uint32_t old = preview.Token();
    preview.Detach();
    preview.BeginBlock(voices, 48);
    EXPECT_EQ(voices.ActiveChannelCount(), 0);
    ASSERT_TRUE(preview.Publish(2));
    preview.BeginBlock(voices, 48);
    LiveNoteEvent event{{1, 0, 60}, 1, 0, 100, old};
    EXPECT_FALSE(preview.Note(event, voices));
}
TEST_F(VoicePreviewTest, CallbackLeaseStopsEvenWhenForegroundCannotPump) {
    Start();
    ASSERT_TRUE(Press());
    for (int i = 0; i < 1500; ++i)
        preview.BeginBlock(voices, 48);
    EXPECT_EQ(voices.ActiveChannelCount(), 0);
    EXPECT_FALSE(Press());
    EXPECT_FALSE(preview.Detached());  // PCM still retained until explicit stop acknowledgement
    preview.Detach();
    preview.BeginBlock(voices, 48);
    EXPECT_TRUE(preview.Detached());
}
TEST_F(VoicePreviewTest, RenewalKeepsSessionAndAuditionHasBoundedGate) {
    payload.keys.keys[0].vel_lo = 80;
    payload.keys.keys[0].vel_hi = 90;
    payload.audition_velocity = 90;
    Start();
    preview.Audition();
    preview.BeginBlock(voices, 48);
    ASSERT_EQ(voices.ActiveChannelCount(), 1);
    for (int i = 0; i < 301; ++i)
        preview.BeginBlock(voices, 48);
    EXPECT_TRUE(voices.GetVoiceInstance(0).envelope.IsReleasing());
    for (int i = 0; i < 2000; ++i) {
        if (i % 200 == 0)
            preview.Renew();
        preview.BeginBlock(voices, 48);
    }
    EXPECT_TRUE(Press(65, 1, 90));
}
TEST_F(VoicePreviewTest, CannotStealTracksWhenChannelBudgetIsFull) {
    auto normal = payload.keys.zones[0];
    normal.track = 15;
    for (int i = 0; i < WAVEX_AUDIO_CHANNEL_BUDGET; ++i)
        ASSERT_NE(voices.TriggerGroup(&normal, 1), 0u);
    Start();
    EXPECT_FALSE(Press());
    EXPECT_EQ(voices.ActiveChannelCount(), WAVEX_AUDIO_CHANNEL_BUDGET);
    preview.Detach();
    preview.BeginBlock(voices, 48);
    EXPECT_EQ(voices.ActiveChannelCount(), WAVEX_AUDIO_CHANNEL_BUDGET);
}
TEST_F(VoicePreviewTest, FullVoiceModulationIsAvailableOnlyDuringSession) {
    EXPECT_EQ(preview.Mods(), nullptr);
    Start();
    EXPECT_EQ(preview.Mods(), payload.mods);
    preview.Detach();
    preview.BeginBlock(voices, 48);
    EXPECT_EQ(preview.Mods(), nullptr);
}

TEST_F(VoicePreviewTest, MonoPreviewReturnsToOlderHeldKey) {
    payload.policy.mode = Allocation::PlayMode::Mono;
    Start();
    ASSERT_TRUE(Press(60, 1));
    ASSERT_TRUE(Press(64, 1));
    LiveNoteEvent release{{1, 0, 64}, 0, 0, 0, 0};
    preview.Note(release, voices);
    voices.ReleaseLive(release.id);
    EXPECT_TRUE(preview.FinishBlock(voices, [](LiveNoteId) { return false; }));
    EXPECT_EQ(voices.ActiveChannelCount(), 1);
    EXPECT_EQ(voices.GetVoiceInstance(0).note, 60);
}

TEST(VoicePreviewTarget, UsePreservesUnsavedRefFieldsAndRejectsChangedIdentities) {
    auto voices = std::make_unique<VoicePool>();
    auto presets = std::make_unique<PresetPool>();
    auto* voice = voices->CreateAt(17);
    auto* preset = presets->CreateAt(9);
    preset->preset.count = 2;
    auto& ref = preset->preset.refs[1];
    ref.voice = 4;
    ref.key_lo = 21;
    ref.key_hi = 98;
    ref.volume = 0.37f;
    ref.pan = -0.4f;
    ref.coarse_tune = -7;
    ref.fine_tune = 13;
    PresetPool::Changed(*preset);
    WaveX::Protocol::VoicePreviewOpMessage selected;
    selected.voice = 17;
    selected.voice_id = voice->id;
    selected.voice_revision = voice->revision;
    selected.preset = 9;
    selected.preset_id = preset->id;
    selected.preset_revision = preset->revision;
    selected.index = 1;
    WaveX::Protocol::PresetEditOpMessage edit;
    ASSERT_TRUE(PrepareVoicePreviewUse(selected, voices.get(), presets.get(), 33, edit));
    EXPECT_EQ(edit.ref.voice, 17);
    EXPECT_EQ(edit.ref.key_lo, 21);
    EXPECT_EQ(edit.ref.key_hi, 98);
    EXPECT_FLOAT_EQ(edit.ref.volume, ref.volume);
    EXPECT_FLOAT_EQ(edit.ref.pan, ref.pan);
    EXPECT_EQ(edit.ref.coarse_tune, -7);
    EXPECT_EQ(edit.ref.fine_tune, 13);
    EXPECT_EQ(ref.voice, 4);  // preparing preview/Use has not changed the working copy
    ++voice->revision;
    EXPECT_FALSE(PrepareVoicePreviewUse(selected, voices.get(), presets.get(), 34, edit));
    --voice->revision;
    ++preset->revision;
    EXPECT_FALSE(PrepareVoicePreviewUse(selected, voices.get(), presets.get(), 34, edit));
    --preset->revision;
    selected.index = 2;
    ASSERT_TRUE(PrepareVoicePreviewUse(selected, voices.get(), presets.get(), 34, edit));
    EXPECT_EQ(edit.ref.key_lo, 0);
    EXPECT_EQ(edit.ref.key_hi, 127);
    EXPECT_FLOAT_EQ(edit.ref.volume, 1.0f);
    selected.index = 3;
    EXPECT_FALSE(PrepareVoicePreviewUse(selected, voices.get(), presets.get(), 34, edit));
    selected.index = 1;
    voices->Remove(voice->id);
    voices->CreateAt(17);
    EXPECT_FALSE(PrepareVoicePreviewUse(selected, voices.get(), presets.get(), 34, edit));
}
