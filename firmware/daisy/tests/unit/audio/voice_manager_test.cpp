#include "audio/voice_manager.hpp"

#include <gtest/gtest.h>

#include "audio/mix_meter_window.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <vector>

using WaveX::AudioEngine::PreparedVoiceLiveParams;
using WaveX::AudioEngine::VoiceInstance;
using WaveX::AudioEngine::VoiceManager;
using WaveX::AudioEngine::VoiceState;
using WaveX::AudioEngine::VoiceTriggerParams;

namespace {

// A simple ramp sample, easy to reason about under linear interpolation.
std::vector<int16_t> MakeRampSample(size_t frames, int16_t start, int16_t step) {
    std::vector<int16_t> s(frames);
    for (size_t i = 0; i < frames; ++i) {
        s[i] = static_cast<int16_t>(start + static_cast<int16_t>(i) * step);
    }
    return s;
}

// Params for tests that want a clean, constant, full-amplitude signal with
// no envelope ramp/decay and no filtering, matching the pre-ADSR/pre-filter
// test semantics: instant attack, no decay (sustain=1.0), instant release,
// filter wide open.
// Takes size_t so callers can pass vector::size() directly; the single
// narrowing lives here rather than at every call site.
VoiceTriggerParams FlatParams(
    const int16_t* sample, size_t frames, uint8_t note, uint8_t velocity, float pan) {
    VoiceTriggerParams p;
    p.sample = sample;
    p.sample_frames = static_cast<uint32_t>(frames);
    p.note = note;
    p.velocity = velocity;
    p.pan = pan;
    p.root_note = note;           // pitch ratio 1.0
    p.filter_cutoff_hz = 1.0e6f;  // safely at/above Nyquist at any sample rate -> exact bypass
    p.attack_s = 0.0f;
    p.decay_s = 0.0f;
    p.sustain_level = 1.0f;
    p.release_s = 0.0f;
    return p;
}

}  // namespace

// Binary32 cannot represent adjacent frame indices above 2^24. At exactly
// that point `phase += 1.0f` rounds back to the same value, freezing any
// native-rate mono sample longer than about 5m49s even though the 60 MiB arena
// can hold almost twice that duration.
TEST(VoicePhaseTest, AdvancesPastTheFloatAdjacentIntegerLimit) {
    VoiceInstance voice;
    voice.phase.SetFrame(16777216u);
    voice.SetIncrement(1.0f);

    voice.AdvancePhase();

    EXPECT_EQ(voice.phase.Frame(), 16777217u);
}

// --- Envelope::AdvanceBlock() (param-locks-and-modulation.md §4) -----------
//
// The second (filter-modulation) envelope is a control-rate source, not
// audio: it only needs to change once per block, so it uses AdvanceBlock()
// instead of Process() in a per-sample loop. These pin that AdvanceBlock(n)
// produces the SAME result n calls to Process() would, across every stage
// transition a block boundary can land on - attack completing mid-block,
// decay completing mid-block, sustain holding, release completing
// mid-block, and idle staying silent - so the O(1) shortcut is not a
// separate approximate model.
namespace {
float ProcessNTimes(WaveX::AudioEngine::Envelope& e, uint32_t n) {
    float last = 0.0f;
    for (uint32_t i = 0; i < n; ++i)
        last = e.Process();
    return last;
}
}  // namespace

TEST(EnvelopeTest, RepeatedAndChangingSettingsPreserveSampleAndBlockEvolution) {
    for (bool block_rate: {false, true}) {
        WaveX::AudioEngine::Envelope reference, candidate;
        reference.Init(48000);
        candidate.Init(48000);
        reference.Retrigger();
        candidate.Retrigger();
        for (unsigned tick = 0; tick < 3000; ++tick) {
            const float attack = tick < 100 ? .002f : .003f;
            const float decay = tick < 200 ? .004f : .005f;
            const float sustain = tick < 300 ? .7f : .4f;
            const float release = tick < 400 ? .006f : .007f;
            // Reinitializing at the same rate forces coefficient preparation
            // without changing the reference's stage or level.
            reference.Init(48000);
            reference.SetParams(attack, decay, sustain, release);
            candidate.SetParams(attack, decay, sustain, release);
            if (tick == 800) {
                reference.Release();
                candidate.Release();
            }
            if (tick == 900) {
                reference.Retrigger();
                candidate.Retrigger();
            }
            if (tick == 1800) {
                reference.Release();
                candidate.Release();
            }
            EXPECT_EQ(block_rate ? reference.AdvanceBlock(7) : reference.Process(),
                      block_rate ? candidate.AdvanceBlock(7) : candidate.Process());
            EXPECT_EQ(reference.IsIdle(), candidate.IsIdle());
            EXPECT_EQ(reference.IsReleasing(), candidate.IsReleasing());
        }
    }
}

TEST(EnvelopeTest, SameSettingsRestoreReleaseAfterChokeAndRefreshAfterSampleRateChange) {
    WaveX::AudioEngine::Envelope envelope;
    envelope.Init(48000);
    envelope.SetParams(0, 0, 1, .1f);
    envelope.Retrigger();
    envelope.AdvanceBlock(48);
    envelope.SetReleaseTime(.001f);
    envelope.Release();
    envelope.AdvanceBlock(49);
    ASSERT_TRUE(envelope.IsIdle());
    envelope.SetParams(0, 0, 1, .1f);
    envelope.Retrigger();
    envelope.AdvanceBlock(48);
    envelope.Release();
    EXPECT_NEAR(envelope.AdvanceBlock(48), .99f, 1e-6f);

    envelope.Init(96000);
    envelope.SetParams(0, 0, 1, .1f);
    envelope.Retrigger();
    envelope.AdvanceBlock(48);
    envelope.Release();
    EXPECT_NEAR(envelope.AdvanceBlock(48), .995f, 1e-6f);
}

TEST(EnvelopeTest, VeryLongDecayStillMovesPerSample) {
    // 600 s decay to 0.5: a per-sample step of ~1.7e-8 is below half a float
    // ulp at 1.0, which stalled the old float level at full scale forever.
    WaveX::AudioEngine::Envelope e;
    e.Init(48000);
    e.SetParams(0.0f, 600.0f, 0.5f, 0.1f);
    e.Retrigger();
    e.Process();  // instant attack -> 1.0, decay begins
    for (int i = 0; i < 48000; ++i)
        e.Process();
    EXPECT_LT(e.Level(), 1.0f);
    EXPECT_NEAR(e.Level(), 1.0f - 0.5f / 600.0f, 1e-5f);
}

TEST(EnvelopeTest, SustainEditOnAHeldNoteGlidesInsteadOfStepping) {
    for (bool block_rate: {false, true}) {
        WaveX::AudioEngine::Envelope e;
        e.Init(48000);
        e.SetParams(0.0f, 0.0f, 0.8f, 0.1f);
        e.Retrigger();
        block_rate ? e.AdvanceBlock(8) : ProcessNTimes(e, 8);
        ASSERT_NEAR(e.Level(), 0.8f, 1e-6f);
        e.SetParams(0.0f, 0.0f, 0.2f, 0.1f);
        const float after_one = block_rate ? e.AdvanceBlock(1) : e.Process();
        EXPECT_GT(after_one, 0.79f) << "one sample must not jump to the new sustain";
        const float settled = block_rate ? e.AdvanceBlock(480) : ProcessNTimes(e, 480);
        EXPECT_NEAR(settled, 0.2f, 1e-6f);
        // Raising the sustain glides up as well.
        e.SetParams(0.0f, 0.0f, 0.9f, 0.1f);
        EXPECT_LT(block_rate ? e.AdvanceBlock(1) : e.Process(), 0.21f);
        EXPECT_NEAR(block_rate ? e.AdvanceBlock(480) : ProcessNTimes(e, 480), 0.9f, 1e-6f);
    }
}

TEST(EnvelopeTest, AdvanceBlockMatchesProcessDuringAttack) {
    WaveX::AudioEngine::Envelope reference;
    reference.Init(48000);
    reference.SetParams(0.01f, 0.05f, 0.7f, 0.1f);  // 480 sample attack
    reference.Retrigger();

    WaveX::AudioEngine::Envelope fast;
    fast.Init(48000);
    fast.SetParams(0.01f, 0.05f, 0.7f, 0.1f);
    fast.Retrigger();

    const float expected = ProcessNTimes(reference, 100);  // well inside attack
    const float actual = fast.AdvanceBlock(100);
    EXPECT_NEAR(actual, expected, 1e-5f);
}

TEST(EnvelopeTest, AdvanceBlockMatchesProcessAcrossAttackToDecayBoundary) {
    WaveX::AudioEngine::Envelope reference;
    reference.Init(48000);
    reference.SetParams(0.01f, 0.05f, 0.7f, 0.1f);  // attack ~480 samples
    reference.Retrigger();

    WaveX::AudioEngine::Envelope fast;
    fast.Init(48000);
    fast.SetParams(0.01f, 0.05f, 0.7f, 0.1f);
    fast.Retrigger();

    const float expected = ProcessNTimes(reference, 600);  // past attack, into decay
    const float actual = fast.AdvanceBlock(600);
    EXPECT_NEAR(actual, expected, 1e-4f);
}

TEST(EnvelopeTest, AdvanceBlockMatchesProcessAcrossDecayToSustainBoundary) {
    WaveX::AudioEngine::Envelope reference;
    reference.Init(48000);
    reference.SetParams(0.001f, 0.01f, 0.5f, 0.1f);  // decay ~480 samples, ends at 0.5
    reference.Retrigger();

    WaveX::AudioEngine::Envelope fast;
    fast.Init(48000);
    fast.SetParams(0.001f, 0.01f, 0.5f, 0.1f);
    fast.Retrigger();

    const float expected = ProcessNTimes(reference, 1000);  // well past decay
    const float actual = fast.AdvanceBlock(1000);
    EXPECT_NEAR(actual, expected, 1e-4f);
    EXPECT_NEAR(actual, 0.5f, 1e-4f) << "should have settled into sustain";
}

TEST(EnvelopeTest, AdvanceBlockHoldsSustainIndefinitely) {
    WaveX::AudioEngine::Envelope e;
    e.Init(48000);
    e.SetParams(0.0f, 0.0f, 0.6f, 0.1f);  // instant attack/decay
    e.Retrigger();

    EXPECT_NEAR(e.AdvanceBlock(1000000), 0.6f, 1e-6f);
    EXPECT_NEAR(e.AdvanceBlock(1000000), 0.6f, 1e-6f);  // still sustaining
}

TEST(EnvelopeTest, AdvanceBlockMatchesProcessAcrossReleaseToIdleBoundary) {
    WaveX::AudioEngine::Envelope reference;
    reference.Init(48000);
    reference.SetParams(0.0f, 0.0f, 1.0f, 0.01f);  // release ~480 samples
    reference.Retrigger();
    ProcessNTimes(reference, 4);  // reach sustain (1.0)
    reference.Release();

    WaveX::AudioEngine::Envelope fast;
    fast.Init(48000);
    fast.SetParams(0.0f, 0.0f, 1.0f, 0.01f);
    fast.Retrigger();
    fast.AdvanceBlock(4);
    fast.Release();

    const float expected = ProcessNTimes(reference, 600);  // past release
    const float actual = fast.AdvanceBlock(600);
    EXPECT_NEAR(actual, expected, 1e-4f);
    EXPECT_NEAR(actual, 0.0f, 1e-4f);
    EXPECT_TRUE(fast.IsIdle());
}

TEST(EnvelopeTest, AdvanceBlockOnIdleEnvelopeStaysSilent) {
    WaveX::AudioEngine::Envelope e;
    e.Init(48000);
    e.SetParams(0.001f, 0.05f, 0.8f, 0.1f);
    // Never retriggered - starts Idle.
    EXPECT_NEAR(e.AdvanceBlock(48), 0.0f, 1e-9f);
    EXPECT_TRUE(e.IsIdle());
}

TEST(VoiceManagerTest, NoVoicesActiveProducesSilence) {
    VoiceManager vm;
    vm.Init(48000);
    float out_l[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    float out_r[8] = {1, 1, 1, 1, 1, 1, 1, 1};

    vm.Render(out_l, out_r, 8);

    for (int i = 0; i < 8; ++i) {
        EXPECT_FLOAT_EQ(out_l[i], 0.0f);
        EXPECT_FLOAT_EQ(out_r[i], 0.0f);
    }
    EXPECT_EQ(vm.ActiveVoiceCount(), 0);
}

TEST(VoiceManagerTest, TriggerAllocatesAndRenders) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 1000, 0);  // constant value 1000
    vm.Trigger(FlatParams(sample.data(), sample.size(), 60, 127, 0.5f));

    EXPECT_EQ(vm.ActiveVoiceCount(), 1);

    float out_l[4] = {0};
    float out_r[4] = {0};
    vm.Render(out_l, out_r, 4);

    float expected = (1000.0f / 32768.0f) * 1.0f /*gain*/ * 0.5f /*pan split*/;
    for (int i = 0; i < 4; ++i) {
        EXPECT_NEAR(out_l[i], expected, 1e-4f) << "sample " << i;
        EXPECT_NEAR(out_r[i], expected, 1e-4f) << "sample " << i;
    }
}

TEST(VoiceManagerTest, TriggerStartOffsetDelaysOnsetWithinTheCurrentBlock) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 1000, 0);  // constant nonzero source
    auto params = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    params.start_offset_frames = 3;
    vm.Trigger(params);

    float out_l[8] = {};
    float out_r[8] = {};
    vm.Render(out_l, out_r, 8);

    for (size_t i = 0; i < 3; ++i) {
        EXPECT_FLOAT_EQ(out_l[i], 0.0f) << "sample " << i;
        EXPECT_FLOAT_EQ(out_r[i], 0.0f) << "sample " << i;
    }
    for (size_t i = 3; i < 8; ++i) {
        EXPECT_GT(out_l[i], 0.0f) << "sample " << i;
        EXPECT_GT(out_r[i], 0.0f) << "sample " << i;
    }

    // The offset is a one-block scheduling delay, not a repeated gap.
    float next_l[2] = {};
    float next_r[2] = {};
    vm.Render(next_l, next_r, 2);
    EXPECT_GT(next_l[0], 0.0f);
    EXPECT_GT(next_r[0], 0.0f);
}

TEST(VoiceManagerTest, VelocityScalesGain) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(10, 32767, 0);
    vm.Trigger(FlatParams(sample.data(), sample.size(), 60, /*velocity=*/64, 0.5f));

    float out_l[1] = {0};
    float out_r[1] = {0};
    vm.Render(out_l, out_r, 1);

    float expected_gain = 64.0f / 127.0f;
    float expected = 1.0f * expected_gain * 0.5f;
    EXPECT_NEAR(out_l[0], expected, 1e-3f);
}

TEST(VoiceManagerTest, PanFullyLeftAndFullyRight) {
    auto sample = MakeRampSample(10, 32767, 0);

    VoiceManager vm_left;
    vm_left.Init(48000);
    vm_left.Trigger(FlatParams(sample.data(), sample.size(), 60, 127, /*pan=*/0.0f));
    float l[1] = {0}, r[1] = {0};
    vm_left.Render(l, r, 1);
    EXPECT_NEAR(l[0], 1.0f, 1e-3f);
    EXPECT_NEAR(r[0], 0.0f, 1e-3f);

    VoiceManager vm_right;
    vm_right.Init(48000);
    vm_right.Trigger(FlatParams(sample.data(), sample.size(), 60, 127, /*pan=*/1.0f));
    l[0] = r[0] = 0;
    vm_right.Render(l, r, 1);
    EXPECT_NEAR(l[0], 0.0f, 1e-3f);
    EXPECT_NEAR(r[0], 1.0f, 1e-3f);
}

TEST(VoiceManagerTest, PanIsClamped) {
    auto sample = MakeRampSample(10, 32767, 0);

    VoiceManager vm;
    vm.Init(48000);
    auto p = FlatParams(sample.data(), sample.size(), 60, 127, /*pan=*/5.0f);
    vm.Trigger(p);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).pan, 1.0f);

    VoiceManager vm2;
    vm2.Init(48000);
    auto p2 = FlatParams(sample.data(), sample.size(), 60, 127, /*pan=*/-5.0f);
    vm2.Trigger(p2);
    EXPECT_FLOAT_EQ(vm2.GetVoiceInstance(0).pan, 0.0f);
}

TEST(VoiceManagerTest, EightVoicesGetDistinctSlots) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    for (uint8_t note = 0; note < WAVEX_NUM_VOICE_INSTANCES; ++note) {
        vm.Trigger(FlatParams(sample.data(), sample.size(), note, 100, 0.5f));
    }

    EXPECT_EQ(vm.ActiveVoiceCount(), WAVEX_NUM_VOICE_INSTANCES);
    std::vector<uint8_t> notes;
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        notes.push_back(vm.GetVoiceInstance(i).note);
    }
    std::sort(notes.begin(), notes.end());
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        EXPECT_EQ(notes[i], i);
    }
}

TEST(VoiceManagerTest, NinthTriggerStealsOldestVoice) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    for (uint8_t note = 0; note < WAVEX_NUM_VOICE_INSTANCES; ++note) {
        vm.Trigger(FlatParams(sample.data(), sample.size(), note, 100, 0.5f));
    }
    ASSERT_EQ(vm.ActiveVoiceCount(), WAVEX_NUM_VOICE_INSTANCES);

    // None of the 8 are releasing, so stealing must fall back to the
    // oldest-triggered voice (note=0).
    vm.Trigger(FlatParams(sample.data(), sample.size(), /*note=*/99, 100, 0.5f));

    EXPECT_EQ(vm.ActiveVoiceCount(), WAVEX_NUM_VOICE_INSTANCES);
    bool found_note_0 = false;
    bool found_note_99 = false;
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        if (vm.GetVoiceInstance(i).note == 0)
            found_note_0 = true;
        if (vm.GetVoiceInstance(i).note == 99)
            found_note_99 = true;
    }
    EXPECT_FALSE(found_note_0) << "oldest voice should have been stolen";
    EXPECT_TRUE(found_note_99) << "9th trigger should have taken the stolen slot";
}

TEST(VoiceManagerTest, StealingPrefersReleasingVoiceOverOlderSustainingOne) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    for (uint8_t note = 0; note < WAVEX_NUM_VOICE_INSTANCES; ++note) {
        vm.Trigger(FlatParams(sample.data(), sample.size(), note, 100, 0.5f));
    }
    // Release note 5 (not the oldest) - its envelope enters Release stage
    // immediately since attack/decay are instant (FlatParams).
    vm.Release(5);

    vm.Trigger(FlatParams(sample.data(), sample.size(), /*note=*/99, 100, 0.5f));

    bool found_note_5 = false;
    bool found_note_0 = false;
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        if (vm.GetVoiceInstance(i).note == 5)
            found_note_5 = true;
        if (vm.GetVoiceInstance(i).note == 0)
            found_note_0 = true;
    }
    EXPECT_FALSE(found_note_5) << "the releasing voice should be stolen preferentially";
    EXPECT_TRUE(found_note_0) << "the oldest (but still sustaining) voice should be left alone";
}

TEST(VoiceManagerTest, ReleaseStartsDecayNotImmediateStop) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    p.release_s = 0.01f;  // real release tail this time
    vm.Trigger(p);
    ASSERT_EQ(vm.ActiveVoiceCount(), 1);

    vm.Release(60);

    // Still allocated immediately after Release() - only the envelope's
    // Release stage has started, the voice hasn't been freed yet.
    EXPECT_EQ(vm.ActiveVoiceCount(), 1);
    EXPECT_TRUE(vm.GetVoiceInstance(0).envelope.IsReleasing());

    // Render through the full release tail (0.01s @ 48kHz = 480 samples).
    float out_l[512] = {0};
    float out_r[512] = {0};
    vm.Render(out_l, out_r, 512);

    EXPECT_EQ(vm.ActiveVoiceCount(), 0) << "voice should be freed once its release tail completes";
}

TEST(VoiceManagerTest, ReleaseUnknownNoteIsNoOp) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);
    vm.Trigger(FlatParams(sample.data(), sample.size(), 60, 100, 0.5f));

    vm.Release(99);  // no voice playing note 99

    EXPECT_EQ(vm.ActiveVoiceCount(), 1);
    EXPECT_FALSE(vm.GetVoiceInstance(0).envelope.IsReleasing());
}

TEST(VoiceManagerTest, VoiceSelfStopsAfterEndOfSampleAndRelease) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(4, 0, 0);  // 4 frames

    // Instant release so hitting end_frame frees the voice within this
    // Render() call rather than needing a long release tail rendered too.
    vm.Trigger(FlatParams(sample.data(), sample.size(), 60, 100, 0.5f));

    float out_l[16] = {0};
    float out_r[16] = {0};
    vm.Render(out_l, out_r, 16);  // block larger than the sample

    EXPECT_EQ(vm.ActiveVoiceCount(), 0) << "voice should have self-stopped, not looped";
}

TEST(VoiceManagerTest, TriggerRejectsNullOrTooShortSample) {
    VoiceManager vm;
    vm.Init(48000);
    int16_t one_frame[1] = {123};

    vm.Trigger(FlatParams(nullptr, 100, 60, 100, 0.5f));
    EXPECT_EQ(vm.ActiveVoiceCount(), 0);

    vm.Trigger(FlatParams(one_frame, 1, 60, 100, 0.5f));  // < 2 frames, can't interpolate
    EXPECT_EQ(vm.ActiveVoiceCount(), 0);
}

TEST(VoiceManagerTest, RenderSumsMultipleConcurrentVoices) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample_a = MakeRampSample(10, 16384, 0);  // constant 0.5 in float
    auto sample_b = MakeRampSample(10, 16384, 0);

    vm.Trigger(FlatParams(sample_a.data(), sample_a.size(), 60, 127, /*pan=*/1.0f));  // full right
    vm.Trigger(FlatParams(sample_b.data(), sample_b.size(), 61, 127, /*pan=*/0.0f));  // full left

    float out_l[1] = {0};
    float out_r[1] = {0};
    vm.Render(out_l, out_r, 1);

    // voice A contributes 0.5 to R only, voice B contributes 0.5 to L only.
    EXPECT_NEAR(out_l[0], 0.5f, 1e-3f);
    EXPECT_NEAR(out_r[0], 0.5f, 1e-3f);
}

// At unity rate every output sample must be the corresponding source sample
// exactly (scaled by gain/pan) on BOTH channels - a constant-filled source
// cannot catch a phase/indexing bug, a ramp catches an off-by-one anywhere
// in the chain.
TEST(VoiceManagerTest, RampSamplePlaysBackSampleForSampleOnBothChannels) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(64, 0, 250);  // sample[i] = i*250
    vm.Trigger(FlatParams(sample.data(), sample.size(), 60, 127, 0.5f));

    float out_l[16] = {0};
    float out_r[16] = {0};
    vm.Render(out_l, out_r, 16);

    for (int i = 0; i < 16; ++i) {
        const float expected = (static_cast<float>(i) * 250.0f / 32768.0f) * 0.5f;
        EXPECT_NEAR(out_l[i], expected, 1e-4f) << "L sample " << i;
        EXPECT_NEAR(out_r[i], expected, 1e-4f) << "R sample " << i;
    }
}

TEST(VoiceManagerTest, ZeroBlockSizeRenderIsANoOp) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 0, 100);
    vm.Trigger(FlatParams(sample.data(), sample.size(), 60, 127, 0.5f));

    float sentinel_l[2] = {123.0f, 456.0f};
    float sentinel_r[2] = {789.0f, -12.0f};
    vm.Render(sentinel_l, sentinel_r, 0);

    // Nothing written, nothing advanced, voice untouched.
    EXPECT_FLOAT_EQ(sentinel_l[0], 123.0f);
    EXPECT_FLOAT_EQ(sentinel_r[0], 789.0f);
    EXPECT_EQ(vm.ActiveVoiceCount(), 1);
    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), 0u);
}

// Releasing a note twice, with two voices holding that note, must release
// them newest-first, one per call - and a third call is a no-op, not a
// crash or a re-release.
TEST(VoiceManagerTest, RepeatedReleaseTakesVoicesNewestFirst) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 1000, 0);
    auto p = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    p.release_s = 2.0f;  // long tails so released voices stay allocated
    vm.Trigger(p);       // voice 0, age 0
    vm.Trigger(p);       // voice 1, age 1 (same note)
    ASSERT_EQ(vm.HeldVoiceCount(), 2);

    vm.Release(60);
    EXPECT_EQ(vm.HeldVoiceCount(), 1);
    EXPECT_TRUE(vm.GetVoiceInstance(1).envelope.IsReleasing()) << "newest voice releases first";
    EXPECT_FALSE(vm.GetVoiceInstance(0).envelope.IsReleasing());

    vm.Release(60);
    EXPECT_EQ(vm.HeldVoiceCount(), 0);
    EXPECT_TRUE(vm.GetVoiceInstance(0).envelope.IsReleasing());

    vm.Release(60);  // nothing left to release - must be a harmless no-op
    EXPECT_EQ(vm.ActiveVoiceCount(), 2);
}

// With several voices in their release tails, stealing takes the OLDEST
// releasing one, not just any releasing one.
TEST(VoiceManagerTest, StealingTakesOldestReleasingVoice) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 1000, 0);
    for (uint8_t note = 0; note < WAVEX_NUM_VOICE_INSTANCES; ++note) {
        auto p = FlatParams(sample.data(), sample.size(), note, 100, 0.5f);
        p.release_s = 5.0f;
        vm.Trigger(p);
    }
    // Note 5 (age 5) and note 3 (age 3) both releasing; 3 is older.
    vm.Release(5);
    vm.Release(3);

    vm.Trigger(FlatParams(sample.data(), sample.size(), /*note=*/99, 100, 0.5f));

    bool found_3 = false, found_5 = false;
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        if (vm.GetVoiceInstance(i).note == 3)
            found_3 = true;
        if (vm.GetVoiceInstance(i).note == 5)
            found_5 = true;
    }
    EXPECT_FALSE(found_3) << "the OLDEST releasing voice should be stolen";
    EXPECT_TRUE(found_5) << "the newer releasing voice should survive";
}

// --- Phase 1 item 4: pitch, loop points, filter, ADSR ------------------

TEST(VoiceManagerTest, PitchRatioFromNoteRelativeToRootNote) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), /*note=*/72, 100, 0.5f);
    p.root_note = 60;  // one octave below note 72
    vm.Trigger(p);

    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, 2.0f, 1e-4f)
        << "one octave up should double the rate";
}

TEST(VoiceManagerTest, PitchRatioOneOctaveDown) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), /*note=*/48, 100, 0.5f);
    p.root_note = 60;  // one octave below root
    vm.Trigger(p);

    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, 0.5f, 1e-4f);
}

TEST(VoiceManagerTest, SameNoteAsRootNoteIsUnityRate) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    p.root_note = 60;
    vm.Trigger(p);

    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, 1.0f, 1e-4f);
}

// Native-rate compensation (dma-timing-review-2026-07-03.md Finding 1): a
// 44.1kHz sample on a 48kHz engine must advance 44100/48000 = 0.91875
// source frames per output frame to play at its recorded pitch.
TEST(VoiceManagerTest, NativeRateCompensationFor44k1SampleOn48kEngine) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    p.root_note = 60;          // pitch ratio 1.0 from the note
    p.sample_rate_hz = 44100;  // native rate differs from engine
    vm.Trigger(p);

    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, 44100.0f / 48000.0f, 1e-5f);
}

// sample_rate_hz == 0 (the default) means "same as engine": no compensation.
TEST(VoiceManagerTest, ZeroSampleRateMeansNoCompensation) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    p.root_note = 60;
    p.sample_rate_hz = 0;
    vm.Trigger(p);

    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, 1.0f, 1e-5f);
}

// Rate compensation and note-based pitch compose multiplicatively: an
// octave up on a 44.1k sample = 2.0 x 0.91875.
TEST(VoiceManagerTest, RateCompensationComposesWithNotePitch) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(1000, 0, 1);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), /*note=*/72, 100, 0.5f);
    p.root_note = 60;  // one octave below note 72 -> x2.0
    p.sample_rate_hz = 44100;
    vm.Trigger(p);

    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, 2.0f * (44100.0f / 48000.0f), 1e-4f);
}

TEST(VoiceManagerTest, LoopingVoiceWrapsInsteadOfStopping) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(4, 0, 0);  // 4 frames

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    p.loop = true;
    p.loop_start = 0;
    p.loop_end = 4;
    vm.Trigger(p);

    float out_l[100] = {0};
    float out_r[100] = {0};
    vm.Render(out_l, out_r, 100);  // far more than 4 frames

    // A looping voice must still be active after playing well past its
    // natural sample length - it wraps instead of releasing/stopping.
    EXPECT_EQ(vm.ActiveVoiceCount(), 1);
    EXPECT_EQ(vm.GetVoiceInstance(0).state, VoiceState::Playing);
}

// The loop window is [loop_start, loop_end): every frame of it renders,
// including the final one, and the wrap returns exactly to loop_start. A
// 6-frame window must produce an exact 6-sample cycle - the previous
// implementation skipped the final frame (a 5-sample cycle), truncating loop
// content and sharpening loop pitch by one frame per pass.
TEST(VoiceManagerTest, LoopRendersFullWindowAsExactCycle) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(16, 0, 1000);  // sample[i] = i*1000

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.start_frame = 2;
    p.loop = true;
    p.loop_start = 2;
    p.loop_end = 8;  // window holds values 2000..7000
    vm.Trigger(p);

    float out_l[30] = {0};
    float out_r[30] = {0};
    vm.Render(out_l, out_r, 30);
    ASSERT_EQ(vm.ActiveVoiceCount(), 1);

    for (int i = 0; i < 30; ++i) {
        const float expected = (static_cast<float>((2 + i % 6) * 1000) / 32768.0f) * 0.5f;
        EXPECT_NEAR(out_l[i], expected, 1e-4f)
            << "sample " << i << " is not frame " << (2 + i % 6) << " of the loop window";
    }
}

// A degenerate loop region (loop_end <= loop_start + 1) has no playable
// length. Trigger() must disable the loop so the voice plays through and
// frees itself, instead of freezing on one sample forever.
TEST(VoiceManagerTest, DegenerateLoopRegionFallsBackToOneShot) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(16, 0, 100);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    p.loop = true;
    p.loop_start = 5;
    p.loop_end = 6;  // one frame: unplayable as a loop
    vm.Trigger(p);
    EXPECT_FALSE(vm.GetVoiceInstance(0).loop) << "degenerate loop must be disabled at Trigger()";

    float out_l[64] = {0};
    float out_r[64] = {0};
    vm.Render(out_l, out_r, 64);
    EXPECT_EQ(vm.ActiveVoiceCount(), 0) << "voice should have played out, not frozen";
}

// start_frame at or past the end of the sample cannot be honoured; Trigger()
// falls back to 0 rather than starting the read out of bounds.
TEST(VoiceManagerTest, OutOfRangeStartFrameFallsBackToZero) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(10, 0, 100);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.start_frame = 10;  // == sample_frames, one past the last frame
    vm.Trigger(p);

    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), 0u);

    float out_l[1] = {0}, out_r[1] = {0};
    vm.Render(out_l, out_r, 1);
    EXPECT_NEAR(out_l[0], 0.0f, 1e-4f) << "first frame should be sample[0]";
}

TEST(VoiceManagerTest, StartFrameOffsetsInitialPlaybackPosition) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(10, 0, 100);  // sample[i] == i*100

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.start_frame = 5;
    vm.Trigger(p);

    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), 5u);

    float out_l[1] = {0};
    float out_r[1] = {0};
    vm.Render(out_l, out_r, 1);

    // First rendered sample should reflect sample[5], not sample[0].
    float expected = (500.0f / 32768.0f) * 0.5f;
    EXPECT_NEAR(out_l[0], expected, 1e-3f);
}

TEST(VoiceManagerTest, EndFrameTruncatesPlaybackRegion) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 0, 1);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    p.end_frame = 10;  // much shorter than the full 100-frame sample
    vm.Trigger(p);

    float out_l[64] = {0};
    float out_r[64] = {0};
    vm.Render(out_l, out_r, 64);

    EXPECT_EQ(vm.ActiveVoiceCount(), 0)
        << "voice should have released at end_frame=10, not played the full 100 frames";
}

// Regression for f09a423. The test above looks like it covers a trimmed
// region, but FlatParams sets release_s = 0, so the voice ends instantly and
// the release tail - the part that was broken - never renders at all.
//
// Pre-fix the tail clamped the read position against sample_frames rather than
// end_frame, so a trimmed sample played the audio AFTER the trim point for the
// whole release. The sample here is 30x louder past frame 10 so the defect is
// unmistakable in the output: peak 0.4577 pre-fix against 0.0153 post-fix.
TEST(VoiceManagerTest, ReleaseTailDoesNotPlayAudioPastATrimmedEndFrame) {
    VoiceManager vm;
    vm.Init(48000);

    std::vector<int16_t> sample(100);
    for (size_t i = 0; i < 10; ++i) {
        sample[i] = 1000;  // the audible region
    }
    for (size_t i = 10; i < sample.size(); ++i) {
        sample[i] = 30000;  // trimmed-off audio that must never be heard
    }

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.end_frame = 10;
    p.release_s = 0.5f;  // long tail, so the clamped read position matters
    vm.Trigger(p);

    float out_l[256] = {0};
    float out_r[256] = {0};
    vm.Render(out_l, out_r, 256);

    // Everything in the region is at amplitude 1000/32768, scaled by the
    // centre-pan gain. Anything approaching the 30000-valued frames is the bug.
    const float in_region_max = (1000.0f / 32768.0f);
    for (int i = 0; i < 256; ++i) {
        EXPECT_LE(std::fabs(out_l[i]), in_region_max + 1e-4f)
            << "frame " << i << " played audio from past end_frame";
    }
}

TEST(VoiceManagerTest, FilterAttenuatesHighFrequencyContent) {
    // A signal alternating +/-full-scale every sample is entirely
    // high-frequency (Nyquist); a lowpass filter should sharply attenuate
    // it, whereas a wide-open filter (FlatParams default) leaves it intact.
    constexpr size_t kFrames = 200;
    std::vector<int16_t> nyquist(kFrames);
    for (size_t i = 0; i < kFrames; ++i) {
        nyquist[i] = (i % 2 == 0) ? 32767 : -32768;
    }

    VoiceManager vm_open;
    vm_open.Init(48000);
    vm_open.Trigger(FlatParams(nyquist.data(), nyquist.size(), 60, 127, 0.5f));

    VoiceManager vm_filtered;
    vm_filtered.Init(48000);
    VoiceTriggerParams p = FlatParams(nyquist.data(), nyquist.size(), 60, 127, 0.5f);
    p.filter_cutoff_hz = 200.0f;  // well below Nyquist
    vm_filtered.Trigger(p);

    constexpr size_t kBlock = 64;
    float open_l[kBlock] = {0}, open_r[kBlock] = {0};
    float filt_l[kBlock] = {0}, filt_r[kBlock] = {0};
    vm_open.Render(open_l, open_r, kBlock);
    vm_filtered.Render(filt_l, filt_r, kBlock);

    // Compare peak-to-peak amplitude near the end of the block (past the
    // filter's initial transient) - the filtered signal must be
    // substantially smaller.
    float open_peak = 0.0f, filt_peak = 0.0f;
    for (size_t i = kBlock - 16; i < kBlock; ++i) {
        open_peak = std::max(open_peak, std::fabs(open_l[i]));
        filt_peak = std::max(filt_peak, std::fabs(filt_l[i]));
    }
    EXPECT_GT(open_peak, 0.1f);
    EXPECT_LT(filt_peak, open_peak * 0.5f)
        << "a 200Hz lowpass should substantially attenuate a Nyquist-rate signal";
}

TEST(VoiceManagerTest, EnvelopeRampsUpDuringAttack) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 32767, 0);  // long constant-value sample

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.attack_s = 0.01f;  // 480 samples @ 48kHz
    p.decay_s = 0.0f;
    p.sustain_level = 1.0f;
    p.release_s = 0.0f;
    vm.Trigger(p);

    float out_l[600] = {0};
    float out_r[600] = {0};
    vm.Render(out_l, out_r, 600);

    // Output should start near zero (attack just beginning) and be much
    // louder by the time attack has completed (past sample 480).
    EXPECT_LT(std::fabs(out_l[0]), std::fabs(out_l[599]));
    EXPECT_NEAR(out_l[599], 0.5f, 0.05f) << "should be near full amplitude once attack completes";
}

TEST(VoiceManagerTest, ReleasedVoiceEnvelopeDecaysTowardZero) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 32767, 0);

    VoiceTriggerParams p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.release_s = 0.01f;  // 480 samples
    vm.Trigger(p);

    // Run to full sustain first.
    float scratch_l[64] = {0}, scratch_r[64] = {0};
    vm.Render(scratch_l, scratch_r, 64);

    vm.Release(60);

    float out_l[600] = {0};
    float out_r[600] = {0};
    vm.Render(out_l, out_r, 600);

    EXPECT_GT(std::fabs(out_l[0]), std::fabs(out_l[599]))
        << "amplitude should be decaying during the release tail";
}

TEST(VoiceManagerTest, StereoSourceAveragesChannelsToMono) {
    VoiceManager vm;
    vm.Init(48000);
    // Interleaved stereo, 100 frames: L = 2000, R = 1000 -> mono avg 1500.
    std::vector<int16_t> sample(200);
    for (size_t f = 0; f < 100; ++f) {
        sample[f * 2] = 2000;
        sample[f * 2 + 1] = 1000;
    }
    VoiceTriggerParams p = FlatParams(sample.data(), 100, 60, 127, 0.5f);
    p.channels = 2;
    p.mono = true;
    vm.Trigger(p);

    float out_l[4] = {0}, out_r[4] = {0};
    vm.Render(out_l, out_r, 4);

    float expected = (1500.0f / 32768.0f) * 0.5f /*pan split*/;
    for (int i = 0; i < 4; ++i) {
        EXPECT_NEAR(out_l[i], expected, 1e-4f) << "sample " << i;
        EXPECT_NEAR(out_r[i], expected, 1e-4f) << "sample " << i;
    }
}

TEST(VoiceManagerTest, StereoSourceInterpolatesPerFrameNotPerValue) {
    VoiceManager vm;
    vm.Init(48000);
    // Stereo ramp on both channels: frame f holds value 100*f. Played one
    // octave up (increment 2.0), output sample i must read frame 2*i - if
    // the interleave stride were mishandled, values would come from the
    // wrong channel/frame and break the 200*i progression.
    std::vector<int16_t> sample(2 * 64);
    for (size_t f = 0; f < 64; ++f) {
        sample[f * 2] = static_cast<int16_t>(100 * f);
        sample[f * 2 + 1] = static_cast<int16_t>(100 * f);
    }
    VoiceTriggerParams p = FlatParams(sample.data(), 64, 72, 127, 0.0f);  // fully left
    p.root_note = 60;                                                     // +12 semitones = 2x
    p.channels = 2;
    vm.Trigger(p);

    float out_l[8] = {0}, out_r[8] = {0};
    vm.Render(out_l, out_r, 8);

    for (int i = 0; i < 8; ++i) {
        float expected = (200.0f * static_cast<float>(i)) / 32768.0f;
        EXPECT_NEAR(out_l[i], expected, 1e-3f) << "sample " << i;
    }
}

TEST(VoiceManagerTest, StopAllSilencesEveryVoiceImmediately) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 32767, 0);
    for (uint8_t n = 0; n < WAVEX_NUM_VOICE_INSTANCES; ++n) {
        vm.Trigger(
            FlatParams(sample.data(), sample.size(), static_cast<uint8_t>(60 + n), 127, 0.5f));
    }
    ASSERT_EQ(vm.ActiveVoiceCount(), WAVEX_NUM_VOICE_INSTANCES);

    vm.StopAll();

    EXPECT_EQ(vm.ActiveVoiceCount(), 0);
    float out_l[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    float out_r[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    vm.Render(out_l, out_r, 8);
    for (int i = 0; i < 8; ++i) {
        EXPECT_FLOAT_EQ(out_l[i], 0.0f);
        EXPECT_FLOAT_EQ(out_r[i], 0.0f);
    }
}

// HeldVoiceCount is the paraphonic envelope's gate (Stage A, item 5): only
// voices that are sounding AND not yet releasing count as held.
TEST(VoiceManagerTest, HeldVoiceCountExcludesReleasingVoices) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 0, 0);  // long enough not to auto-release

    auto p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.release_s = 1.0f;  // long release so the voice stays active after Release()
    vm.Trigger(p);
    p.note = 64;
    vm.Trigger(p);
    EXPECT_EQ(vm.HeldVoiceCount(), 2);
    EXPECT_EQ(vm.ActiveVoiceCount(), 2);

    vm.Release(64);
    // The released voice is still sounding (release tail) but no longer held.
    EXPECT_EQ(vm.HeldVoiceCount(), 1);
    EXPECT_EQ(vm.ActiveVoiceCount(), 2);

    vm.Release(60);
    EXPECT_EQ(vm.HeldVoiceCount(), 0);
    EXPECT_EQ(vm.ActiveVoiceCount(), 2);  // both in release tails

    vm.StopAll();
    EXPECT_EQ(vm.HeldVoiceCount(), 0);
    EXPECT_EQ(vm.ActiveVoiceCount(), 0);
}

// ---- Voice-model extensions (voice-model.md §3/§10) ----

// Helper: find the voice index currently playing `note` (first match), or -1.
// FindVoiceForNote returns int so it can signal "not found" as -1. VoiceAt
// does the narrowing once, after the caller's ASSERT_GE(idx, 0) has ruled
// that out, rather than casting at each use.
static const WaveX::AudioEngine::VoiceInstance& VoiceAt(const VoiceManager& vm, int idx) {
    return vm.GetVoiceInstance(static_cast<uint8_t>(idx));
}

static int FindVoiceForNote(const VoiceManager& vm, uint8_t note) {
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        const auto& v = vm.GetVoiceInstance(i);
        if (v.state != VoiceState::Idle && v.note == note)
            return i;
    }
    return -1;
}

TEST(VoiceManagerTest, GainMulScalesVelocityGain) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 1000, 0);
    auto p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.gain_mul = 0.5f;  // half gain
    vm.Trigger(p);

    // velocity 127 => base gain 1.0, × gain_mul 0.5 => 0.5.
    int idx = FindVoiceForNote(vm, 60);
    ASSERT_GE(idx, 0);
    EXPECT_FLOAT_EQ(VoiceAt(vm, idx).gain, 0.5f);
}

TEST(VoiceManagerTest, PitchRatioMulMultipliesIncrement) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 0, 1);
    auto p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.root_note = 60;          // base 12-TET ratio = 1.0
    p.pitch_ratio_mul = 2.0f;  // one octave up via the multiplier
    vm.Trigger(p);

    int idx = FindVoiceForNote(vm, 60);
    ASSERT_GE(idx, 0);
    EXPECT_FLOAT_EQ(VoiceAt(vm, idx).increment, 2.0f);
}

TEST(VoiceManagerTest, SlotAndChokeGroupAreStored) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 1000, 0);
    auto p = FlatParams(sample.data(), sample.size(), 42, 100, 0.5f);
    p.track = 3;
    p.choke_group = 2;
    vm.Trigger(p);

    int idx = FindVoiceForNote(vm, 42);
    ASSERT_GE(idx, 0);
    EXPECT_EQ(VoiceAt(vm, idx).track, 3);
    EXPECT_EQ(VoiceAt(vm, idx).choked_by, 2);  // a symmetric group chokes itself
}

// SFZ off_by: the open hat is choked by group 2 but chokes nothing itself.
TEST(VoiceManagerTest, ChokedByIsOneWay) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 1000, 0);
    auto open_hat = FlatParams(sample.data(), sample.size(), 46, 100, 0.5f);
    open_hat.choke_group = 0;
    open_hat.choked_by = 2;
    open_hat.release_s = 2.0f;
    auto closed_hat = FlatParams(sample.data(), sample.size(), 42, 100, 0.5f);
    closed_hat.choke_group = 2;
    closed_hat.choked_by = 0;
    closed_hat.release_s = 2.0f;

    vm.Trigger(closed_hat);
    vm.Trigger(open_hat);  // does not choke the closed hat
    const int closed_idx = FindVoiceForNote(vm, 42);
    const int open_idx = FindVoiceForNote(vm, 46);
    ASSERT_GE(closed_idx, 0);
    ASSERT_GE(open_idx, 0);
    EXPECT_FALSE(VoiceAt(vm, closed_idx).envelope.IsReleasing());

    vm.Trigger(closed_hat);  // chokes the open hat, and not itself
    EXPECT_TRUE(VoiceAt(vm, open_idx).envelope.IsReleasing());
    EXPECT_FALSE(VoiceAt(vm, closed_idx).envelope.IsReleasing());
}

TEST(VoiceManagerTest, ChokeGroupCutsOffPreviousVoiceInSameGroup) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 1000, 0);  // long, won't auto-release

    // Open hat: group 1, long release so it would otherwise ring.
    auto open_hat = FlatParams(sample.data(), sample.size(), 46, 100, 0.5f);
    open_hat.choke_group = 1;
    open_hat.release_s = 2.0f;
    vm.Trigger(open_hat);
    int open_idx = FindVoiceForNote(vm, 46);
    ASSERT_GE(open_idx, 0);
    EXPECT_EQ(vm.HeldVoiceCount(), 1);

    // Closed hat: same group 1 -> chokes the open hat into a fast release.
    auto closed_hat = FlatParams(sample.data(), sample.size(), 42, 100, 0.5f);
    closed_hat.choke_group = 1;
    vm.Trigger(closed_hat);

    // The open hat is now releasing (choked), the closed hat is held.
    EXPECT_TRUE(VoiceAt(vm, open_idx).envelope.IsReleasing());
    EXPECT_EQ(vm.HeldVoiceCount(), 1);  // only the closed hat is held
}

TEST(VoiceManagerTest, ChokeDoesNotAffectOtherGroups) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 1000, 0);

    auto g1 = FlatParams(sample.data(), sample.size(), 46, 100, 0.5f);
    g1.choke_group = 1;
    g1.release_s = 2.0f;
    vm.Trigger(g1);

    auto g2 = FlatParams(sample.data(), sample.size(), 50, 100, 0.5f);
    g2.choke_group = 2;  // different group
    vm.Trigger(g2);

    // Trigger another group-1 voice - only the first (group 1) is choked.
    auto g1b = FlatParams(sample.data(), sample.size(), 42, 100, 0.5f);
    g1b.choke_group = 1;
    vm.Trigger(g1b);

    int g2_idx = FindVoiceForNote(vm, 50);
    ASSERT_GE(g2_idx, 0);
    EXPECT_FALSE(VoiceAt(vm, g2_idx).envelope.IsReleasing());  // group 2 untouched
}

TEST(VoiceManagerTest, StopTrackStopsOnlyMatchingTrack) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 1000, 0);

    auto a = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    a.track = 1;
    vm.Trigger(a);
    auto b = FlatParams(sample.data(), sample.size(), 62, 100, 0.5f);
    b.track = 2;
    vm.Trigger(b);
    auto c = FlatParams(sample.data(), sample.size(), 64, 100, 0.5f);
    c.track = 1;
    vm.Trigger(c);
    EXPECT_EQ(vm.ActiveVoiceCount(), 3);

    vm.StopTrack(1);  // stops the two slot-1 voices, leaves slot 2
    EXPECT_EQ(vm.ActiveVoiceCount(), 1);
    int b_idx = FindVoiceForNote(vm, 62);
    EXPECT_GE(b_idx, 0);  // slot-2 voice survives
}

// Region fades on the RAM path (roadmap 1.5.6 item 3). The streaming audition
// and a note-triggered voice must agree about a sample's fades, or the editor
// would audition something a pad does not play - which is the same divergence
// SampleMetadata exists to close.
TEST(VoiceManagerFadeTest, RegionFadeRampsTheHeadOfTheSample) {
    // Constant full-scale source, so anything below full scale in the output
    // is the fade and nothing else.
    std::vector<int16_t> sample(4096, 16000);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);

    WaveX::AudioEngine::VoiceTriggerParams p;
    p.sample = sample.data();
    p.sample_frames = static_cast<uint32_t>(sample.size());
    p.sample_rate_hz = 48000;
    p.velocity = 127;
    p.pan = 0.5f;
    p.attack_s = 0.0f;  // isolate the fade from the ADSR
    p.decay_s = 0.0f;
    p.sustain_level = 1.0f;
    p.fade_in_ms = 10;  // 480 frames
    p.fade_out_ms = 0;
    vm.Trigger(p);

    std::vector<float> l(256), r(256);
    vm.Render(l.data(), r.data(), l.size());

    EXPECT_NEAR(l[0], 0.0f, 1e-4f) << "the first frame must start from silence";
    EXPECT_LT(l[10], l[100]) << "the fade must be rising";
    EXPECT_LT(l[100], l[250]);
}

TEST(VoiceManagerFadeTest, NoFadeRequestedMeansUnityNotSilence) {
    std::vector<int16_t> sample(4096, 16000);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);

    WaveX::AudioEngine::VoiceTriggerParams p;
    p.sample = sample.data();
    p.sample_frames = static_cast<uint32_t>(sample.size());
    p.sample_rate_hz = 48000;
    p.velocity = 127;
    p.pan = 0.5f;
    p.attack_s = 0.0f;
    p.decay_s = 0.0f;
    p.sustain_level = 1.0f;
    p.fade_in_ms = 0;
    p.fade_out_ms = 0;
    vm.Trigger(p);

    std::vector<float> l(16), r(16);
    vm.Render(l.data(), r.data(), l.size());
    EXPECT_GT(l[0], 0.1f) << "an absent fade must not mute the head";
}

// --- Live parameter edits (digital-voice-audition.md stage 1) --------------
//
// Before ApplyLiveParams existed, the per-voice filter and envelope were
// written once at Trigger() time, so nothing could change a voice that was
// already sounding. These pin the behaviour that makes "sweep the filter
// while a note plays" work, and the one case where it must NOT reach in.

namespace {

// A steady full-scale square at Nyquist - entirely high-frequency content, so
// a lowpass acting on it shows up as an amplitude drop.
std::vector<int16_t> NyquistTone(size_t frames) {
    std::vector<int16_t> s(frames);
    for (size_t i = 0; i < frames; ++i)
        s[i] = (i % 2 == 0) ? 32767 : -32768;
    return s;
}

float PeakOf(const std::vector<float>& v, size_t from) {
    float peak = 0.0f;
    for (size_t i = from; i < v.size(); ++i)
        peak = std::max(peak, std::fabs(v[i]));
    return peak;
}

}  // namespace

TEST(VoiceManagerLiveParamsTest, CutoffChangeReachesASoundingVoice) {
    const std::vector<int16_t> tone = NyquistTone(4096);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    vm.Trigger(FlatParams(tone.data(), static_cast<uint32_t>(tone.size()), 60, 127, 0.5f));

    // Wide open (FlatParams bypasses the filter): the tone passes.
    std::vector<float> l(64), r(64);
    vm.Render(l.data(), r.data(), l.size());
    const float open_peak = PeakOf(l, 48);
    ASSERT_GT(open_peak, 0.1f);

    // Close the filter on the ALREADY SOUNDING voice - no retrigger.
    WaveX::AudioEngine::VoiceLiveParams live;
    live.filter_cutoff_hz = 200.0f;
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});

    std::vector<float> l2(256), r2(256);
    vm.Render(l2.data(), r2.data(), l2.size());
    EXPECT_LT(PeakOf(l2, 192), open_peak * 0.5f)
        << "closing the cutoff must attenuate a voice that is already playing";
}

TEST(VoiceManagerLiveParamsTest, IdleVoicesAreUntouched) {
    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    WaveX::AudioEngine::VoiceLiveParams live;
    live.filter_cutoff_hz = 200.0f;
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});  // must not fault or wake anything
    EXPECT_EQ(vm.ActiveVoiceCount(), 0);
}

TEST(VoiceManagerLiveParamsTest, SustainChangeReachesASoundingVoice) {
    std::vector<int16_t> dc(8192, 20000);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    WaveX::AudioEngine::VoiceTriggerParams p =
        FlatParams(dc.data(), static_cast<uint32_t>(dc.size()), 60, 127, 0.5f);
    p.sustain_level = 1.0f;
    vm.Trigger(p);

    std::vector<float> l(64), r(64);
    vm.Render(l.data(), r.data(), l.size());
    const float full = PeakOf(l, 32);
    ASSERT_GT(full, 0.1f);

    WaveX::AudioEngine::VoiceLiveParams live;
    live.attack_s = 0.0f;
    live.decay_s = 0.0f;
    live.sustain_level = 0.25f;  // quarter level
    live.release_s = 0.0f;
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});

    std::vector<float> l2(256), r2(256);
    vm.Render(l2.data(), r2.data(), l2.size());
    EXPECT_LT(PeakOf(l2, 192), full * 0.5f)
        << "lowering sustain must be audible on a voice that is already playing";
}

// The important negative case. Choke() forces a ~5 ms release onto a voice and
// then releases it; if a live ADSR edit rewrote that release time mid-choke,
// the choked voice would get its full-length release back and an open hat
// would not cut off when the closed hat fired.
TEST(VoiceManagerLiveParamsTest, DoesNotResurrectAChokedVoicesReleaseTime) {
    std::vector<int16_t> dc(48000, 20000);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    WaveX::AudioEngine::VoiceTriggerParams p =
        FlatParams(dc.data(), static_cast<uint32_t>(dc.size()), 60, 127, 0.5f);
    p.choke_group = 1;
    p.release_s = 5.0f;  // a very long natural release
    vm.Trigger(p);

    // Render first so the envelope actually reaches its sustain level. Choking
    // a voice whose level is still 0 frees it on the next sample whatever its
    // release time is, which would make this test pass for the wrong reason.
    std::vector<float> warm(64), warm_r(64);
    vm.Render(warm.data(), warm_r.data(), warm.size());
    ASSERT_GT(PeakOf(warm, 32), 0.1f) << "voice should be sounding before the choke";

    vm.Choke(1, 0.005f);  // 5 ms forced release

    // A live edit arrives mid-choke asking for a long release again.
    WaveX::AudioEngine::VoiceLiveParams live;
    live.release_s = 5.0f;
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});

    // 5 ms at 48 kHz is 240 frames; render well past that.
    std::vector<float> l(2048), r(2048);
    vm.Render(l.data(), r.data(), l.size());
    EXPECT_EQ(vm.ActiveVoiceCount(), 0)
        << "a live ADSR edit must not extend a choked voice's forced release";
}

TEST(VoiceManagerLiveParamsTest, FilterStillTracksThroughTheReleaseTail) {
    // Filter edits, unlike envelope edits, SHOULD reach a releasing voice - a
    // sweep that stopped at note-off would sound like the filter jammed.
    const std::vector<int16_t> tone = NyquistTone(48000);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    WaveX::AudioEngine::VoiceTriggerParams p =
        FlatParams(tone.data(), static_cast<uint32_t>(tone.size()), 60, 127, 0.5f);
    p.release_s = 2.0f;  // long tail so the voice stays alive while we look
    vm.Trigger(p);

    std::vector<float> warm(64), warm_r(64);
    vm.Render(warm.data(), warm_r.data(), warm.size());
    const float open_peak = PeakOf(warm, 48);
    ASSERT_GT(open_peak, 0.1f);

    vm.Release(60);
    ASSERT_EQ(vm.ActiveVoiceCount(), 1) << "voice should still be in its release tail";

    WaveX::AudioEngine::VoiceLiveParams live;
    live.filter_cutoff_hz = 200.0f;
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});

    std::vector<float> l(256), r(256);
    vm.Render(l.data(), r.data(), l.size());
    EXPECT_LT(PeakOf(l, 192), open_peak * 0.5f)
        << "a filter sweep must stay audible through the release tail";
}

TEST(VoiceManagerVoiceTest, ReleaseTrackReleasesLayersButNotOtherTracksOrOneShots) {
    std::vector<int16_t> sample(48000, 12000);
    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);

    auto layer_a = FlatParams(sample.data(), static_cast<uint32_t>(sample.size()), 60, 127, 0.5f);
    layer_a.track = 2;
    layer_a.trigger_note = 36;
    layer_a.release_s = 1.0f;
    vm.Trigger(layer_a);

    auto layer_b = layer_a;
    vm.Trigger(layer_b);

    auto other_slot = layer_a;
    other_slot.track = 3;
    vm.Trigger(other_slot);

    auto one_shot = layer_a;
    one_shot.one_shot = true;
    vm.Trigger(one_shot);

    ASSERT_EQ(vm.ActiveVoiceCount(), 4);
    vm.ReleaseTrack(36, 2);

    EXPECT_TRUE(vm.GetVoiceInstance(0).envelope.IsReleasing());
    EXPECT_TRUE(vm.GetVoiceInstance(1).envelope.IsReleasing());
    EXPECT_FALSE(vm.GetVoiceInstance(2).envelope.IsReleasing()) << "slot 3 must be untouched";
    EXPECT_FALSE(vm.GetVoiceInstance(3).envelope.IsReleasing()) << "one-shot zone ignores note-off";
}

// Regression: s_voice_manager lives in .dtcmram_bss, which is (NOLOAD) and is
// zeroed at startup - no constructor and no default member initializer ever
// runs on it. Init() is therefore the ONLY thing that can establish a non-zero
// default, and a member added without extending Init() silently becomes 0.
//
// That is not hypothetical: live_pitch_scale_ defaulted to 1.0f, never ran, and
// zeroed meant every Trigger() computed increment = base_increment * 0. The
// phase then never advanced, so every voice froze on one sample and both the
// keyboard and the edit page's audition went silent.
//
// This test recreates the zeroed section on the host so the invariant is
// checkable without a bench.
TEST(VoiceManagerLiveParamsTest, InitEstablishesDefaultsFromZeroedMemory) {
    std::vector<int16_t> tone(4096);
    for (size_t i = 0; i < tone.size(); ++i) {
        tone[i] = static_cast<int16_t>((i % 64) * 500 - 16000);
    }

    WaveX::AudioEngine::VoiceManager vm;
    // Simulate .dtcmram_bss: every byte zero, no initializers having run.
    std::memset(static_cast<void*>(&vm), 0, sizeof(vm));
    vm.Init(48000);

    vm.Trigger(FlatParams(tone.data(), static_cast<uint32_t>(tone.size()), 60, 127, 0.5f));

    std::vector<float> l(64), r(64);
    vm.Render(l.data(), r.data(), l.size());

    // A frozen phase re-reads frame 0 forever, so the block is a constant. Any
    // real playback varies. This catches the whole class of bug, not just the
    // one member that caused it.
    bool varies = false;
    for (size_t i = 1; i < l.size(); ++i) {
        if (std::fabs(l[i] - l[0]) > 1.0e-6f) {
            varies = true;
            break;
        }
    }
    EXPECT_TRUE(varies) << "playback froze on one sample: a DTCM-resident member "
                           "with a non-zero default is not being set by Init()";
}

// --- per-track mixer application (roadmap Phase 2.5 item 2) ----------------
//
// The mixer folds into the voice's existing gain/pan once per block. These
// pin that it applies at all, that it is scoped to the voice's slot, and that
// an unbound mixer reproduces the old behaviour exactly - the last being what
// lets every test above keep asserting an unmixed sum.

namespace {

// A short, loud, DC-valued mono sample makes the rendered level trivially
// predictable, so a gain change shows up as an exact ratio.
std::vector<int16_t> DcSample(size_t frames, int16_t value) {
    return std::vector<int16_t>(frames, value);
}

float PeakAbs(const float* buf, size_t n) {
    float peak = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float a = buf[i] < 0.0f ? -buf[i] : buf[i];
        if (a > peak) {
            peak = a;
        }
    }
    return peak;
}

WaveX::AudioEngine::VoiceTriggerParams DcTrigger(const std::vector<int16_t>& data, uint8_t slot) {
    WaveX::AudioEngine::VoiceTriggerParams p;
    p.sample = data.data();
    p.sample_frames = static_cast<uint32_t>(data.size());
    p.channels = 1;
    p.sample_rate_hz = 48000;
    p.note = 60;
    p.root_note = 60;
    p.velocity = 127;
    p.track = slot;
    p.pan = 0.5f;
    p.attack_s = 0.0f;
    p.decay_s = 0.0f;
    p.sustain_level = 1.0f;
    p.release_s = 0.1f;
    p.filter_cutoff_hz = 20000.0f;
    return p;
}

}  // namespace

TEST(VoiceManagerTrackMix, NoMixerReproducesTheUnmixedSum) {
    const auto data = DcSample(512, 16000);
    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    vm.Trigger(DcTrigger(data, 0));

    float l[64], r[64];
    vm.Render(l, r, 64);
    const float baseline = PeakAbs(l, 64);
    ASSERT_GT(baseline, 0.0f);

    // Binding a default mixer must not change a single sample.
    WaveX::Mix::TrackMixer mixer;
    mixer.SetSampleRate(48000.0f);
    WaveX::AudioEngine::VoiceManager vm2;
    vm2.Init(48000);
    vm2.SetTrackMixer(&mixer);
    vm2.Trigger(DcTrigger(data, 0));
    float l2[64], r2[64];
    vm2.Render(l2, r2, 64);
    EXPECT_NEAR(PeakAbs(l2, 64), baseline, 1e-6f);
}

TEST(VoiceManagerTrackMix, TrackGainScalesTheVoice) {
    // Two voices in identical state rendering the SAME block, differing only
    // in track gain. Comparing consecutive blocks of one voice instead would
    // fold in the filter settling and the envelope, which move between block 1
    // and block 2 for reasons that have nothing to do with the mixer - that is
    // how the first version of this test failed against correct code.
    const auto data = DcSample(512, 16000);

    WaveX::Mix::TrackMixer unity;
    unity.SetSampleRate(48000.0f);
    WaveX::AudioEngine::VoiceManager vm_full;
    vm_full.Init(48000);
    vm_full.SetTrackMixer(&unity);
    vm_full.Trigger(DcTrigger(data, 0));

    WaveX::Mix::TrackMixer halved;
    halved.SetSampleRate(48000.0f);
    halved.SetGain(0, 0.5f);
    WaveX::AudioEngine::VoiceManager vm_half;
    vm_half.Init(48000);
    vm_half.SetTrackMixer(&halved);
    vm_half.Trigger(DcTrigger(data, 0));

    float lf[64], rf[64], lh[64], rh[64];
    vm_full.Render(lf, rf, 64);
    vm_half.Render(lh, rh, 64);

    const float full = PeakAbs(lf, 64);
    ASSERT_GT(full, 0.0f);
    EXPECT_NEAR(PeakAbs(lh, 64), full * 0.5f, 1e-5f);
}

// Scoping is the point of a per-track mixer: turning track 0 down must not
// touch a voice playing on track 1.
TEST(VoiceManagerTrackMix, GainIsScopedToTheVoiceSlot) {
    const auto data = DcSample(512, 16000);
    WaveX::Mix::TrackMixer mixer;
    mixer.SetSampleRate(48000.0f);
    mixer.SetGain(0, 0.0f);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    vm.SetTrackMixer(&mixer);
    vm.Trigger(DcTrigger(data, 1));  // plays on track 1

    float l[64], r[64];
    vm.Render(l, r, 64);
    EXPECT_GT(PeakAbs(l, 64), 0.0f) << "track 0's gain silenced a track 1 voice";
}

TEST(VoiceManagerTrackMix, MuteRampReachesSilenceRatherThanCuttingAbruptly) {
    const auto data = DcSample(48000, 16000);
    WaveX::Mix::TrackMixer mixer;
    mixer.SetSampleRate(48000.0f);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    vm.SetTrackMixer(&mixer);
    vm.Trigger(DcTrigger(data, 2));

    float l[48], r[48];
    vm.Render(l, r, 48);
    ASSERT_GT(PeakAbs(l, 48), 0.0f);

    mixer.SetMute(2, true);
    // First block after the mute must be attenuated but not yet silent - that
    // is what "ramp" means, and a hard cut would fail here.
    mixer.Tick(48);
    vm.Render(l, r, 48);
    const float during = PeakAbs(l, 48);
    EXPECT_GT(during, 0.0f) << "mute cut instantly instead of ramping";

    for (int i = 0; i < 10; ++i) {
        mixer.Tick(48);
        vm.Render(l, r, 48);
    }
    EXPECT_NEAR(PeakAbs(l, 48), 0.0f, 1e-6f) << "mute never reached silence";
}

TEST(VoiceManagerTrackMix, PanOffsetShiftsTheStereoBalance) {
    const auto data = DcSample(512, 16000);
    WaveX::Mix::TrackMixer mixer;
    mixer.SetSampleRate(48000.0f);

    WaveX::AudioEngine::VoiceManager vm;
    vm.Init(48000);
    vm.SetTrackMixer(&mixer);
    vm.Trigger(DcTrigger(data, 0));  // centred

    float l[64], r[64];
    vm.Render(l, r, 64);
    EXPECT_NEAR(PeakAbs(l, 64), PeakAbs(r, 64), 1e-5f) << "centred voice was not balanced";

    mixer.SetPanOffset(0, 1.0f);  // hard right
    vm.Render(l, r, 64);
    EXPECT_NEAR(PeakAbs(l, 64), 0.0f, 1e-6f);
    EXPECT_GT(PeakAbs(r, 64), 0.0f);
}

// --- Modulation-matrix control tick (VoiceInstance::SetBlockModulation(),
// VoiceManager::TickModulation() - param-locks-and-modulation.md §3) --------
//
// EvaluateModMatrix() itself is pure and already covered by mod_matrix_test.cpp;
// these pin the wiring specific to VoiceManager: TickModulation() reaching a
// sounding voice's actual increment/filter/gain/pan, per-trigger sources
// staying constant across ticks instead of being read from the global
// snapshot, a stolen voice not inheriting the previous note's modulation, and
// modulation staying audible through the release tail - the same guarantee
// ApplyLiveParams's filter path already gives.
//
// TickModulation() takes a ModSlotResolver rather than a slots array
// directly - per-voice scoping (§9 stage 4) means it looks up each
// voice's OWN voice's slots via VoiceInstance::slot. Every test below uses one
// resolver that ignores the slot argument and always returns the same
// fixed-size array - these tests aren't exercising per-voice scoping
// (that's voice_test.cpp/sfz_loader's job), just the matrix wiring
// itself, so one shared array is the simplest stand-in for "this voice's
// voice".

namespace {
const WaveX::AudioEngine::ModSlot* SingleModSlotArray(const void* ctx, uint8_t /*slot*/) {
    return static_cast<const WaveX::AudioEngine::ModSlot*>(ctx);
}
}  // namespace

TEST(VoiceManagerModulationTest, PitchDestinationShiftsIncrementEachTick) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 0, 1);
    auto p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.root_note = 60;  // base increment 1.0
    vm.Trigger(p);
    int idx = FindVoiceForNote(vm, 60);
    ASSERT_GE(idx, 0);
    ASSERT_FLOAT_EQ(VoiceAt(vm, idx).increment, 1.0f);

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    slots[0].dest = WaveX::AudioEngine::DEST_PITCH;
    slots[0].depth = 32767;  // full depth
    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(mod_resolver, global, 48);

    // SetBlockModulation() only writes the multiplier - it's Render() that
    // recomputes .increment from it, once per block, per §3 ("applied at the
    // top of its render slice").
    std::vector<float> l(8), r(8);
    vm.Render(l.data(), r.data(), l.size());

    const float expected = std::pow(2.0f, WaveX::AudioEngine::kModPitchSemitones / 12.0f);
    EXPECT_NEAR(VoiceAt(vm, idx).increment, expected, 1e-5f);
}

TEST(VoiceManagerModulationTest, CutoffDestinationAttenuatesASoundingVoice) {
    // An 8kHz square wave - well below the 20kHz open base cutoff (passes
    // through largely intact) but well above the fully-modulated 1250Hz
    // cutoff (20000 * 2^-4, the full-depth multiplier below), so it's
    // attenuated hard once modulation closes the filter.
    //
    // A literal Nyquist-rate probe (NyquistTone, used elsewhere in this file
    // against a hard bypass-vs-200Hz comparison) is too extreme here: this
    // engine's SVF already crushes it to near-silence at ANY real
    // (non-bypass) cutoff, including 20kHz, leaving no room to see whether
    // modulation moved anything at all.
    constexpr size_t kFrames = 4096;
    std::vector<int16_t> tone(kFrames);
    for (size_t i = 0; i < kFrames; ++i) {
        tone[i] = ((i / 3) % 2 == 0) ? 32767 : -32768;  // period 6 samples @ 48kHz = 8kHz
    }

    VoiceManager vm;
    vm.Init(48000);
    auto p = FlatParams(tone.data(), static_cast<uint32_t>(tone.size()), 60, 127, 0.5f);
    // FlatParams's own cutoff is a deliberate bypass value (1e6 Hz, safely at
    // or above Nyquist at any sample rate) so unrelated tests aren't affected
    // by the filter at all. Use the class's own "effectively open" default
    // instead, which the modulated multiplier below can actually pull down
    // into the audible range - 1e6 * 2^-4 is still 62.5 kHz, still clamped to
    // the same bypass behaviour as 1e6 itself.
    p.filter_cutoff_hz = 20000.0f;
    vm.Trigger(p);

    std::vector<float> l(64), r(64);
    vm.Render(l.data(), r.data(), l.size());
    const float open_peak = PeakOf(l, 48);
    ASSERT_GT(open_peak, 0.1f);

    // A full-negative-depth slot brings the modulated cutoff down to
    // base_cutoff_hz * 2^-4 = 1250 Hz, closing the filter on an
    // already-sounding voice with no retrigger.
    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    slots[0].dest = WaveX::AudioEngine::DEST_CUTOFF;
    slots[0].depth = -32767;
    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(mod_resolver, global, 48);

    std::vector<float> l2(256), r2(256);
    vm.Render(l2.data(), r2.data(), l2.size());
    EXPECT_LT(PeakOf(l2, 192), open_peak * 0.5f)
        << "a cutoff-destination slot must reach a voice already sounding";
}

TEST(VoiceManagerModulationTest, CutoffSweptPastNyquistKeepsFiltering) {
    // 20 kHz opened four octaves would be 320 kHz, past Nyquist; it holds
    // just below instead of snapping to the bypass, so a Nyquist-rate tone
    // stays crushed as it was at 20 kHz.
    const std::vector<int16_t> tone = NyquistTone(4096);
    VoiceManager vm;
    vm.Init(48000);
    auto p = FlatParams(tone.data(), static_cast<uint32_t>(tone.size()), 60, 127, 0.5f);
    p.filter_cutoff_hz = 20000.0f;
    vm.Trigger(p);
    std::vector<float> l(256), r(256);
    vm.Render(l.data(), r.data(), l.size());
    const float static_peak = PeakOf(l, 192);

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    slots[0].dest = WaveX::AudioEngine::DEST_CUTOFF;
    slots[0].depth = 32767;
    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(mod_resolver, global, 48);

    std::vector<float> l2(256), r2(256);
    vm.Render(l2.data(), r2.data(), l2.size());
    EXPECT_LT(PeakOf(l2, 192), 0.1f) << "static peak " << static_peak;
}

TEST(VoiceManagerModulationTest, GainDestinationScalesTheVoice) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 1000, 0);
    vm.Trigger(FlatParams(sample.data(), sample.size(), 60, 127, 0.5f));
    int idx = FindVoiceForNote(vm, 60);
    ASSERT_GE(idx, 0);

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    slots[0].dest = WaveX::AudioEngine::DEST_GAIN;
    slots[0].depth = -16384;  // depth ~ -0.5 -> gain_mul ~0.5
    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(mod_resolver, global, 48);

    // Unlike pitch/cutoff, gain (and pan) are read directly from the voice
    // every Render() call rather than recomputed into cached state, so the
    // multiplier itself is the thing to check - it's exactly what Render()'s
    // `gain = v.gain * v.mod_gain_mul` reads. A rendered-audio comparison
    // here would also be measuring the SVF's own settling transient between
    // two separate Render() calls, which is not what this test is about.
    EXPECT_NEAR(VoiceAt(vm, idx).mod_gain_mul, 1.0f - (16384.0f / 32767.0f), 1e-4f);
}

TEST(VoiceManagerModulationTest, PanDestinationShiftsTheStereoBalance) {
    const auto data = DcSample(512, 16000);
    VoiceManager vm;
    vm.Init(48000);
    vm.Trigger(DcTrigger(data, 0));  // centred (pan 0.5)

    float l[64], r[64];
    vm.Render(l, r, 64);
    EXPECT_NEAR(PeakAbs(l, 64), PeakAbs(r, 64), 1e-5f) << "centred voice was not balanced";

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    slots[0].dest = WaveX::AudioEngine::DEST_PAN;
    slots[0].depth = 32767;  // full positive -> pan_offset +1 (hard right)
    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(mod_resolver, global, 48);

    vm.Render(l, r, 64);
    EXPECT_NEAR(PeakAbs(l, 64), 0.0f, 1e-6f);
    EXPECT_GT(PeakAbs(r, 64), 0.0f);
}

TEST(VoiceManagerModulationTest, VelocityAndNoteAreSampledOnceAtTriggerNotFromTheGlobalSnapshot) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 0, 1);
    auto p = FlatParams(sample.data(), sample.size(), 60, 64, 0.5f);  // velocity 64
    p.root_note = 60;
    vm.Trigger(p);
    int idx = FindVoiceForNote(vm, 60);
    ASSERT_GE(idx, 0);

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_VELOCITY;
    slots[0].dest = WaveX::AudioEngine::DEST_PITCH;
    slots[0].depth = 32767;
    // The global snapshot's own velocity field must be ignored - TickModulation
    // substitutes each voice's own sampled velocity in its place.
    WaveX::AudioEngine::ModSources global;
    global.velocity = 0.0f;
    vm.TickModulation(mod_resolver, global, 48);
    std::vector<float> l(8), r(8);
    vm.Render(l.data(), r.data(), l.size());

    const float voice_velocity = 64.0f / 127.0f;
    const float expected =
        std::pow(2.0f, (voice_velocity * WaveX::AudioEngine::kModPitchSemitones) / 12.0f);
    EXPECT_NEAR(VoiceAt(vm, idx).increment, expected, 1e-5f);
}

TEST(VoiceManagerModulationTest,
     StealingResetsModulationSoTheNewNoteDoesNotInheritTheOldOnesSweep) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 0, 0);  // long, won't auto-release

    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i) {
        auto p = FlatParams(sample.data(), sample.size(), static_cast<uint8_t>(60 + i), 100, 0.5f);
        p.release_s = 5.0f;
        vm.Trigger(p);
    }

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    slots[0].dest = WaveX::AudioEngine::DEST_PITCH;
    slots[0].depth = 32767;
    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(mod_resolver, global, 48);  // every voice now has mod_pitch_mul != 1.0
    std::vector<float> warm(8), warm_r(8);
    vm.Render(warm.data(), warm_r.data(), warm.size());  // recomputes .increment from it

    int stolen_idx = FindVoiceForNote(vm, 60);  // oldest -> next to be stolen
    ASSERT_GE(stolen_idx, 0);
    ASSERT_NE(VoiceAt(vm, stolen_idx).increment, 1.0f)
        << "test setup: the voice about to be stolen must actually be modulated";

    // A 9th trigger steals the oldest voice WITHOUT another TickModulation call
    // in between - the ordering a stray note-on between control ticks would
    // produce on hardware.
    auto ninth = FlatParams(sample.data(), sample.size(), 70, 100, 0.5f);
    ninth.root_note = 70;  // base increment 1.0, easy to check against
    vm.Trigger(ninth);

    int idx = FindVoiceForNote(vm, 70);
    ASSERT_GE(idx, 0);
    EXPECT_FLOAT_EQ(VoiceAt(vm, idx).increment, 1.0f)
        << "a stolen voice must not render its first block with the previous "
           "note's modulation still applied";
}

TEST(VoiceManagerModulationTest, ModulationStaysAudibleThroughTheReleaseTail) {
    // Same 8kHz probe as CutoffDestinationAttenuatesASoundingVoice, for the
    // same reason - a literal Nyquist tone would already be crushed by the
    // 20kHz open base cutoff before modulation gets involved.
    constexpr size_t kFrames = 48000;
    std::vector<int16_t> tone(kFrames);
    for (size_t i = 0; i < kFrames; ++i) {
        tone[i] = ((i / 3) % 2 == 0) ? 32767 : -32768;
    }

    VoiceManager vm;
    vm.Init(48000);
    auto p = FlatParams(tone.data(), static_cast<uint32_t>(tone.size()), 60, 127, 0.5f);
    p.filter_cutoff_hz = 20000.0f;  // see CutoffDestinationAttenuatesASoundingVoice
    p.release_s = 2.0f;
    vm.Trigger(p);

    std::vector<float> warm(64), warm_r(64);
    vm.Render(warm.data(), warm_r.data(), warm.size());
    const float open_peak = PeakOf(warm, 48);
    ASSERT_GT(open_peak, 0.1f);

    vm.Release(60);
    ASSERT_EQ(vm.ActiveVoiceCount(), 1) << "voice should still be in its release tail";

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    slots[0].dest = WaveX::AudioEngine::DEST_CUTOFF;
    slots[0].depth = -32767;
    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(mod_resolver, global, 48);

    std::vector<float> l(256), r(256);
    vm.Render(l.data(), r.data(), l.size());
    EXPECT_LT(PeakOf(l, 192), open_peak * 0.5f)
        << "cutoff modulation must stay audible through the release tail";
}

TEST(VoiceManagerModulationTest, IdleVoicesAreUntouched) {
    VoiceManager vm;
    vm.Init(48000);
    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    slots[0].dest = WaveX::AudioEngine::DEST_CUTOFF;
    slots[0].depth = 32767;
    WaveX::AudioEngine::ModSources global;
    vm.TickModulation(mod_resolver, global, 48);  // must not fault or wake anything
    EXPECT_EQ(vm.ActiveVoiceCount(), 0);
}

// The mod matrix is voice-scoped (§3): two voices from different
// voice slots must be modulated independently. This is the behavior
// the ModSlotResolver indirection exists for (§9 stage 4) - the earlier
// tests above all use one resolver that ignores `slot` and always returns
// the same array, which would pass even if per-voice scoping were
// silently broken. This one actually resolves differently per voice.
TEST(VoiceManagerModulationTest, DifferentVoiceSlotsGetIndependentModulation) {
    static WaveX::AudioEngine::ModSlot s_slot0[WaveX::AudioEngine::kMaxModSlots];
    static WaveX::AudioEngine::ModSlot s_slot1[WaveX::AudioEngine::kMaxModSlots];
    s_slot0[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    s_slot0[0].dest = WaveX::AudioEngine::DEST_PITCH;
    s_slot0[0].depth = 32767;  // voice slot 0: full pitch-up
    // s_slot1 stays all-default (identity) - voice slot 1 modulates nothing.

    struct PerVoiceResolver {
        static const WaveX::AudioEngine::ModSlot* Resolve(const void*, uint8_t slot) {
            return slot == 0 ? s_slot0 : s_slot1;
        }
    };
    const WaveX::AudioEngine::ModSlotResolver resolver{nullptr, &PerVoiceResolver::Resolve};

    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 0, 1);
    auto note_a = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    note_a.root_note = 60;
    note_a.track = 0;
    vm.Trigger(note_a);
    auto note_b = FlatParams(sample.data(), sample.size(), 64, 127, 0.5f);
    note_b.root_note = 64;
    note_b.track = 1;
    vm.Trigger(note_b);

    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(resolver, global, 48);
    std::vector<float> l(8), r(8);
    vm.Render(l.data(), r.data(), l.size());  // recomputes .increment

    int idx_a = FindVoiceForNote(vm, 60);
    int idx_b = FindVoiceForNote(vm, 64);
    ASSERT_GE(idx_a, 0);
    ASSERT_GE(idx_b, 0);
    const float expected_pitch_up = std::pow(2.0f, WaveX::AudioEngine::kModPitchSemitones / 12.0f);
    EXPECT_NEAR(VoiceAt(vm, idx_a).increment, expected_pitch_up, 1e-5f)
        << "voice slot 0's voice should be pitched up by its own matrix";
    EXPECT_FLOAT_EQ(VoiceAt(vm, idx_b).increment, 1.0f)
        << "voice slot 1's voice must not inherit slot 0's modulation";
}

// Layers of one stacked Preset share a Track but not a Voice: the resolver is
// keyed by (Track, layer), so each layer's instance runs its own mod matrix.
TEST(VoiceManagerModulationTest, LayersOfOneTrackGetTheirOwnVoicesModulation) {
    static WaveX::AudioEngine::ModSlot s_layer0[WaveX::AudioEngine::kMaxModSlots];
    static WaveX::AudioEngine::ModSlot s_layer1[WaveX::AudioEngine::kMaxModSlots];
    s_layer0[0].source = WaveX::AudioEngine::SRC_MACRO_1;
    s_layer0[0].dest = WaveX::AudioEngine::DEST_PITCH;
    s_layer0[0].depth = 32767;  // layer 0's Voice: full pitch-up
    // s_layer1 stays identity: layer 1's Voice routes nothing.

    struct PerLayerResolver {
        static const WaveX::AudioEngine::ModSlot* Resolve(const void*, uint8_t, uint8_t layer) {
            return layer == 0 ? s_layer0 : s_layer1;
        }
    };
    const WaveX::AudioEngine::ModSlotResolver resolver{
        nullptr, nullptr, &PerLayerResolver::Resolve};

    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(100, 0, 1);
    auto note_a = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    note_a.root_note = 60;
    note_a.track = 2;
    note_a.layer = 0;
    vm.Trigger(note_a);
    auto note_b = FlatParams(sample.data(), sample.size(), 64, 127, 0.5f);
    note_b.root_note = 64;
    note_b.track = 2;
    note_b.layer = 1;
    vm.Trigger(note_b);

    WaveX::AudioEngine::ModSources global;
    global.macro[0] = 1.0f;
    vm.TickModulation(resolver, global, 48);
    std::vector<float> l(8), r(8);
    vm.Render(l.data(), r.data(), l.size());

    const int idx_a = FindVoiceForNote(vm, 60);
    const int idx_b = FindVoiceForNote(vm, 64);
    ASSERT_GE(idx_a, 0);
    ASSERT_GE(idx_b, 0);
    const float expected_pitch_up = std::pow(2.0f, WaveX::AudioEngine::kModPitchSemitones / 12.0f);
    EXPECT_NEAR(VoiceAt(vm, idx_a).increment, expected_pitch_up, 1e-5f);
    EXPECT_FLOAT_EQ(VoiceAt(vm, idx_b).increment, 1.0f)
        << "layer 1 must not inherit layer 0's matrix";
}

// --- Second envelope / SRC_ENV_FILTER (param-locks-and-modulation.md §4) ---

TEST(VoiceManagerModulationTest, SecondEnvelopeAdvancesByTheWholeBlockNotOneSample) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 0, 0);
    auto p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.filter_env_attack_s = 0.01f;  // 480 samples
    p.filter_env_decay_s = 0.0f;
    p.filter_env_sustain_level = 1.0f;
    p.filter_env_release_s = 0.1f;
    vm.Trigger(p);
    int idx = FindVoiceForNote(vm, 60);
    ASSERT_GE(idx, 0);
    ASSERT_NEAR(VoiceAt(vm, idx).env2.Level(), 0.0f, 1e-6f);

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{
        slots, &SingleModSlotArray};  // no slot needed - just advancing env2
    WaveX::AudioEngine::ModSources global;
    vm.TickModulation(mod_resolver, global, 48);  // one block

    // Reference: an identical envelope, advanced 48 samples via Process().
    WaveX::AudioEngine::Envelope reference;
    reference.Init(48000);
    reference.SetParams(0.01f, 0.0f, 1.0f, 0.1f);
    reference.Retrigger();
    float expected = 0.0f;
    for (int i = 0; i < 48; ++i)
        expected = reference.Process();

    EXPECT_GT(VoiceAt(vm, idx).env2.Level(), 0.0f) << "should have advanced past 0";
    EXPECT_NEAR(VoiceAt(vm, idx).env2.Level(), expected, 1e-5f);
}

TEST(VoiceManagerModulationTest, EnvFilterSourceReachesADestinationThroughAModSlot) {
    const auto data = DcSample(512, 16000);
    VoiceManager vm;
    vm.Init(48000);
    auto p = DcTrigger(data, 0);
    p.filter_env_attack_s = 0.0f;  // instant, so one tick reaches sustain
    p.filter_env_decay_s = 0.0f;
    p.filter_env_sustain_level = 1.0f;
    vm.Trigger(p);

    float l[64], r[64];
    vm.Render(l, r, 64);
    EXPECT_NEAR(PeakAbs(l, 64), PeakAbs(r, 64), 1e-5f) << "centred voice was not balanced";

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    slots[0].source = WaveX::AudioEngine::SRC_ENV_FILTER;
    slots[0].dest = WaveX::AudioEngine::DEST_PAN;
    slots[0].depth = 32767;  // full positive -> pan_offset +1 once env2 is at 1.0
    WaveX::AudioEngine::ModSources global;
    vm.TickModulation(mod_resolver, global, 48);

    vm.Render(l, r, 64);
    EXPECT_NEAR(PeakAbs(l, 64), 0.0f, 1e-6f);
    EXPECT_GT(PeakAbs(r, 64), 0.0f);
}

TEST(VoiceManagerModulationTest, EnvFilterReleasesWithTheVoiceButOutlivesNeitherNorBlocksIt) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 0, 0);
    auto p = FlatParams(sample.data(), sample.size(), 60, 127, 0.5f);
    p.filter_env_attack_s = 0.0f;
    p.filter_env_decay_s = 0.0f;
    p.filter_env_sustain_level = 1.0f;
    p.filter_env_release_s = 0.01f;  // 480 samples - short
    p.release_s = 2.0f;              // amp envelope's release is much longer
    vm.Trigger(p);
    int idx = FindVoiceForNote(vm, 60);
    ASSERT_GE(idx, 0);

    WaveX::AudioEngine::ModSlot slots[WaveX::AudioEngine::kMaxModSlots];
    const WaveX::AudioEngine::ModSlotResolver mod_resolver{slots, &SingleModSlotArray};
    WaveX::AudioEngine::ModSources global;
    vm.TickModulation(mod_resolver, global, 8);  // instant attack/decay -> sustain
    ASSERT_NEAR(VoiceAt(vm, idx).env2.Level(), 1.0f, 1e-6f);

    vm.Release(60);
    EXPECT_TRUE(VoiceAt(vm, idx).env2.IsReleasing())
        << "env2 must release alongside env1, not just the audio envelope";

    vm.TickModulation(mod_resolver, global, 480);  // past env2's own release
    EXPECT_TRUE(VoiceAt(vm, idx).env2.IsIdle());
    EXPECT_EQ(vm.ActiveVoiceCount(), 1)
        << "the voice itself must still be sounding - its own release is much longer";
}

TEST(VoiceManagerModulationTest, ChokeForcesEnvFilterIntoAFastReleaseToo) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 1000, 0);

    auto open_hat = FlatParams(sample.data(), sample.size(), 46, 100, 0.5f);
    open_hat.choke_group = 1;
    open_hat.release_s = 2.0f;
    open_hat.filter_env_release_s = 2.0f;  // would otherwise ring long after the choke
    vm.Trigger(open_hat);
    int open_idx = FindVoiceForNote(vm, 46);
    ASSERT_GE(open_idx, 0);

    auto closed_hat = FlatParams(sample.data(), sample.size(), 42, 100, 0.5f);
    closed_hat.choke_group = 1;
    vm.Trigger(closed_hat);  // chokes the open hat

    EXPECT_TRUE(VoiceAt(vm, open_idx).env2.IsReleasing())
        << "choke must force env2's release the same way it already forces env1's";
}

// Same DTCM hazard InitEstablishesDefaultsFromZeroedMemory pins for
// live_pitch_scale_: rng_ needs Init() to set its non-zero seed, or a zeroed
// xorshift state (a fixed point at 0) samples the same -1.0f for SRC_RANDOM
// on every voice for the life of the engine.
TEST(VoiceManagerModulationTest, RandomSourceSeedSurvivesZeroedMemory) {
    VoiceManager vm;
    std::memset(static_cast<void*>(&vm), 0, sizeof(vm));
    vm.Init(48000);

    auto sample = MakeRampSample(100, 0, 1);
    vm.Trigger(FlatParams(sample.data(), sample.size(), 60, 127, 0.5f));
    vm.Trigger(FlatParams(sample.data(), sample.size(), 61, 127, 0.5f));

    int idx0 = FindVoiceForNote(vm, 60);
    int idx1 = FindVoiceForNote(vm, 61);
    ASSERT_GE(idx0, 0);
    ASSERT_GE(idx1, 0);
    EXPECT_NE(VoiceAt(vm, idx0).mod_random, VoiceAt(vm, idx1).mod_random)
        << "a zeroed rng_ seed produces the same -1.0f for every voice";
}

TEST(VoiceManagerTest, KitChokeGroupCannotReleaseAnotherTracksVoice) {
    VoiceManager vm;
    vm.Init(48000);
    auto sample = MakeRampSample(48000, 1000, 0);
    auto first = FlatParams(sample.data(), sample.size(), 60, 100, 0.5f);
    first.track = 1;
    first.choke_group = 1;
    first.release_s = 2.0f;
    vm.Trigger(first);
    const int index = FindVoiceForNote(vm, 60);
    ASSERT_GE(index, 0);
    auto other = first;
    other.track = 2;
    other.note = 61;
    vm.Trigger(other);
    EXPECT_FALSE(VoiceAt(vm, index).envelope.IsReleasing());
    auto same = first;
    same.note = 62;
    vm.Trigger(same);
    EXPECT_TRUE(VoiceAt(vm, index).envelope.IsReleasing());
    EXPECT_FALSE(VoiceAt(vm, FindVoiceForNote(vm, 61)).envelope.IsReleasing());
}

TEST(VoiceManagerLiveParamsTest, VoiceEditsPreserveSoundingZoneOverrides) {
    using namespace WaveX::AudioEngine;
    VoiceManager vm;
    vm.Init(48000.0f);
    static int16_t samples[48000] = {};
    VoiceTriggerParams p;
    p.sample = samples;
    p.sample_frames = 48000;
    p.loop = true;
    p.loop_end = 48000;
    p.own_filter_env = true;
    p.filter_cutoff_hz = 1234;
    p.attack_s = 0;
    p.decay_s = 0;
    p.sustain_level = .3f;
    vm.Trigger(p);
    p.own_filter_env = false;
    vm.Trigger(p);
    VoiceLiveParams live;
    live.filter_cutoff_hz = 7000;
    live.sustain_level = .8f;
    live.attack_s = 0;
    live.decay_s = 0;
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).base_cutoff_hz, 1234);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).base_cutoff_hz, 7000);
    EXPECT_TRUE(vm.GetVoiceInstance(0).own_filter_env);
    EXPECT_FALSE(vm.GetVoiceInstance(1).own_filter_env);
    float l[64]{}, r[64]{};
    vm.Render(l, r, 64);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).envelope.Level(), .3f);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).envelope.Level(), .8f);
}

TEST(VoiceManagerModulationTest, ThirdEnvelopeRespectsTriggerOffsetAndReleasesWithItsTrack) {
    using namespace WaveX::AudioEngine;
    VoiceManager vm;
    vm.Init(48000);
    const auto data = DcSample(4096, 16000);
    auto p = DcTrigger(data, 2);
    p.start_offset_frames = 24;
    p.aux_env_attack_s = .01f;
    p.aux_env_decay_s = 0;
    p.aux_env_sustain_level = 1;
    p.aux_env_release_s = .001f;
    p.release_s = 1;
    vm.Trigger(p);
    const int index = FindVoiceForNote(vm, p.note);
    ASSERT_GE(index, 0);
    ModSlot slots[kMaxModSlots]{};
    slots[0] = {SRC_ENV_AUX, DEST_PITCH, 32767, CURVE_LINEAR, 0};
    const ModSlotResolver resolver{slots, &SingleModSlotArray};
    vm.TickModulation(resolver, {}, 48);
    EXPECT_NEAR(VoiceAt(vm, index).env3.Level(), .05f, 1e-6f);
    EXPECT_NEAR(VoiceAt(vm, index).mod_pitch_mul, std::pow(2.0f, .1f / 12), 1e-6f);
    EXPECT_FALSE(VoiceAt(vm, index).env3.IsReleasing());
    vm.ReleaseTrack(p.note, 1);
    EXPECT_FALSE(VoiceAt(vm, index).env3.IsReleasing());
    vm.ReleaseTrack(p.note, 2);
    EXPECT_TRUE(VoiceAt(vm, index).env3.IsReleasing());
    vm.TickModulation(resolver, {}, 48);
    EXPECT_TRUE(VoiceAt(vm, index).env3.IsIdle());
}
TEST(VoiceManagerModulationTest, AmpEnvelopeIsReadWithoutAdvancingItTwice) {
    using namespace WaveX::AudioEngine;
    VoiceManager vm;
    vm.Init(48000);
    const auto data = DcSample(4096, 16000);
    auto p = DcTrigger(data, 0);
    p.attack_s = .01f;
    vm.Trigger(p);
    const int index = FindVoiceForNote(vm, p.note);
    float left[48], right[48];
    vm.Render(left, right, 48);
    const float level = VoiceAt(vm, index).envelope.Level();
    ModSlot slots[kMaxModSlots]{};
    slots[0] = {SRC_ENV_AMP, DEST_PAN, 32767, CURVE_LINEAR, 0};
    vm.TickModulation({slots, &SingleModSlotArray}, {}, 48);
    EXPECT_FLOAT_EQ(VoiceAt(vm, index).envelope.Level(), level);
    EXPECT_NEAR(VoiceAt(vm, index).mod_pan_offset, level, 1e-6f);
}
TEST(VoiceManagerModulationTest, ChokeAndReuseReconfigureThirdEnvelope) {
    using namespace WaveX::AudioEngine;
    VoiceManager vm;
    vm.Init(48000);
    const auto data = DcSample(4096, 16000);
    auto p = DcTrigger(data, 0);
    p.choke_group = 1;
    p.aux_env_attack_s = p.aux_env_decay_s = 0;
    p.aux_env_sustain_level = 1;
    vm.Trigger(p);
    const int index = FindVoiceForNote(vm, p.note);
    vm.TickModulation({}, {}, 48);
    EXPECT_FLOAT_EQ(VoiceAt(vm, index).env3.Level(), 1);
    vm.Choke(1, .001f, 0);
    EXPECT_TRUE(VoiceAt(vm, index).env3.IsReleasing());
    vm.TickModulation({}, {}, 49);
    EXPECT_TRUE(VoiceAt(vm, index).env3.IsIdle());
    vm.StopAll();
    p.aux_env_sustain_level = .25f;
    vm.Trigger(p);
    vm.TickModulation({}, {}, 48);
    EXPECT_FLOAT_EQ(VoiceAt(vm, FindVoiceForNote(vm, p.note)).env3.Level(), .25f);
}

TEST(VoiceManagerModulationTest, IndependentVoiceLfosRespectOffsetAndRouteToTheMatrix) {
    using namespace WaveX::AudioEngine;
    VoiceManager vm;
    vm.Init(48000);
    const auto data = DcSample(4096, 16000);
    auto p = DcTrigger(data, 2);
    p.start_offset_frames = 24;
    p.lfo[0] = {2, 0, 1, 0, 10, 0, 0};
    p.lfo[1] = {2, 0, 1, 0, 20, 0, 0};
    vm.Trigger(p);
    const int index = FindVoiceForNote(vm, p.note);
    ASSERT_GE(index, 0);
    ModSlot slots[kMaxModSlots]{};
    slots[0] = {SRC_LFO_VOICE, DEST_PITCH, 32767, CURVE_LINEAR, 0};
    slots[1] = {SRC_LFO_VOICE2, DEST_PAN, 32767, CURVE_LINEAR, 0};
    const ModSlotResolver resolver{slots, &SingleModSlotArray};
    vm.TickModulation(resolver, {}, 48);
    const auto& v = VoiceAt(vm, index);
    EXPECT_NEAR(v.lfo[0].Phase(), .005f, 1e-6);
    EXPECT_NEAR(v.lfo[1].Phase(), .010f, 1e-6);
    ModSources sources;
    sources.lfo_voice = v.lfo[0].Value();
    sources.lfo_voice2 = v.lfo[1].Value();
    const auto expected = EvaluateModMatrix(slots, kMaxModSlots, sources);
    EXPECT_FLOAT_EQ(v.mod_pitch_mul, expected.pitch_mul);
    EXPECT_FLOAT_EQ(v.mod_pan_offset, expected.pan_offset);
}
TEST(VoiceManagerModulationTest, IdleClockAndVoiceReuseDoNotRestartFreeRunLfos) {
    using namespace WaveX::AudioEngine;
    VoiceManager vm;
    vm.Init(48000);
    vm.TickModulation({}, {}, 12000);
    const auto data = DcSample(4096, 16000);
    auto p = DcTrigger(data, 2);
    p.lfo[0] = {2, 0, 0, 0, 1, 0, 0};
    vm.Trigger(p);
    auto index = FindVoiceForNote(vm, p.note);
    ASSERT_GE(index, 0);
    EXPECT_NEAR(VoiceAt(vm, index).lfo[0].Phase(), .25f, 1e-5);
    vm.StopTrack(2);
    vm.TickModulation({}, {}, 12000);
    vm.Trigger(p);
    index = FindVoiceForNote(vm, p.note);
    ASSERT_GE(index, 0);
    EXPECT_NEAR(VoiceAt(vm, index).lfo[0].Phase(), .5f, 1e-5);
}

TEST(VoiceChannels, StereoPreservesOppositeChannelsAndBalancesWithoutCrossfeed) {
    std::vector<int16_t> pcm(256);
    for (size_t i = 0; i < pcm.size(); i += 2) {
        pcm[i] = 8192;
        pcm[i + 1] = -4096;
    }
    for (float pan: {0.f, .5f, 1.f}) {
        VoiceManager vm;
        vm.Init(48000);
        auto p = FlatParams(pcm.data(), 128, 60, 127, pan);
        p.channels = 2;
        vm.Trigger(p);
        EXPECT_EQ(vm.ActiveChannelCount(), 2);
        float l[8], r[8];
        vm.Render(l, r, 8);
        for (int i = 0; i < 8; ++i) {
            EXPECT_FLOAT_EQ(l[i], pan == 1 ? 0 : .25f);
            EXPECT_FLOAT_EQ(r[i], pan == 0 ? 0 : -.125f);
        }
    }
}
TEST(VoiceChannels, StereoFiltersHaveIndependentStateAndFollowLiveSettings) {
    std::vector<int16_t> pcm(512, 0);
    pcm[0] = 16000;
    for (auto topology: {WaveX::AudioEngine::FilterTopology::WaveXSvf,
                         WaveX::AudioEngine::FilterTopology::Ladder}) {
        VoiceManager vm;
        vm.Init(48000);
        auto p = FlatParams(pcm.data(), 256, 60, 127, .5f);
        p.channels = 2;
        p.voice_source = true;
        p.filter_cutoff_hz = 2000;
        p.filter_topology = topology;
        vm.Trigger(p);
        WaveX::AudioEngine::VoiceLiveParams live;
        live.filter_cutoff_hz = 4000;
        live.voice.enabled = true;
        live.voice.filter_topology = topology;
        vm.ApplyLiveParams(PreparedVoiceLiveParams{live});
        float l[64], r[64];
        vm.Render(l, r, 64);
        EXPECT_GT(std::fabs(l[1]), 0.f);
        for (auto value: r)
            EXPECT_FLOAT_EQ(value, 0.f);
    }
}
TEST(VoiceChannels, StereoTriggerCanStealTwoMonoVoicesAndSkipsIdleSlots) {
    VoiceManager vm;
    vm.Init(48000);
    std::vector<int16_t> pcm(512, 4096);
    auto p = FlatParams(pcm.data(), 256, 60, 127, .5f);
    p.loop = true;
    for (int i = 0; i < WAVEX_AUDIO_CHANNEL_BUDGET; ++i) {
        p.note = 40 + i;
        vm.Trigger(p);
    }
    ASSERT_EQ(vm.ActiveChannelCount(), WAVEX_AUDIO_CHANNEL_BUDGET);
    p.channels = 2;
    p.note = 90;
    vm.Trigger(p);
    EXPECT_EQ(vm.ActiveChannelCount(), WAVEX_AUDIO_CHANNEL_BUDGET);
    EXPECT_EQ(vm.ActiveVoiceCount(), WAVEX_AUDIO_CHANNEL_BUDGET - 1);
    for (int i = 0; i < WAVEX_AUDIO_CHANNEL_BUDGET * 2; ++i) {
        p.channels = (i % 2) ? 1 : 2;
        vm.Trigger(p);
        EXPECT_LE(vm.ActiveChannelCount(), WAVEX_AUDIO_CHANNEL_BUDGET);
    }
    vm.StopAll();
    EXPECT_EQ(vm.ActiveChannelCount(), 0);
}
TEST(VoiceChannels, FullStereoBudgetAndReleaseReservations) {
    VoiceManager vm;
    vm.Init(48000);
    std::vector<int16_t> pcm(512, 4096);
    auto p = FlatParams(pcm.data(), 256, 60, 127, .5f);
    p.channels = 2;
    p.loop = true;
    p.release_s = .01f;
    for (int i = 0; i < WAVEX_AUDIO_CHANNEL_BUDGET; ++i) {
        p.note = 40 + i;
        vm.Trigger(p);
    }
    EXPECT_EQ(vm.ActiveVoiceCount(), WAVEX_AUDIO_CHANNEL_BUDGET / 2);
    EXPECT_EQ(vm.ActiveChannelCount(), 2 * (WAVEX_AUDIO_CHANNEL_BUDGET / 2));
    float l[1024], r[1024];
    vm.Render(l, r, 8);
    vm.Release(p.note);
    EXPECT_EQ(vm.ActiveChannelCount(), 2 * (WAVEX_AUDIO_CHANNEL_BUDGET / 2));
    vm.Render(l, r, 1024);
    EXPECT_EQ(vm.ActiveChannelCount(), 2 * (WAVEX_AUDIO_CHANNEL_BUDGET / 2) - 2);
}
TEST(VoiceChannels, StereoSourceReservesTwoChannelsAndMonoKeepsOne) {
    std::vector<int16_t> pcm(256);
    for (size_t i = 0; i < pcm.size(); i += 2) {
        pcm[i] = 8192;
        pcm[i + 1] = -8192;
    }
    for (bool mono: {false, true}) {
        VoiceManager vm;
        vm.Init(48000);
        auto p = FlatParams(pcm.data(), 128, 60, 127, .5f);
        p.channels = 2;
        p.mono = mono;
        vm.Trigger(p);
        EXPECT_EQ(vm.ActiveVoiceCount(), 1);
        EXPECT_EQ(vm.ActiveChannelCount(), mono ? 1 : 2);
        float l[8], r[8];
        vm.Render(l, r, 8);
        EXPECT_FLOAT_EQ(l[0], mono ? 0.f : .25f);
        EXPECT_FLOAT_EQ(r[0], mono ? 0.f : -.25f);
    }
}

TEST(VoiceChannels, FractionalStereoPlaybackInterpolatesBothChannelsAcrossLoopSeam) {
    const int16_t pcm[] = {0, -32768, 8192, -24576, 16384, -16384, 24576, -8192};
    VoiceManager vm;
    vm.Init(48000);
    auto p = FlatParams(pcm, 4, 60, 127, .5f);
    p.channels = 2;
    p.pitch_ratio_mul = .5f;
    p.start_frame = 1;
    p.loop_start = 1;
    p.loop_end = 4;
    p.loop = true;
    vm.Trigger(p);
    float l[8], r[8];
    vm.Render(l, r, 8);
    const float expected_l[] = {.25f, .375f, .5f, .625f, .75f, .5f, .25f, .375f};
    const float expected_r[] = {-.75f, -.625f, -.5f, -.375f, -.25f, -.5f, -.75f, -.625f};
    for (int i = 0; i < 8; ++i) {
        EXPECT_FLOAT_EQ(l[i], expected_l[i]);
        EXPECT_FLOAT_EQ(r[i], expected_r[i]);
    }
}

TEST(VoiceTrackMeters, ReportsPostStripVoicePeakAndKeepsTransientUntilWindowEnds) {
    std::vector<int16_t> pcm(512, 0);
    pcm[1] = -16384;  // right-only transient; mono/left-only metering would miss it
    VoiceManager vm;
    vm.Init(48000);
    WaveX::Mix::TrackMixer mixer;
    mixer.SetGain(15, 0.5f);
    vm.SetTrackMixer(&mixer);
    auto p = FlatParams(pcm.data(), 256, 60, 127, .5f);
    p.channels = 2;
    p.track = 15;
    vm.Trigger(p);
    WaveX::AudioEngine::MixMeterWindow window;
    window.Init(48000);
    float left[48], right[48];
    vm.Render(left, right, 48, window.Peaks());
    EXPECT_FLOAT_EQ(window.Values()[15], .25f);
    for (uint8_t i = 0; i < 15; ++i)
        EXPECT_FLOAT_EQ(window.Values()[i], 0);
    for (int block = 0; block < 39; ++block) {
        EXPECT_FALSE(window.Advance(48));
        vm.Render(left, right, 48, window.Peaks());
    }
    EXPECT_TRUE(window.Advance(48));
    EXPECT_FLOAT_EQ(window.Values()[15], .25f);
    window.Reset();
    vm.Render(left, right, 48, window.Peaks());
    EXPECT_FLOAT_EQ(window.Values()[15], 0);
}
TEST(VoiceTrackMeters, MeteredRenderLeavesAudioUnchanged) {
    const auto data = DcSample(512, 16000);
    VoiceManager metered, plain;
    metered.Init(48000);
    plain.Init(48000);
    for (uint8_t track: {0, 1, 15}) {
        metered.Trigger(DcTrigger(data, track));
        plain.Trigger(DcTrigger(data, track));
    }
    float peaks[16]{}, ml[48], mr[48], pl[48], pr[48];
    metered.Render(ml, mr, 48, peaks);
    plain.Render(pl, pr, 48);
    for (int i = 0; i < 48; ++i) {
        EXPECT_FLOAT_EQ(ml[i], pl[i]);
        EXPECT_FLOAT_EQ(mr[i], pr[i]);
    }
    EXPECT_GT(peaks[0], 0);
    EXPECT_EQ(peaks[0], peaks[15]);
    EXPECT_FLOAT_EQ(peaks[7], 0);
}
TEST(MixMeterSubscriptionTest, ExpiresRenewsAndHandlesClockWrap) {
    WaveX::AudioEngine::MixMeterSubscription lease;
    EXPECT_FALSE(lease.Enabled(100));
    lease.Subscribe(UINT32_MAX - 1000);
    EXPECT_TRUE(lease.Enabled(1998));
    EXPECT_FALSE(lease.Enabled(1999));
    lease.Subscribe(2000);
    EXPECT_TRUE(lease.Enabled(2001));
    lease.Unsubscribe();
    EXPECT_FALSE(lease.Enabled(2002));
}

TEST(VoiceChannels, CrossfadeMatchesPreparedPcmAtFractionalStereoSeams) {
    // Compare live blending against an independently baked loop. A half-rate
    // cursor crosses both blend boundaries and the exclusive end repeatedly.
    constexpr uint32_t end = 1024, head = 128, overlap = 48;
    std::vector<int16_t> pcm(end * 2), baked(end * 2);
    for (uint32_t f = 0; f < end; ++f) {
        pcm[f * 2] = static_cast<int16_t>((f * 127) % 24000 - 12000);
        pcm[f * 2 + 1] = static_cast<int16_t>((f * 83) % 18000 - 9000);
    }
    baked = pcm;
    for (uint32_t f = 0; f < overlap; ++f) {
        const uint32_t w = f == overlap - 1 ? 32768 : (f * ((1u << 24) / (overlap - 1))) >> 9;
        for (uint32_t c = 0; c < 2; ++c)
            baked[(end - overlap + f) * 2 + c] = static_cast<int16_t>(
                (int32_t(pcm[(end - overlap + f) * 2 + c]) * int32_t(32768 - w) +
                 int32_t(pcm[(head + f) * 2 + c]) * int32_t(w)) >>
                15);
    }
    for (uint8_t mode = 0; mode < 4; ++mode) {
        for (bool mono: {false, true}) {
            VoiceManager live, reference;
            live.Init(48000);
            reference.Init(48000);
            auto p = FlatParams(pcm.data(), end, 60, 127, .5f);
            p.channels = 2;
            p.mono = mono;
            p.channel_mode = mode;
            p.loop = true;
            p.loop_start = head;
            p.loop_end = end;
            p.start_frame = end - overlap - 2;
            p.pitch_ratio_mul = .5f;
            p.loop_crossfade_ms = 1;
            live.Trigger(p);
            EXPECT_EQ(live.GetVoiceInstance(0).crossfade_frames, overlap);
            p.sample = baked.data();
            p.loop_crossfade_ms = 0;
            p.loop_start = head + overlap;
            reference.Trigger(p);
            for (unsigned block = 0; block < 90; ++block) {
                float l[48], r[48], bl[48], br[48];
                live.Render(l, r, 48);
                reference.Render(bl, br, 48);
                for (unsigned i = 0; i < 48; ++i) {
                    EXPECT_FLOAT_EQ(l[i], bl[i]);
                    EXPECT_FLOAT_EQ(r[i], br[i]);
                }
            }
            EXPECT_EQ(live.GetVoiceInstance(0).render_channels, mono || mode != 0 ? 1 : 2);
        }
    }
}

TEST(VoiceChannels, CrossfadeKeepsRegionFadesOutOfTheRepeatingSeam) {
    std::vector<int16_t> pcm(1024, 10000);
    VoiceManager vm;
    vm.Init(48000);
    auto p = FlatParams(pcm.data(), 1024, 60, 127, .5f);
    p.loop = true;
    p.loop_start = 128;
    p.loop_end = 1024;
    p.loop_crossfade_ms = 1;
    p.fade_in_ms = 20;
    p.fade_out_ms = 20;
    vm.Trigger(p);
    EXPECT_EQ(vm.GetVoiceInstance(0).fade_in_frames, 176u);
    EXPECT_EQ(vm.GetVoiceInstance(0).fade_out_frames, 0u);
}

TEST(VoiceChannels, SelectedChannelsUseOneReservationAndPreserveSelectionWithOscillatorMono) {
    std::vector<int16_t> pcm(256);
    for (size_t i = 0; i < pcm.size(); i += 2) {
        pcm[i] = 8192;
        pcm[i + 1] = -4096;
    }
    const float expected[] = {0, .125f, -.0625f, .03125f};
    for (uint8_t mode = 1; mode <= 3; ++mode) {
        for (bool mono: {false, true}) {
            VoiceManager vm;
            vm.Init(48000);
            auto p = FlatParams(pcm.data(), 128, 60, 127, .5f);
            p.channels = 2;
            p.channel_mode = mode;
            p.mono = mono;
            vm.Trigger(p);
            EXPECT_EQ(vm.ActiveChannelCount(), 1);
            p.channel_mode = 0;  // held voice owns its immutable selection
            float l[8], r[8];
            vm.Render(l, r, 8);
            for (int i = 0; i < 8; ++i) {
                EXPECT_FLOAT_EQ(l[i], expected[mode]);
                EXPECT_FLOAT_EQ(r[i], expected[mode]);
            }
        }
    }
}

TEST(VoiceManagerModulationTest, MidiSourcesFollowTrackIncludingReleaseAndNextTrigger) {
    using namespace WaveX::AudioEngine;
    VoiceManager vm;
    vm.Init(48000);
    const auto data = DcSample(4096, 16000);
    auto p = DcTrigger(data, 2);
    p.release_s = 1;
    vm.Trigger(p);
    p.track = 3;
    p.note = 64;
    vm.Trigger(p);
    ModSlot slots[kMaxModSlots]{};
    slots[0] = {SRC_MODWHEEL, DEST_PITCH, 32767, CURVE_LINEAR, 0};
    slots[1] = {SRC_AFTERTOUCH, DEST_PAN, 32767, CURVE_LINEAR, 0};
    const ModSlotResolver resolver{slots, &SingleModSlotArray};
    MidiModulation midi;
    midi.Init();
    midi.Wheel(1u << 2, 127);
    midi.Pressure(1u << 3, 127);
    vm.TickModulation(resolver, {}, 48, &midi.Acquire());
    EXPECT_NEAR(vm.GetVoiceInstance(0).mod_pitch_mul, std::pow(2.f, 2.f / 12), 1e-6);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).mod_pan_offset, 0);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).mod_pitch_mul, 1);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).mod_pan_offset, 1);
    vm.ReleaseTrack(p.note, 3);
    midi.Pressure(1u << 3, 0);
    vm.TickModulation(resolver, {}, 48, &midi.Acquire());
    EXPECT_TRUE(vm.GetVoiceInstance(1).envelope.IsReleasing());
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).mod_pan_offset, 0);
    p.track = 2;
    p.note = 67;
    vm.Trigger(p);
    vm.TickModulation(resolver, {}, 48, &midi.Acquire());
    EXPECT_NEAR(vm.GetVoiceInstance(2).mod_pitch_mul, std::pow(2.f, 2.f / 12), 1e-6);
}

TEST(VoiceRenderAccumulation, SilentSubspanPreservesInputAndOverwriteStillClears) {
    VoiceManager vm;
    vm.Init(48000);
    float l[50], r[50];
    std::fill_n(l, 50, .25f);
    std::fill_n(r, 50, -.75f);
    vm.RenderAdd(l + 1, r + 1, 48);
    for (unsigned i = 0; i < 50; ++i) {
        EXPECT_FLOAT_EQ(l[i], .25f);
        EXPECT_FLOAT_EQ(r[i], -.75f);
    }
    vm.Render(l + 1, r + 1, 48);
    EXPECT_FLOAT_EQ(l[0], .25f);
    EXPECT_FLOAT_EQ(l[49], .25f);
    EXPECT_FLOAT_EQ(r[0], -.75f);
    EXPECT_FLOAT_EQ(r[49], -.75f);
    for (unsigned i = 1; i < 49; ++i) {
        EXPECT_FLOAT_EQ(l[i], 0);
        EXPECT_FLOAT_EQ(r[i], 0);
    }
}

TEST(VoiceRenderAccumulation, MatchesScratchAcrossSlicesTriggersStereoAndPeakHolds) {
    // Distinct deterministic stereo channels, mixed signs and fractional tuning
    // expose summation rounding, interpolation and independent filter histories.
    std::vector<int16_t> pcm(512);
    for (unsigned i = 0; i < pcm.size(); ++i)
        pcm[i] = static_cast<int16_t>(static_cast<int>((i * 997u) % 28001u) - 14000);
    for (auto topology: {WaveX::AudioEngine::FilterTopology::WaveXSvf,
                         WaveX::AudioEngine::FilterTopology::Ladder}) {
        VoiceManager scratch, direct;
        scratch.Init(48000);
        direct.Init(48000);
        float expected_peaks[16]{}, actual_peaks[16]{};
        float largest_error = 0;
        bool rendered_nonzero = false;
        for (unsigned block = 0; block < 16; ++block) {
            float expected_l[50], expected_r[50], actual_l[50], actual_r[50];
            for (unsigned i = 0; i < 50; ++i) {
                expected_l[i] = actual_l[i] = static_cast<float>(static_cast<int>(i) - 23) * .013f;
                expected_r[i] = actual_r[i] = static_cast<float>(static_cast<int>(i) - 31) * -.019f;
            }
            unsigned offset = 0;
            for (unsigned frames: {13u, 7u, 28u}) {
                auto p = FlatParams(pcm.data(), 256, 60, 101, .37f);
                p.track = static_cast<uint8_t>((block + offset) % 16);
                p.channels = 2;
                p.loop = true;
                p.pitch_ratio_mul = 1.037f;
                p.filter_topology = topology;
                p.filter_cutoff_hz = 3700;
                p.start_offset_frames = 3;
                p.release_s = .002f;
                const auto expected_id = scratch.TriggerGroup(&p, 1);
                const auto actual_id = direct.TriggerGroup(&p, 1);
                EXPECT_EQ(expected_id, actual_id);
                scratch.TickModulation({}, {}, frames);
                direct.TickModulation({}, {}, frames);
                float voice_l[48], voice_r[48];
                scratch.Render(voice_l, voice_r, frames, expected_peaks);
                direct.RenderAdd(
                    actual_l + 1 + offset, actual_r + 1 + offset, frames, actual_peaks);
                for (unsigned i = 0; i < frames; ++i) {
                    rendered_nonzero |= voice_l[i] != 0 || voice_r[i] != 0;
                    expected_l[1 + offset + i] += voice_l[i];
                    expected_r[1 + offset + i] += voice_r[i];
                }
                offset += frames;
            }
            for (unsigned i = 0; i < 50; ++i) {
                largest_error = std::max(largest_error, std::fabs(actual_l[i] - expected_l[i]));
                largest_error = std::max(largest_error, std::fabs(actual_r[i] - expected_r[i]));
                EXPECT_NEAR(actual_l[i], expected_l[i], 2e-6f);
                EXPECT_NEAR(actual_r[i], expected_r[i], 2e-6f);
            }
            for (unsigned i: {0u, 49u}) {
                EXPECT_FLOAT_EQ(actual_l[i], expected_l[i]);
                EXPECT_FLOAT_EQ(actual_r[i], expected_r[i]);
            }
            for (unsigned t = 0; t < 16; ++t)
                EXPECT_EQ(actual_peaks[t], expected_peaks[t]);
            EXPECT_EQ(direct.ActiveVoiceCount(), scratch.ActiveVoiceCount());
        }
        EXPECT_TRUE(rendered_nonzero);
        RecordProperty(topology == WaveX::AudioEngine::FilterTopology::Ladder
                           ? "ladder_max_error_nanounits"
                           : "svf_max_error_nanounits",
                       static_cast<int>(std::ceil(largest_error * 1e9f)));
    }
}

TEST(VoiceManagerTest, SpecializedRenderMatchesRuntimeBranchAcrossChannelReservations) {
    auto pcm = MakeRampSample(2048, -15000, 53);
    for (auto topology: {WaveX::AudioEngine::FilterTopology::WaveXSvf,
                         WaveX::AudioEngine::FilterTopology::Ladder}) {
        for (unsigned mode = 0; mode < 4; ++mode) {
            VoiceManager reference, candidate;
            reference.Init(48000);
            candidate.Init(48000);
            for (unsigned block = 0; block < 64; ++block) {
                const uint32_t frames = block % 2 ? 1024 : 256;
                auto p = FlatParams(pcm.data(), frames, 60, 101, .37f);
                p.track = static_cast<uint8_t>(block % 4);
                p.channels = 2;
                p.mono = (block % 3) != 0;
                p.playback = static_cast<uint8_t>(block % 3);
                p.channel_mode = static_cast<uint8_t>(mode);
                p.loop = block % 5 != 0;
                p.loop_start = 7;
                // The longer variant enables crossfades (short loops <=256
                // frames intentionally disable them), including fade clamping.
                p.loop_end = frames - 59;
                p.loop_crossfade_ms = static_cast<uint8_t>((block / 3) % 2);
                // Include no fade, ordinary fades, and fades exceeding the
                // region. Reused/stolen slots must replace prepared state.
                p.fade_in_ms = static_cast<uint16_t>(block % 3 == 0 ? 0 : block % 3 == 1 ? 1 : 20);
                p.fade_out_ms = static_cast<uint16_t>(block % 4 == 0 ? 0 : block % 4 == 1 ? 1 : 30);
                p.pitch_ratio_mul = 1.037f;
                p.filter_topology = topology;
                p.filter_cutoff_hz = 3700;
                p.start_offset_frames = static_cast<uint16_t>(block % 13);
                p.sequence_release_offset = block % 2 ? 17 : UINT16_MAX;
                p.release_s = .002f;
                ASSERT_EQ(reference.TriggerGroup(&p, 1), candidate.TriggerGroup(&p, 1));
                for (unsigned count: {13u, 7u, 28u}) {
                    reference.TickModulation({}, {}, count);
                    candidate.TickModulation({}, {}, count);
                    float a[48], b[48], c[48], d[48], peaks_a[16]{}, peaks_b[16]{};
                    for (unsigned i = 0; i < 48; ++i) {
                        a[i] = c[i] = .003f * i;
                        b[i] = d[i] = -.005f * i;
                    }
                    reference.RenderAddReference(a, b, count, peaks_a);
                    candidate.RenderAdd(c, d, count, peaks_b);
                    EXPECT_EQ(std::memcmp(a, c, sizeof(a)), 0);
                    EXPECT_EQ(std::memcmp(b, d, sizeof(b)), 0);
                    EXPECT_EQ(std::memcmp(peaks_a, peaks_b, sizeof(peaks_a)), 0);
                    EXPECT_EQ(reference.ActiveVoiceCount(), candidate.ActiveVoiceCount());
                }
            }
        }
    }
}

TEST(VoiceHeld, SameClockButHeldReadsFloorInsteadOfBlending) {
    std::vector<int16_t> pcm(128);
    for (unsigned i = 0; i < pcm.size(); ++i)
        pcm[i] = int16_t(i * 200 - 12000);
    for (float rate: {.25f, .5f, 27700.f / 48000.f, 1.25f, 2.f}) {
        VoiceManager held, interpolated;
        held.Init(48000);
        interpolated.Init(48000);
        auto p = FlatParams(pcm.data(), pcm.size(), 60, 127, .5f);
        p.pitch_ratio_mul = rate;
        interpolated.Trigger(p);
        p.playback = true;
        held.Trigger(p);
        for (unsigned i = 0; i < 48; ++i) {
            const auto& cursor = held.GetVoiceInstance(0).phase;
            const auto frame = cursor.Frame();
            const float fraction = cursor.Fraction();
            float hl, hr, il, ir;
            held.Render(&hl, &hr, 1);
            interpolated.Render(&il, &ir, 1);
            EXPECT_NEAR(hl, pcm[frame] * (.5f / 32768.f), 1e-6f);
            EXPECT_NEAR(il,
                        (pcm[frame] + (pcm[frame + 1] - pcm[frame]) * fraction) * (.5f / 32768.f),
                        1e-6f);
            EXPECT_FLOAT_EQ(hl, hr);
            EXPECT_EQ(held.GetVoiceInstance(0).phase.Frame(),
                      interpolated.GetVoiceInstance(0).phase.Frame());
            EXPECT_FLOAT_EQ(held.GetVoiceInstance(0).phase.Fraction(),
                            interpolated.GetVoiceInstance(0).phase.Fraction());
        }
    }
}
TEST(VoiceHeld, StereoSelectionDownmixAndCircularLoopReadOnlyCurrentFrame) {
    const int16_t pcm[] = {1000, -2000, 3000, -4000, 5000, -6000, 7000, -8000};
    for (uint8_t mode = 0; mode < 4; ++mode)
        for (bool mono: {false, true}) {
            VoiceManager vm;
            vm.Init(48000);
            auto p = FlatParams(pcm, 4, 60, 127, .5f);
            p.channels = 2;
            p.channel_mode = mode;
            p.mono = mono;
            p.playback = true;
            p.loop = true;
            p.loop_start = 1;
            p.loop_end = 4;
            p.start_frame = 1;
            p.pitch_ratio_mul = .5f;
            vm.Trigger(p);
            float l[48], r[48];
            vm.Render(l, r, 48);
            for (unsigned i = 0; i < 48; ++i) {
                const unsigned frame = 1 + (i / 2) % 3;
                float left = pcm[frame * 2] / 32768.f, right = pcm[frame * 2 + 1] / 32768.f;
                if (mode == WaveX::Protocol::SAMPLE_CH_LEFT)
                    right = left;
                else if (mode == WaveX::Protocol::SAMPLE_CH_RIGHT)
                    left = right;
                else if (mono || mode == WaveX::Protocol::SAMPLE_CH_MONO_SUM)
                    left = right = (left + right) * .5f;
                const float pan_gain = mode == 0 && !mono ? 1.f : .5f;
                EXPECT_NEAR(l[i], left * pan_gain, 1e-6f);
                EXPECT_NEAR(r[i], right * pan_gain, 1e-6f);
            }
        }
}
TEST(VoiceHeld, HeldAndInterpolatedReadsAndReleaseTailStayInsideRegion) {
    const int16_t pcm[] = {1000, 3000, 5000, 30000};
    for (const bool held: {false, true}) {
        VoiceManager vm;
        vm.Init(48000);
        auto p = FlatParams(pcm, 4, 60, 127, .5f);
        p.end_frame = 3;
        p.pitch_ratio_mul = .5f;
        p.release_s = .1f;
        p.playback = held;
        vm.Trigger(p);
        EXPECT_EQ(vm.GetVoiceInstance(0).playback, held);
        float l[8], r[8];
        vm.Render(l, r, 8);
        EXPECT_NEAR(l[1], (held ? 1000 : 2000) * (.5f / 32768.f), 1e-6f);
        for (unsigned i = 4; i < 8; ++i)
            EXPECT_LE(l[i], 5000.f / 32768.f);
    }
}

TEST(VoiceHeld, CrossfadeMatchesBakedLoopAndLargeIncrementsStayBounded) {
    constexpr uint32_t end = 512, head = 64, overlap = 48;
    std::vector<int16_t> pcm(end * 2), baked;
    for (unsigned i = 0; i < pcm.size(); ++i)
        pcm[i] = int16_t((i * 173) % 18000 - 9000);
    baked = pcm;
    for (unsigned i = 0; i < overlap; ++i) {
        const uint32_t weight = i == overlap - 1 ? 32768 : (i * ((1u << 24) / (overlap - 1))) >> 9;
        for (unsigned channel = 0; channel < 2; ++channel)
            baked[(end - overlap + i) * 2 + channel] =
                int16_t((int32_t(pcm[(end - overlap + i) * 2 + channel]) * int32_t(32768 - weight) +
                         int32_t(pcm[(head + i) * 2 + channel]) * int32_t(weight)) >>
                        15);
    }
    for (float rate: {.37f, 2.5f, 1000.f}) {
        VoiceManager live, reference;
        live.Init(48000);
        reference.Init(48000);
        auto p = FlatParams(pcm.data(), end, 60, 127, .5f);
        p.playback = true;
        p.channels = 2;
        p.loop = true;
        p.loop_start = head;
        p.loop_end = end;
        p.start_frame = end - overlap - 1;
        p.pitch_ratio_mul = rate;
        p.loop_crossfade_ms = 1;
        live.Trigger(p);
        p.sample = baked.data();
        p.loop_start = head + overlap;
        p.loop_crossfade_ms = 0;
        reference.Trigger(p);
        for (unsigned block = 0; block < 20; ++block) {
            float l[48], r[48], a[48], b[48];
            live.Render(l, r, 48);
            reference.Render(a, b, 48);
            for (unsigned i = 0; i < 48; ++i) {
                EXPECT_FLOAT_EQ(l[i], a[i]);
                EXPECT_FLOAT_EQ(r[i], b[i]);
            }
        }
    }
}

// Independent band-limited unit step: Simpson integration of the same
// Kaiser-windowed sinc (beta 6, cutoff .46, 16 taps) on a 1/4096-frame grid,
// not the production table's 1/64 trapezoid grid.
static double ReferenceStep(double x) {
    constexpr int kGrid = 4096, kPoints = 16 * kGrid;
    static const std::vector<double> step = [] {
        auto bessel = [](double v) {
            double sum = 1, term = 1;
            for (int k = 1; k < 40; ++k) {
                term *= v * v / (4.0 * k * k);
                sum += term;
            }
            return sum;
        };
        auto impulse = [&](double t) {
            const double r = t / 8, w = bessel(6 * std::sqrt(std::max(0., 1 - r * r))) / bessel(6);
            const double u = .92 * t;
            return (u == 0 ? 1 : std::sin(M_PI * u) / (M_PI * u)) * w;
        };
        // Cumulative Simpson over each grid cell (midpoint rule weights 1-4-1).
        std::vector<double> out(kPoints + 1, 0.);
        const double h = 1. / kGrid;
        for (int i = 1; i <= kPoints; ++i) {
            const double t = -8 + (i - 1) * h;
            out[i] = out[i - 1] + (impulse(t) + 4 * impulse(t + h / 2) + impulse(t + h)) * h / 6;
        }
        for (auto& value: out)
            value /= out[kPoints];
        return out;
    }();
    if (x <= -8)
        return 0;
    if (x >= 8)
        return 1;
    const double at = (x + 8) * kGrid;
    const int i = std::min(int(at), kPoints - 1);
    return step[i] + (step[i + 1] - step[i]) * (at - i);
}

TEST(VoiceMirageDoc, MatchesIndependentBandLimitedStepReferenceAtSeveralPitches) {
    // Independent oracle: DAC edge k lands at host time k * 204/125 frames and
    // contributes its level change through ReferenceStep, delayed 8 frames.
    // No production HoldClock/Accumulator/table math is called.
    std::vector<int16_t> pcm(20000);
    for (size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = int16_t((i * 7919u) % 60000u - 30000);
    for (float pitch: {.125f, .5f, 1.f, 2.f, 32.f}) {
        VoiceManager player;
        player.Init(48000);
        auto p = FlatParams(pcm.data(), pcm.size(), 60, 127, .5f);
        p.sample_rate_hz = 30000;
        p.pitch_ratio_mul = pitch;
        p.playback = WaveX::Audio::Playback::MirageDoc32;
        player.Trigger(p);
        const uint32_t word = std::min(65535u, uint32_t(std::lround(522.24 * pitch)));
        const auto quantize = [&](int64_t tick) {
            if (tick < 0)
                return 0.;
            const int32_t value = pcm[(tick * word) / 512];
            const int32_t level = std::min((std::abs(value) + 128) / 256, 127);
            return (value < 0 ? -level : level) * (256. / 32768.);
        };
        for (int64_t n = 0; n < 240; ++n) {
            double expected = 0;
            for (int64_t k = 0; k * 204 <= (n + 9) * 125; ++k) {
                const double at = double(k) * 204 / 125;
                expected += (quantize(k) - quantize(k - 1)) * ReferenceStep(n + 1 - at - 8);
            }
            expected *= .5;
            float left, right;
            player.Render(&left, &right, 1);
            EXPECT_NEAR(left, expected, 2e-4) << "pitch=" << pitch << " frame=" << n;
            EXPECT_NEAR(right, expected, 2e-4);
        }
    }
}

static double ToneLevel(const std::vector<float>& x, double hz) {
    double re = 0, im = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double w = .5 - .5 * std::cos(2 * M_PI * i / (x.size() - 1));
        re += x[i] * w * std::cos(2 * M_PI * hz * i / 48000);
        im += x[i] * w * std::sin(2 * M_PI * hz * i / 48000);
    }
    return std::hypot(re, im);
}

TEST(VoiceMirageDoc, UltrasonicImagesDoNotFoldIntoTheAudioBand) {
    // The DAC's first upper image of a 5 kHz tone sits near 34.4 kHz. A box
    // average over each host frame folded it to 13.6 kHz at -26 dB.
    std::vector<int16_t> pcm(30000 * 2);
    for (size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = int16_t(std::lround(29000 * std::sin(2 * M_PI * 5000 * i / 30000.)));
    VoiceManager player;
    player.Init(48000);
    auto p = FlatParams(pcm.data(), pcm.size(), 60, 127, .5f);
    p.sample_rate_hz = 30000;
    p.playback = WaveX::Audio::Playback::MirageDoc32;
    player.Trigger(p);
    std::vector<float> left(48 * 427), right(left.size());  // whole 48-frame blocks
    for (size_t at = 0; at < left.size(); at += 48)
        player.Render(left.data() + at, right.data() + at, 48);
    left.erase(left.begin(), left.begin() + 4096);
    const double scan = 8000000. / 272, tone = 5000. / 30000 * 522 / 512 * scan;
    const double fundamental = ToneLevel(left, tone);
    const double folded = ToneLevel(left, 48000 - (scan + tone));
    EXPECT_LT(20 * std::log10(folded / fundamental), -70);
}

TEST(VoiceMirageDoc, LongRegionAndChunkPartitionKeepStateWithoutChipAddressWrapping) {
    std::vector<int16_t> pcm(65536, 10000);
    VoiceManager whole, split;
    whole.Init(48000);
    split.Init(48000);
    auto p = FlatParams(pcm.data(), pcm.size(), 60, 127, .5f);
    p.start_frame = 40000;
    p.playback = WaveX::Audio::Playback::MirageDoc32;
    p.loop = true;
    p.loop_start = 40000;
    p.loop_end = 40017;
    p.pitch_ratio_mul = 128;
    whole.Trigger(p);
    split.Trigger(p);
    float a[48], b[48], c[48], d[48];
    whole.Render(a, b, 48);
    for (unsigned offset = 0; offset < 48; offset += 3)
        split.Render(c + offset, d + offset, 3);
    EXPECT_EQ(std::memcmp(a, c, sizeof(a)), 0);
    EXPECT_EQ(std::memcmp(b, d, sizeof(b)), 0);
    EXPECT_GE(whole.GetVoiceInstance(0).phase.Frame(), 40000u);
    EXPECT_LT(whole.GetVoiceInstance(0).phase.Frame(), 40017u);
    EXPECT_EQ(whole.GetVoiceInstance(0).phase.Frame(), split.GetVoiceInstance(0).phase.Frame());
}

TEST(VoiceMirageDoc, PitchUpdatePreservesScanClockAndFractionalCursor) {
    WaveX::AudioEngine::VoiceSampleState source;
    source.playback = WaveX::Audio::Playback::MirageDoc32;
    source.doc.Init(48000);
    float after[2];
    source.doc.Steps(after);
    source.phase.SetFrame(40000);
    source.phase.Advance(0, 17u << 15);
    source.SetIncrement(.625f);
    EXPECT_EQ(source.increment_frames, 1u);
    EXPECT_EQ(source.increment_fraction, 10u << 15);
    source.SetIncrement(1.25f);
    EXPECT_EQ(source.increment_frames, 2u);
    EXPECT_EQ(source.increment_fraction, 20u << 15);
    EXPECT_EQ(source.phase.Frame(), 40000u);
    EXPECT_FLOAT_EQ(source.phase.Fraction(), 17.f / 512.f);
    EXPECT_EQ(source.doc.phase, 125u);
    source.SetIncrement(std::numeric_limits<float>::infinity());
    EXPECT_EQ(source.increment_frames, 127u);
    EXPECT_EQ(source.increment_fraction, 511u << 15);
}

TEST(VoiceEii, MatchesIndependentVariableClockReferenceAtSeveralPitches) {
    // Independent oracle: the clock is 10 MHz over the nearest integer
    // divisor (at least 105: two edges per 48 kHz frame), edge k fetches frame
    // k and lands at host time k * N * 48000 / 1e7. A 48 kHz recording puts
    // the S3528 above the host band, so only the clock and steps are tested.
    std::vector<int16_t> pcm(20000);
    for (size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = int16_t((i * 7919u) % 60000u - 30000);
    for (double pitch: {.5, 1.5, 3.}) {
        VoiceManager player;
        player.Init(48000);
        auto p = FlatParams(pcm.data(), pcm.size(), 60, 127, .5f);
        p.sample_rate_hz = 48000;
        p.pitch_ratio_mul = static_cast<float>(pitch);
        p.playback = WaveX::Audio::Playback::Eii;
        player.Trigger(p);
        const double divisor = std::max(105., std::round(1e7 / (48000 * pitch)));
        const double spacing = divisor * 48000 / 1e7;
        const auto level = [&](int64_t k) { return k < 0 ? 0. : pcm[k] / 32768.; };
        for (int64_t n = 0; n < 240; ++n) {
            double expected = 0;
            for (int64_t k = 0; k * spacing <= n + 9; ++k)
                expected += (level(k) - level(k - 1)) * ReferenceStep(n + 1 - k * spacing - 8);
            expected *= .5;
            float left, right;
            player.Render(&left, &right, 1);
            EXPECT_NEAR(left, expected, 2e-4) << "pitch=" << pitch << " frame=" << n;
            EXPECT_NEAR(right, expected, 2e-4);
        }
    }
}

TEST(VoiceEii, PitchMovesInIntegerDivisorSteps) {
    WaveX::AudioEngine::VoiceSampleState source;
    source.playback = WaveX::Audio::Playback::Eii;
    source.doc.Init(48000, WaveX::Audio::EiiPlayback::ClockHz, 360);
    source.SetIncrement(27777.78f / 48000);  // the boot rate: N = 360
    EXPECT_EQ(source.doc.period, 360u * 3);
    EXPECT_EQ(source.increment_frames, 1u);
    EXPECT_EQ(source.increment_fraction, 0u);
    // A 1-cent bend rounds back to N = 360; 5 cents reaches 359.
    source.SetIncrement(27777.78f / 48000 * std::pow(2.f, 1 / 1200.f));
    EXPECT_EQ(source.doc.period, 360u * 3);
    source.SetIncrement(27777.78f / 48000 * std::pow(2.f, 5 / 1200.f));
    EXPECT_EQ(source.doc.period, 359u * 3);
    source.SetIncrement(0);
    EXPECT_EQ(source.doc.period, 65535u * 3);
    source.SetIncrement(std::numeric_limits<float>::infinity());
    EXPECT_EQ(source.doc.period, 105u * 3);
}

TEST(VoiceEii, ReconstructionIsTheBilinearS3528AtTheRecordedRate) {
    EXPECT_NEAR(WaveX::Audio::EiiPlayback::Tan(1.4137), std::tan(1.4137), 1e-6 * std::tan(1.4137));
    WaveX::Audio::EiiPlayback::Reconstruction filter;
    filter.Design(.45f * 27778, 48000);
    ASSERT_TRUE(filter.active);
    const auto response = [&](double hz) {
        const std::complex<double> z = std::polar(1., -2 * M_PI * hz / 48000);
        std::complex<double> h = (double(filter.first[0]) + double(filter.first[1]) * z) /
                                 (1. + double(filter.first[2]) * z);
        for (const auto& c: filter.second)
            h *= (double(c[0]) + double(c[1]) * z + double(c[2]) * z * z) /
                 (1. + double(c[3]) * z + double(c[4]) * z * z);
        return std::abs(h);
    };
    const double fc = .45 * 27778, k = std::tan(M_PI * fc / 48000);
    for (double hz: {100., 1000., 5000., 10000., 12000., 13000., 15000., 20000.}) {
        const double warped = fc * std::tan(M_PI * hz / 48000) / k;
        const double analog = std::abs(WaveX::Audio::InputFilter::S3528(warped, fc));
        EXPECT_NEAR(20 * std::log10(response(hz)), 20 * std::log10(analog), .05) << hz;
    }
    EXPECT_LT(20 * std::log10(response(16000)), -45);
    filter.Design(.45f * 48000, 48000);  // at or above the host band: bypassed
    EXPECT_FALSE(filter.active);
}

TEST(VoiceEii, FilterDoesNotTrackPitchSoImagesBelowTheRootRemain) {
    // A 27,778 Hz recording of a 5 kHz tone. At the root the first DAC image
    // (22.8 kHz) is far above the 12.5 kHz filter; an octave down the clock is
    // 13.9 kHz and the image of the 2.5 kHz tone (11.4 kHz) passes the filter.
    std::vector<int16_t> pcm(27778 * 2);
    for (size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = int16_t(std::lround(20000 * std::sin(2 * M_PI * 5000 * i / 27778.)));
    const auto image = [&](float pitch) {
        VoiceManager player;
        player.Init(48000);
        auto p = FlatParams(pcm.data(), pcm.size(), 60, 127, .5f);
        p.sample_rate_hz = 27778;
        p.pitch_ratio_mul = pitch;
        p.playback = WaveX::Audio::Playback::Eii;
        player.Trigger(p);
        std::vector<float> left(48 * 427), right(left.size());
        for (size_t at = 0; at < left.size(); at += 48)
            player.Render(left.data() + at, right.data() + at, 48);
        left.erase(left.begin(), left.begin() + 4096);
        const double divisor = std::round(1e7 / (27778. * pitch));
        const double clock = 1e7 / divisor, tone = 5000. / 27778 * clock;
        return 20 * std::log10(ToneLevel(left, clock - tone) / ToneLevel(left, tone));
    };
    EXPECT_LT(image(1), -45);
    // Below the root the image keeps the held DAC's sinc level (within the
    // elliptic passband ripple): sinc(1 - f/clock) / sinc(f/clock).
    const double clock = 1e7 / 720, ratio = 2500.03 / clock;
    const auto sinc = [](double x) { return std::sin(M_PI * x) / (M_PI * x); };
    EXPECT_NEAR(image(.5f), 20 * std::log10(sinc(1 - ratio) / sinc(ratio)), .5);
}

TEST(VoiceDss1, MatchesIndependentVariableClockReferenceAtSeveralPitches) {
    // Independent oracle: the clock is 32 MHz over the nearest integer
    // divisor, at least 500 (64 kHz), so up to two edges land in one 48 kHz
    // frame. Edge k fetches frame k, truncated to 12 bits, at host time
    // k * N * 48000 / 32e6. No reconstruction filter follows the DAC.
    std::vector<int16_t> pcm(20000);
    for (size_t i = 0; i < pcm.size(); ++i)
        pcm[i] = int16_t((i * 7919u) % 60000u - 30000);
    std::vector<int16_t> click(64, 20000);
    for (double pitch: {.5, 1., 1.5}) {
        VoiceManager player;
        player.Init(48000);
        // An earlier EII note designs its S3528 on the voice; DSS-1 must not
        // inherit it.
        auto before = FlatParams(click.data(), click.size(), 60, 127, .5f);
        before.sample_rate_hz = 27778;
        before.playback = WaveX::Audio::Playback::Eii;
        player.Trigger(before);
        ASSERT_TRUE(player.GetVoiceInstance(0).eii.active);
        std::vector<float> spill(4096), spill_right(spill.size());
        player.Render(spill.data(), spill_right.data(), spill.size());
        auto p = FlatParams(pcm.data(), pcm.size(), 60, 127, .5f);
        p.sample_rate_hz = 48000;
        p.pitch_ratio_mul = static_cast<float>(pitch);
        p.playback = WaveX::Audio::Playback::Dss1;
        player.Trigger(p);
        const double divisor = std::max(500., std::round(32e6 / (48000 * pitch)));
        const double spacing = divisor * 48000 / 32e6;
        const auto level = [&](int64_t k) { return k < 0 ? 0. : (pcm[k] & ~15) / 32768.; };
        for (int64_t n = 0; n < 240; ++n) {
            double expected = 0;
            for (int64_t k = 0; k * spacing <= n + 9; ++k)
                expected += (level(k) - level(k - 1)) * ReferenceStep(n + 1 - k * spacing - 8);
            expected *= .5;
            float left, right;
            player.Render(&left, &right, 1);
            EXPECT_NEAR(left, expected, 2e-4) << "pitch=" << pitch << " frame=" << n;
            EXPECT_NEAR(right, expected, 2e-4);
        }
    }
}

TEST(VoiceDss1, ClockRunsFrom64HzTo64kHzInIntegerDivisorSteps) {
    WaveX::AudioEngine::VoiceSampleState source;
    source.playback = WaveX::Audio::Playback::Dss1 + 2;
    source.doc.Init(48000, WaveX::Audio::Dss1Playback::ClockHz, 667);
    source.SetIncrement(1);  // 32 MHz / 48 kHz = 666.7
    EXPECT_EQ(source.doc.period, 667u * 3);
    EXPECT_EQ(source.increment_frames, 1u);
    EXPECT_EQ(source.increment_fraction, 0u);
    source.SetIncrement(32e6f / 501 / 48000);
    EXPECT_EQ(source.doc.period, 501u * 3);
    source.SetIncrement(std::numeric_limits<float>::infinity());
    EXPECT_EQ(source.doc.period, 500u * 3);  // 64 kHz, not the 334 two-edge bound
    source.SetIncrement(0);
    EXPECT_EQ(source.doc.period, 500000u * 3);  // 64 Hz
}

TEST(VoiceClockedBudget, CapsEiiAndDss1VoicesAndStealsOnlyWithinThem) {
    // Budget 14: a mono EII lane costs 7 and a DSS-1 lane 4. Over the budget,
    // the oldest variable-clock note goes, never an older note in another mode.
    static_assert(WAVEX_CLOCKED_VOICE_BUDGET == 14, "test assumes the Daisy budget");
    std::vector<int16_t> pcm(48000, 1000);
    const auto note = [&](uint8_t key, uint8_t playback) {
        auto p = FlatParams(pcm.data(), pcm.size(), key, 100, .5f);
        p.playback = playback;
        return p;
    };
    const auto playing = [](VoiceManager& vm, uint8_t key) {
        for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i)
            if (!vm.GetVoiceInstance(i).IsFree() && vm.GetVoiceInstance(i).note == key)
                return true;
        return false;
    };
    using namespace WaveX::Audio::Playback;
    VoiceManager vm;
    vm.Init(48000);
    vm.Trigger(note(40, Held));
    vm.Trigger(note(41, Eii));
    vm.Trigger(note(42, Eii));
    vm.Trigger(note(43, Eii));
    EXPECT_TRUE(playing(vm, 40));
    EXPECT_FALSE(playing(vm, 41));
    EXPECT_TRUE(playing(vm, 42));
    EXPECT_TRUE(playing(vm, 43));
    EXPECT_EQ(vm.ActiveVoiceCount(), 3);

    VoiceManager dss;
    dss.Init(48000);
    for (uint8_t key = 50; key < 55; ++key)
        dss.Trigger(note(key, Dss1 + key % 5));
    EXPECT_FALSE(playing(dss, 50));
    EXPECT_FALSE(playing(dss, 51));
    for (uint8_t key = 52; key < 55; ++key)
        EXPECT_TRUE(playing(dss, key)) << int(key);
    dss.Trigger(note(60, Eii));  // two DSS-1 lanes make room for one EII lane
    EXPECT_FALSE(playing(dss, 52));
    EXPECT_FALSE(playing(dss, 53));
    EXPECT_TRUE(playing(dss, 54));
    EXPECT_TRUE(playing(dss, 60));
    dss.Trigger(note(61, MirageDoc32));  // unbudgeted modes take free slots
    EXPECT_TRUE(playing(dss, 61));
    EXPECT_EQ(dss.ActiveVoiceCount(), 3);
}

TEST(VoiceDss1, ResolutionTruncatesTheHeldDacLevel) {
    // A constant sample settles to its truncated level: floor, not round.
    for (int16_t value: {int16_t(1500), int16_t(-1500)}) {
        std::vector<int16_t> pcm(4000, value);
        for (uint8_t i = 0; i < WaveX::Audio::Dss1Playback::ResolutionCount; ++i) {
            VoiceManager player;
            player.Init(48000);
            auto p = FlatParams(pcm.data(), pcm.size(), 60, 127, .5f);
            p.sample_rate_hz = 48000;
            p.playback = WaveX::Audio::Playback::Dss1 + i;
            player.Trigger(p);
            std::vector<float> left(256), right(left.size());
            player.Render(left.data(), right.data(), left.size());
            const int bits = WaveX::Audio::Dss1Playback::Bits(i);
            const int step = 1 << (16 - bits);
            const int truncated = int(std::floor(double(value) / step)) * step;
            EXPECT_NEAR(left.back(), .5 * truncated / 32768., 1e-5) << bits << " " << value;
        }
    }
}
