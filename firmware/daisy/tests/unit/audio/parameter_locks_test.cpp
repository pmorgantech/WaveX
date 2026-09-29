#include "audio/parameter_locks.hpp"

#include <gtest/gtest.h>

#include "sequencer/sequencer_transport.hpp"
#include <array>

namespace {
using namespace WaveX::AudioEngine;
using namespace WaveX::Sequencer;
using namespace WaveX::Protocol;

TEST(ParameterLocks, MapsControlsAndLeavesBaseAndOtherNotesAlone) {
    VoiceTriggerParams base;
    base.filter_cutoff_hz = 12000;
    base.pan = .2f;
    auto locked = base;
    const ParamLock locks[] = {{PARAM_FILTER_CUTOFF, 0},
                               {PARAM_PAN, 65535},
                               {PARAM_ENVELOPE_ATTACK, 65535},
                               {PARAM_PITCH, 65535}};
    ApplyParamLocks(locked, locks, 4);
    EXPECT_FLOAT_EQ(locked.filter_cutoff_hz, 20);
    EXPECT_FLOAT_EQ(locked.pan, 1);
    EXPECT_FLOAT_EQ(locked.attack_s, 2.001f);
    EXPECT_FLOAT_EQ(locked.locked_pitch_scale, 4);
    EXPECT_FLOAT_EQ(base.filter_cutoff_hz, 12000);
    EXPECT_FLOAT_EQ(base.pan, .2f);
    EXPECT_EQ(base.param_lock_mask, 0);
    auto next = base;
    ApplyParamLocks(next, nullptr, 255);
    EXPECT_FLOAT_EQ(next.filter_cutoff_hz, base.filter_cutoff_hz);
}

TEST(ParameterLocks, StartOffsetsStayInTheResolvedRegionAndKeepLoopLength) {
    VoiceTriggerParams p;
    p.sample_frames = 40000000;
    p.start_frame = 100;
    p.end_frame = 30000000;
    p.loop = true;
    p.loop_start = 200;
    p.loop_end = 20000000;
    const ParamLock locks[] = {{PARAM_SAMPLE_START, 65535}, {PARAM_LOOP_START, 65535}};
    ApplyParamLocks(p, locks, 2);
    EXPECT_EQ(p.start_frame, 29999998u);
    EXPECT_EQ(p.loop_start, 19999998u);
    EXPECT_EQ(p.end_frame, 30000000u);
    EXPECT_EQ(p.loop_end, 20000000u);
    p.sample_frames = p.end_frame = 1;
    p.start_frame = 0;
    p.loop = false;
    p.loop_start = 0;
    ApplyParamLocks(p, locks, 2);
    EXPECT_EQ(p.start_frame, 0u);
    EXPECT_EQ(p.loop_start, 0u);
}

TEST(ParameterLocks, UnsupportedIdsAndExcessLocksHaveNoEffect) {
    VoiceTriggerParams p;
    const ParamLock locks[] = {{PARAM_VOLUME, 0},
                               {0xFF, 65535},
                               {PARAM_LFO_RATE, 0},
                               {PARAM_MODULATION_MATRIX, 0},
                               {PARAM_PAN, 0}};
    ApplyParamLocks(p, locks, 255);
    EXPECT_EQ(p.param_lock_mask, 0);
    EXPECT_FLOAT_EQ(p.pan, .5f);
    EXPECT_FLOAT_EQ(p.gain_mul, 1);
}

TEST(ParameterLocks, LiveEditsPreserveOnlyLockedFieldsAndModulationComposes) {
    std::array<int16_t, 4096> sample{};
    VoiceManager voices;
    voices.Init(48000);
    VoiceTriggerParams base;
    base.sample = sample.data();
    base.sample_frames = sample.size();
    base.loop = true;
    auto locked = base;
    const ParamLock locks[] = {{PARAM_FILTER_CUTOFF, 0},
                               {PARAM_ENVELOPE_ATTACK, 65535},
                               {PARAM_PITCH, 65535},
                               {PARAM_PAN, 65535}};
    ApplyParamLocks(locked, locks, 4);
    voices.Trigger(locked);
    voices.Trigger(base);
    VoiceLiveParams edit;
    edit.filter_cutoff_hz = 5000;
    edit.filter_resonance = .7f;
    edit.attack_s = .1f;
    edit.decay_s = .3f;
    edit.sustain_level = .4f;
    edit.pan = .25f;
    edit.pitch_semitones = -12;
    voices.ApplyLiveParams(PreparedVoiceLiveParams{edit});
    const auto& a = voices.GetVoice(0);
    const auto& b = voices.GetVoice(1);
    EXPECT_FLOAT_EQ(a.base_cutoff_hz, 20);
    EXPECT_FLOAT_EQ(a.base_resonance, .7f);
    EXPECT_FLOAT_EQ(a.amp_params.attack, 2.001f);
    EXPECT_FLOAT_EQ(a.amp_params.decay, .3f);
    EXPECT_FLOAT_EQ(a.amp_params.sustain, .4f);
    EXPECT_FLOAT_EQ(a.pan, 1);
    EXPECT_FLOAT_EQ(a.increment, 4);
    EXPECT_FLOAT_EQ(b.increment, .5f);
    EXPECT_FLOAT_EQ(b.base_cutoff_hz, 5000);
    EXPECT_FLOAT_EQ(b.amp_params.attack, .1f);
    std::array<float, 48> left{}, right{};
    voices.Render(left.data(), right.data(), left.size());
    EXPECT_FLOAT_EQ(voices.GetVoice(0).increment, 4);
    ModSlot slots[kMaxModSlots]{};
    slots[0] = {SRC_MACRO_1, DEST_PITCH, 16384, CURVE_LINEAR, 0};
    const ModSlotResolver resolver{
        slots, [](const void* ctx, uint8_t) { return static_cast<const ModSlot*>(ctx); }};
    ModSources sources;
    sources.macro[0] = 1;
    voices.TickModulation(resolver, sources, 48);
    voices.Render(left.data(), right.data(), left.size());
    EXPECT_GT(voices.GetVoice(0).increment, 4);
    sources.macro[0] = 0;
    voices.TickModulation(resolver, sources, 48);
    voices.Render(left.data(), right.data(), left.size());
    EXPECT_FLOAT_EQ(voices.GetVoice(0).increment, 4);
    voices.StopAll();
    voices.Trigger(base);
    EXPECT_EQ(voices.GetVoice(0).param_lock_mask, 0);
    EXPECT_FLOAT_EQ(voices.GetVoice(0).increment, .5f);
}

TEST(ParameterLocks, ResonanceSustainReleaseAndGainMappings) {
    VoiceTriggerParams p;
    p.gain_mul = .25f;
    ParamLock locks[] = {{PARAM_FILTER_RESONANCE, 65535},
                         {PARAM_ENVELOPE_SUSTAIN, 0},
                         {PARAM_ENVELOPE_RELEASE, 65535},
                         {PARAM_GAIN, 32768}};
    ApplyParamLocks(p, locks, 4);
    EXPECT_FLOAT_EQ(p.filter_resonance, 1);
    EXPECT_FLOAT_EQ(p.sustain_level, 0);
    EXPECT_FLOAT_EQ(p.release_s, 2.001f);
    EXPECT_FLOAT_EQ(p.gain_mul, .25f);
}

TEST(ParameterLockEditing, SlotReplacementIsAtomicUniqueAndBounded) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK_SLOT, 15, 63, PARAM_PAN, 12345, 3});
    transport.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK_SLOT, 15, 63, PARAM_PAN, 222, 2});
    transport.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK_SLOT, 15, 63, PARAM_VOLUME, 0, 3});
    SeqPatternSyncMessage page;
    transport.BuildPatternPage({1, 15, 48, 0}, page);
    EXPECT_EQ(page.steps[15].locks[3].parameter, PARAM_PAN);
    EXPECT_EQ(page.steps[15].locks[3].value, 12345);
    EXPECT_EQ(page.steps[15].locks[2].parameter, 0);
    transport.ApplyPatternOp({SEQ_OP_CLEAR_PARAM_LOCK, 15, 63, PARAM_PAN, 0, 0});
    transport.BuildPatternPage({2, 15, 48, 0}, page);
    EXPECT_EQ(page.steps[15].locks[3].parameter, 0);
}
}  // namespace

TEST(ParameterLocks, SourcePositionsUseEachOscillatorsOriginalRegion) {
    VoiceTriggerParams p;
    p.sample_frames = 100;
    p.start_frame = 10;
    p.loop = true;
    p.loop_start = 20;
    p.loop_end = 80;
    p.secondary.sample_frames = 300;
    p.secondary.start_frame = 50;
    p.secondary.loop = true;
    p.secondary.loop_start = 60;
    p.secondary.loop_end = 250;
    WaveX::Sequencer::ParamLock locks[] = {{WaveX::Protocol::PARAM_SAMPLE_START, 65535},
                                           {WaveX::Protocol::PARAM_LOOP_START, 65535},
                                           {WaveX::Protocol::PARAM_PITCH, 65535}};
    ApplyParamLocks(p, locks, 3);
    EXPECT_EQ(p.start_frame, 98u);
    EXPECT_EQ(p.secondary.start_frame, 298u);
    EXPECT_EQ(p.loop_start, 78u);
    EXPECT_EQ(p.secondary.loop_start, 248u);
    EXPECT_FLOAT_EQ(p.locked_pitch_scale, 4.0f);
}

TEST(ParameterLocks, PositionLocksUseOriginalBoundsRegardlessOfOrderOrRepetition) {
    const auto prepared = [] {
        VoiceTriggerParams p;
        p.sample_frames = 1000;
        p.start_frame = 200;
        p.end_frame = 900;
        p.loop = true;
        p.loop_start = 950;  // Invalid start falls back to ORIGINAL region start.
        p.loop_end = 800;
        p.secondary.sample_frames = 600;
        p.secondary.start_frame = 40;
        p.secondary.loop = true;
        p.secondary.loop_start = 70;
        p.secondary.loop_end = 400;
        return p;
    };
    using namespace WaveX::Protocol;
    const WaveX::Sequencer::ParamLock forward[] = {{PARAM_SAMPLE_START, 65535},
                                                   {PARAM_LOOP_START, 32768},
                                                   {PARAM_SAMPLE_START, 16384},
                                                   {PARAM_LOOP_START, 65535}};
    const WaveX::Sequencer::ParamLock reverse[] = {{PARAM_LOOP_START, 32768},
                                                   {PARAM_SAMPLE_START, 65535},
                                                   {PARAM_LOOP_START, 65535},
                                                   {PARAM_SAMPLE_START, 16384}};
    auto a = prepared(), b = prepared();
    ApplyParamLocks(a, forward, 4);
    ApplyParamLocks(b, reverse, 4);
    EXPECT_EQ(a.start_frame, 374u);
    EXPECT_EQ(a.secondary.start_frame, 179u);
    EXPECT_EQ(a.loop_start, 798u);
    EXPECT_EQ(a.secondary.loop_start, 398u);
    EXPECT_EQ(a.start_frame, b.start_frame);
    EXPECT_EQ(a.loop_start, b.loop_start);
    EXPECT_EQ(a.secondary.start_frame, b.secondary.start_frame);
    EXPECT_EQ(a.secondary.loop_start, b.secondary.loop_start);
    EXPECT_EQ(a.end_frame, 900u);
    EXPECT_EQ(a.secondary.sample_frames, 600u);
}

TEST(ParameterLocks, PositionLocksPreserveDisabledAndTooShortRegions) {
    VoiceTriggerParams p;
    p.sample_frames = 1;
    p.start_frame = 17;
    p.loop = true;
    p.loop_start = 19;
    p.secondary.sample_frames = 100;
    p.secondary.start_frame = 99;
    p.secondary.loop = false;
    p.secondary.loop_start = 12;
    const WaveX::Sequencer::ParamLock locks[] = {{WaveX::Protocol::PARAM_SAMPLE_START, 0},
                                                 {WaveX::Protocol::PARAM_LOOP_START, 65535},
                                                 {WaveX::Protocol::PARAM_SAMPLE_START, 65535},
                                                 {WaveX::Protocol::PARAM_LOOP_START, 0}};
    ApplyParamLocks(p, locks, 4);
    EXPECT_EQ(p.start_frame, 17u);
    EXPECT_EQ(p.loop_start, 19u);
    EXPECT_EQ(p.secondary.start_frame, 99u);
    EXPECT_EQ(p.secondary.loop_start, 12u);
}

TEST(ParameterLocks, ZeroCountLeavesResolvedTriggerUnchanged) {
    VoiceTriggerParams p;
    p.start_frame = 123;
    p.secondary.loop_start = 456;
    p.param_lock_mask = 77;
    const WaveX::Sequencer::ParamLock lock{WaveX::Protocol::PARAM_PAN, 65535};
    ApplyParamLocks(p, &lock, 0);
    EXPECT_EQ(p.start_frame, 123u);
    EXPECT_EQ(p.secondary.loop_start, 456u);
    EXPECT_EQ(p.param_lock_mask, 77);
    EXPECT_FLOAT_EQ(p.pan, .5f);
}
