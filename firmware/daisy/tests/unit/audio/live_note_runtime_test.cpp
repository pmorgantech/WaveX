#include "audio/live_note_runtime.hpp"

#include <gtest/gtest.h>

#include "preset_test_support.hpp"

using namespace WaveX::AudioEngine;
namespace {
class LiveNotes : public ::testing::Test {
   protected:
    LiveNoteRuntime notes;
    LiveNoteProducerState producer;
    VoiceManager voices;
    SequencerVoiceMap map;
    int16_t pcm[256]{};
    void SetUp() override {
        notes.Init(producer);
        voices.Init(48000);
        Prepare(1);
    }
    void Prepare(uint8_t layers, bool one_shot = false) {
        Voice voice;
        voice.origin = VoiceOrigin::Built;
        for (uint8_t i = 0; i < layers; ++i) {
            auto& zone = voice.osc.zones[i];
            zone.in_use = true;
            zone.sample_id = 1;
            zone.key_lo = 0;
            zone.key_hi = 127;
        }
        SampleResolver resolver{this, [](const void* ctx, uint16_t) {
                                    SampleRef ref;
                                    ref.data = static_cast<const LiveNotes*>(ctx)->pcm;
                                    ref.frames = 256;
                                    return ref;
                                }};
        for (uint8_t track = 0; track < 16; ++track) {
            TestSupport::PrepareOneRef(map, track, voice, resolver);
            for (auto& zone: map.tracks[track].zones)
                zone.one_shot = one_shot;
        }
    }
    unsigned Held(uint8_t source, uint32_t serial = 0) const {
        unsigned count = 0;
        for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
            const auto& voice = voices.GetVoiceInstance(i);
            if (!voice.IsFree() && !voice.envelope.IsReleasing() && voice.live_note.Valid() &&
                voice.live_note.source == source && (!serial || voice.live_note.serial == serial))
                ++count;
        }
        return count;
    }
};
}  // namespace

TEST_F(LiveNotes, FourLayerSixteenTrackFanoutUsesOneQueueEntry) {
    Prepare(4);
    ASSERT_TRUE(notes.Press(0, 60, 100, 0xffff));
    ASSERT_TRUE(notes.Drain(&map, voices));
    EXPECT_EQ(notes.Refused(), 0u);
    EXPECT_EQ(voices.ActiveChannelCount(), 8);
    EXPECT_EQ(Held(0), 8u);
    for (uint8_t i = 0; i < 8; ++i)
        EXPECT_GE(voices.GetVoiceInstance(i).track, 14);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
}

TEST_F(LiveNotes, RecordingObserverSeesBindingCutoffsAndMatchingReleases) {
    notes.Press(0, 60, 100, 3);
    notes.StopTracks(1, voices);
    unsigned observed = 0;
    notes.Drain(
        &map,
        voices,
        [](void* context, LiveNoteEvent& event) {
            ++*static_cast<unsigned*>(context);
            EXPECT_EQ(event.tracks, 2);
            EXPECT_EQ(event.velocity, 100);
        },
        &observed);
    EXPECT_EQ(observed, 1u);
    notes.Release(0, 60);
    notes.Drain(
        &map,
        voices,
        [](void* context, LiveNoteEvent& event) {
            ++*static_cast<unsigned*>(context);
            EXPECT_EQ(event.velocity, 0);
            EXPECT_EQ(event.id.serial, 1u);
        },
        &observed);
    EXPECT_EQ(observed, 2u);
    EXPECT_EQ(Held(0), 0u);
}

TEST_F(LiveNotes, RepeatedKeysReleaseFifoAndDoNotReleaseSequencerOrOtherSource) {
    notes.Press(0, 60, 100, 1);
    notes.Press(0, 60, 100, 1);
    notes.Press(16, 60, 100, 1);
    notes.Drain(&map, voices);
    VoiceTriggerParams sequence;
    map.Materialize(map.Select(0, 60, 100), 0, sequence);
    const auto group = voices.TriggerGroup(&sequence, 1);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0, 1), 0u);
    EXPECT_EQ(Held(0, 2), 1u);
    EXPECT_EQ(Held(16), 1u);
    bool sequence_held = false;
    for (uint8_t i = 0; i < 8; ++i)
        if (voices.GetVoiceInstance(i).group_id == group)
            sequence_held = !voices.GetVoiceInstance(i).envelope.IsReleasing();
    EXPECT_TRUE(sequence_held);
}

TEST_F(LiveNotes, StolenOldPressCannotReleaseItsReplacement) {
    notes.Press(0, 60, 100, 1);
    notes.Drain(&map, voices);
    for (uint8_t pitch = 61; pitch < 69; ++pitch)
        notes.Press(1, pitch, 100, 2);
    notes.Drain(&map, voices);
    notes.Press(0, 60, 100, 1);
    notes.Drain(&map, voices);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0, 2), 1u);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
}

TEST_F(LiveNotes, ReleaseKeepsOriginalDestinationsAndSources) {
    notes.Press(0, 60, 100, 3);
    notes.Press(1, 60, 100, 1);
    notes.Drain(&map, voices);
    // MIDI routing may now be Off or point elsewhere: release has no mask.
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
    EXPECT_EQ(Held(1), 1u);
}

TEST_F(LiveNotes, RefusedPressStillConsumesItsOwnRelease) {
    for (uint8_t i = 0; i < 64; ++i)
        ASSERT_TRUE(notes.Press(1, 61, 100, 0));
    EXPECT_FALSE(notes.Press(0, 60, 100, 1));
    notes.Drain(&map, voices);
    notes.Drain(&map, voices);
    ASSERT_TRUE(notes.Press(0, 60, 100, 1));
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0, 2), 1u);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
}

TEST_F(LiveNotes, OverflowReleaseCoversPendingTriggersAndKeepsLaterPress) {
    for (uint8_t i = 0; i < 64; ++i)
        ASSERT_TRUE(notes.Press(0, 60, 100, 0xffff));
    for (uint8_t i = 0; i < 64; ++i)
        EXPECT_FALSE(notes.Release(0, 60));
    for (uint8_t i = 0; i < 32; ++i) {
        notes.Drain(&map, voices);
        EXPECT_EQ(Held(0), 0u);
    }
    notes.Press(0, 60, 100, 1);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0, 65), 1u);
}

TEST_F(LiveNotes, StopInvalidatesQueuedBindingsButAllowsLaterPresses) {
    for (uint8_t i = 0; i < 8; ++i)
        notes.Press(0, 60, 100, 0xffff);
    notes.Drain(&map, voices);  // consumes exactly two routed presses
    notes.StopTracks(0xffff, voices);
    for (uint8_t i = 0; i < 3; ++i)
        EXPECT_FALSE(notes.Drain(&map, voices));
    EXPECT_EQ(voices.ActiveVoiceCount(), 0);
    notes.Press(0, 60, 100, 1);
    EXPECT_TRUE(notes.Drain(&map, voices));
    EXPECT_EQ(Held(0), 1u);
}

TEST_F(LiveNotes, UnmatchedReleaseDoesNotConsumeNextPressAndOneShotsIgnoreRelease) {
    Prepare(1, true);
    notes.Release(16, 60);
    notes.Press(16, 60, 100, 1);
    notes.Release(16, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(16, 1), 1u);
}

TEST_F(LiveNotes, MonoFallbackRetriggersLastHeldPitchAndIgnoresOlderRelease) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Press(0, 60, 70, 1);
    notes.Press(0, 62, 90, 1);
    notes.Press(0, 64, 110, 1);
    notes.Drain(&map, voices);
    ASSERT_EQ(Held(0), 1u);
    notes.Release(0, 62);
    notes.Drain(&map, voices);
    ASSERT_EQ(Held(0), 1u);
    notes.Release(0, 64);
    notes.Drain(&map, voices);
    ASSERT_EQ(Held(0), 1u);
    for (uint8_t i = 0; i < 8; ++i)
        if (!voices.GetVoiceInstance(i).IsFree() &&
            !voices.GetVoiceInstance(i).envelope.IsReleasing())
            EXPECT_EQ(voices.GetVoiceInstance(i).live_note.note, 60);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
}
TEST_F(LiveNotes, MonoRepeatedPitchUsesFifoAndStolenKeysCanReturn) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Press(0, 60, 70, 1);
    notes.Press(0, 60, 90, 1);
    notes.Drain(&map, voices);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0, 2), 1u);
    notes.Press(0, 62, 90, 1);
    notes.Drain(&map, voices);
    for (uint8_t pitch = 70; pitch < 78; ++pitch)
        notes.Press(1, pitch, 100, 2);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
    notes.Release(0, 62);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0, 2), 1u);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
}
TEST_F(LiveNotes, MonoModeChangeAndBindingStopForgetHeldKeys) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Press(0, 60, 70, 1);
    notes.Press(0, 62, 90, 1);
    notes.Drain(&map, voices);
    notes.StopTracks(1, voices);
    notes.Press(0, 64, 90, 1);
    notes.Drain(&map, voices);
    notes.Release(0, 64);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
    notes.Press(0, 66, 70, 1);
    notes.Press(0, 68, 90, 1);
    notes.Drain(&map, voices);
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Poly;
    notes.Drain(&map, voices);
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Drain(&map, voices);
    notes.Release(0, 68);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
}
TEST_F(LiveNotes, MonoOneShotsDoNotReturnToOlderHeldKeys) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Press(0, 60, 70, 1);
    notes.Drain(&map, voices);
    map.tracks[0].zones[0].one_shot = true;
    notes.Press(0, 62, 90, 1);
    notes.Drain(&map, voices);
    notes.Release(0, 62);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 1u);
    for (uint8_t i = 0; i < 8; ++i)
        if (!voices.GetVoiceInstance(i).IsFree())
            EXPECT_EQ(voices.GetVoiceInstance(i).live_note.note, 62);
}
TEST_F(LiveNotes, MonoLedgerFullRefusesWholePressWithoutLosingReleaseIdentity) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    for (uint8_t pitch = 0; pitch < 64; ++pitch) {
        notes.Press(0, pitch, 100, 1);
        notes.Drain(&map, voices);
    }
    notes.Press(0, 64, 100, 1);
    notes.Drain(&map, voices);
    notes.Release(0, 64);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 1u);
    notes.Release(0, 63);
    notes.Drain(&map, voices);
    for (uint8_t i = 0; i < 8; ++i)
        if (!voices.GetVoiceInstance(i).IsFree() &&
            !voices.GetVoiceInstance(i).envelope.IsReleasing())
            EXPECT_EQ(voices.GetVoiceInstance(i).live_note.note, 62);
}
TEST_F(LiveNotes, OwnOnlyAdmissionRefusalDoesNotDisplaceHeldFallback) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.steal = Allocation::StealFrom::OwnOnly;
    notes.Press(0, 60, 100, 1);
    notes.Press(0, 62, 100, 1);
    notes.Drain(&map, voices);
    for (uint8_t pitch = 70; pitch < 78; ++pitch)
        notes.Press(1, pitch, 100, 2);
    notes.Drain(&map, voices);
    notes.Press(0, 64, 100, 1);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
    notes.StopTracks(2, voices);
    notes.Release(0, 64);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
    notes.Release(0, 62);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 1u);
}

TEST_F(LiveNotes, MonoOverflowOffFallsBackOnceAndDoesNotResurrectReleasedKeys) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Press(0, 60, 90, 1);
    notes.Press(0, 64, 100, 1);
    notes.Drain(&map, voices);
    for (uint8_t i = 0; i < 64; ++i)
        ASSERT_TRUE(notes.Press(1, 70, 100, 0));
    EXPECT_FALSE(notes.Release(0, 64));
    notes.Drain(&map, voices);
    ASSERT_EQ(Held(0), 1u);
    for (uint8_t i = 0; i < 8; ++i)
        if (!voices.GetVoiceInstance(i).IsFree() &&
            !voices.GetVoiceInstance(i).envelope.IsReleasing())
            EXPECT_EQ(voices.GetVoiceInstance(i).live_note.note, 60);
    notes.Release(0, 60);
    notes.Drain(&map, voices);
    notes.Drain(&map, voices);
    EXPECT_EQ(Held(0), 0u);
}

TEST_F(LiveNotes, IdleAdmissionIncludesQueuedAndHeldInput) {
    EXPECT_FALSE(notes.HasHeldInput());
    EXPECT_FALSE(notes.HasQueuedInput());
    ASSERT_TRUE(notes.Press(0, 60, 100, 1));
    EXPECT_TRUE(notes.HasHeldInput());
    EXPECT_TRUE(notes.HasQueuedInput());
    notes.Drain(&map, voices);
    EXPECT_TRUE(notes.HasHeldInput());
    EXPECT_FALSE(notes.HasQueuedInput());
    notes.Release(0, 60);
    EXPECT_FALSE(notes.HasHeldInput());
    EXPECT_TRUE(notes.HasQueuedInput());
    notes.Drain(&map, voices);
    EXPECT_FALSE(notes.HasQueuedInput());
}

TEST_F(LiveNotes, UnchangedMapRetainsMonoFallbackAndModeRefreshForgetsOldKeys) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Drain(&map, voices, nullptr, nullptr, true);  // initial consumer view
    notes.Press(0, 60, 70, 1);
    notes.Press(0, 64, 100, 1);
    notes.Drain(&map, voices, nullptr, nullptr, false);
    notes.Release(0, 64);
    notes.Drain(&map, voices, nullptr, nullptr, false);
    ASSERT_EQ(Held(0), 1u);
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i)
        if (!voices.GetVoiceInstance(i).IsFree() &&
            !voices.GetVoiceInstance(i).envelope.IsReleasing())
            EXPECT_EQ(voices.GetVoiceInstance(i).live_note.note, 60);

    // A publication may reuse an address; identity is the acquisition, not
    // pointer equality. Each mode transition must invalidate its held ledger.
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Poly;
    notes.Drain(&map, voices, nullptr, nullptr, true);
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Drain(&map, voices, nullptr, nullptr, true);
    notes.Press(0, 67, 100, 1);
    notes.Drain(&map, voices, nullptr, nullptr, false);
    notes.Release(0, 67);
    notes.Drain(&map, voices, nullptr, nullptr, false);
    EXPECT_EQ(Held(0), 0u);  // the old held 60 must not return
}

TEST_F(LiveNotes, NullMapRefreshAndRuntimeResetInvalidateCachedMonoPolicy) {
    map.tracks[0].override_policy = true;  // Track override wins over key policies
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    notes.Press(0, 60, 70, 1);
    notes.Press(0, 64, 100, 1);
    notes.Drain(&map, voices, nullptr, nullptr, true);
    notes.Drain(nullptr, voices, nullptr, nullptr, true);
    notes.Release(0, 64);
    notes.Drain(nullptr, voices, nullptr, nullptr, false);
    EXPECT_EQ(Held(0), 0u);
    notes.Drain(&map, voices, nullptr, nullptr, true);
    notes.Press(0, 67, 100, 1);
    notes.Drain(&map, voices, nullptr, nullptr, false);
    notes.Release(0, 67);
    notes.Drain(&map, voices, nullptr, nullptr, false);
    EXPECT_EQ(Held(0), 0u);

    notes.Init(producer);
    voices.Init(48000);
    notes.Press(0, 70, 90, 1);
    notes.Press(0, 72, 100, 1);
    notes.Drain(&map, voices, nullptr, nullptr, true);
    notes.Release(0, 72);
    notes.Drain(&map, voices, nullptr, nullptr, false);
    ASSERT_EQ(Held(0), 1u);
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i)
        if (!voices.GetVoiceInstance(i).IsFree() &&
            !voices.GetVoiceInstance(i).envelope.IsReleasing())
            EXPECT_EQ(voices.GetVoiceInstance(i).live_note.note, 70);
}

// A press that costs more than the whole mono budget (audition plus all
// sixteen Tracks) must still be admitted, alone, rather than sitting at the
// head of the queue and blocking every later event.
TEST_F(LiveNotes, OverBudgetMonoPressIsAdmittedAloneAndDoesNotStallTheQueue) {
    map.tracks[0].override_policy = true;
    map.tracks[0].policy.mode = Allocation::PlayMode::Mono;
    static unsigned auditions;
    auditions = 0;
    const LiveNoteRuntime::Preview preview = [](const LiveNoteEvent&, VoiceManager&) {
        ++auditions;
        return false;
    };
    unsigned observed = 0;
    const LiveNoteRuntime::Observe observe = [](void* context, LiveNoteEvent&) {
        ++*static_cast<unsigned*>(context);
    };
    ASSERT_TRUE(notes.Press(0, 60, 100, 0xffff, 1));
    ASSERT_TRUE(notes.Press(0, 62, 100, 1));
    notes.Drain(&map, voices, observe, &observed, true, preview);
    EXPECT_EQ(auditions, 1u);
    EXPECT_EQ(observed, 1u);  // the second press waits for the next block
    notes.Drain(&map, voices, observe, &observed, true, preview);
    EXPECT_EQ(observed, 2u);
}
