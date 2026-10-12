#include <gtest/gtest.h>

#include "audio/live_note_runtime.hpp"
#include "audio/parameter_locks.hpp"
#include "audio/sequencer_voice_map.hpp"
#include "audio/voice.hpp"
#include "audio/voice_sound_undo.hpp"
#include "preset_test_support.hpp"
#include <array>
#include <cmath>
using namespace WaveX::AudioEngine;
namespace {
class VoiceLiveTest : public ::testing::Test {
   protected:
    Voice ins;
    VoiceManager vm;
    std::array<int16_t, 4096> pcm{};
    SampleRef ref;
    Zone zone;
    void SetUp() override {
        vm.Init(48000);
        pcm.fill(16384);
        ref.data = pcm.data();
        ref.frames = pcm.size();
        ref.sample_rate_hz = 48000;
        ref.loop_enabled = true;
        ins.origin = VoiceOrigin::Built;
        ins.env[0] = {0, 0, 1, .1f};
        zone.in_use = true;
        zone.sample_id = 1;
    }
    VoiceTriggerParams TriggerParams(uint8_t note = 60) {
        return PrepareZoneTrigger(ins, zone, ref, 0, note, 127);
    }
    void Live(uint8_t track = 0) {
        VoiceLiveParams p;
        p.track = track;
        PrepareVoiceLive(ins, p);
        vm.ApplyLiveParams(PreparedVoiceLiveParams{p});
    }
    float Render() {
        std::array<float, 48> left{}, right{};
        vm.Render(left.data(), right.data(), left.size());
        float peak = 0;
        for (float v: left)
            peak = std::max(peak, std::fabs(v));
        return peak;
    }
};
TEST_F(VoiceLiveTest, SilentSourceAndVoiceGainCanBeRaisedWithoutRetrigger) {
    ins.osc.level = 0;
    ins.trim_gain = 0;
    ref.gain_mul = .8f;
    zone.gain = .25f;
    auto p = TriggerParams();
    WaveX::Sequencer::ParamLock gain{WaveX::Protocol::PARAM_GAIN, 16384};
    ApplyParamLocks(p, &gain, 1);
    vm.Trigger(p);
    EXPECT_FLOAT_EQ(Render(), 0);
    const auto frame = vm.GetVoiceInstance(0).phase.Frame();
    const auto age = vm.GetVoiceInstance(0).age;
    ins.trim_gain = .5f;
    ins.osc.level = .8f;
    Live();
    const auto& v = vm.GetVoiceInstance(0);
    EXPECT_EQ(v.phase.Frame(), frame);
    EXPECT_EQ(v.age, age);
    EXPECT_NEAR(v.gain, .05f, 1e-6);
    EXPECT_NEAR(v.source_level, .8f, 1e-6);
    EXPECT_GT(Render(), .001f);
    ins.trim_gain = 0;
    Live();
    EXPECT_FLOAT_EQ(Render(), 0);
    ins.trim_gain = .5f;
    Live();
    EXPECT_GT(Render(), .001f);
    EXPECT_EQ(v.age, age);
}
TEST_F(VoiceLiveTest, KeyTrackingAndTuningKeepThePlayedNoteAndCursor) {
    ins.osc.keytrack = 0;
    ins.osc.coarse_tune = 12;
    zone.coarse_tune = 12;
    auto p = TriggerParams(72);
    vm.Trigger(p);
    Render();
    const auto frame = vm.GetVoiceInstance(0).phase.Frame();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).base_increment, 4);
    ins.osc.keytrack = 1;
    Live();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).base_increment, 8);
    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), frame);
    ins.mode = VoiceMode::Drum;
    Live();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).base_increment, 4);
}
TEST_F(VoiceLiveTest, ZonePanAndLocksSurviveOtherControlsAndOtherTracks) {
    zone.pan = .2f;
    ins.trim_pan = .7f;
    auto p = TriggerParams();
    vm.Trigger(p);
    p.track = 1;
    vm.Trigger(p);
    ins.trim_gain = .3f;
    Live();
    EXPECT_NEAR(vm.GetVoiceInstance(0).pan, .4f, 1e-6);
    EXPECT_NEAR(vm.GetVoiceInstance(1).gain, 1.f, 1e-6);
    p.track = 0;
    WaveX::Sequencer::ParamLock lock{WaveX::Protocol::PARAM_PAN, 65535};
    ApplyParamLocks(p, &lock, 1);
    vm.Trigger(p);
    ins.trim_pan = 0;
    Live();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).pan, 0);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(2).pan, 1);
}
TEST_F(VoiceLiveTest, TrackPanAppliesToHeldAndFutureNotesWithoutCompounding) {
    zone.pan = .8f;
    ins.trim_pan = .9f;  // unclamped base 1.2; Track pan offsets this before clamping
    vm.Trigger(TriggerParams());
    VoiceLiveParams live;
    live.track = 0;
    live.pan = .1f;
    PrepareVoiceLive(ins, live);
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});
    vm.Trigger(TriggerParams());
    EXPECT_NEAR(vm.GetVoiceInstance(0).pan, .8f, 1e-6f);
    EXPECT_NEAR(vm.GetVoiceInstance(1).pan, .8f, 1e-6f);
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});
    EXPECT_NEAR(vm.GetVoiceInstance(0).pan, .8f, 1e-6f);
    auto p = TriggerParams();
    p.track = 1;
    vm.Trigger(p);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(2).pan, 1.f);
    p.track = 0;
    p.preview = true;
    vm.Trigger(p);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(3).pan, 1.f);
    p.preview = false;
    WaveX::Sequencer::ParamLock lock{WaveX::Protocol::PARAM_PAN, 0};
    ApplyParamLocks(p, &lock, 1);
    vm.Trigger(p);
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(4).pan, 0.f);
    vm.Init(48000);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).pan, .5f);
    vm.Trigger(TriggerParams());
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).pan, 1.f);
}
TEST_F(VoiceLiveTest, ModulatorUpdatesPreserveEnvelopeAndLfoPhases) {
    ins.env[1] = {1, 0, 1, .1f};
    ins.env[2] = {1, 0, 1, .1f};
    vm.Trigger(TriggerParams(72));
    vm.TickModulation({}, {}, 480);
    const auto& v = vm.GetVoiceInstance(0);
    const float env2 = v.env2.Level(), env3 = v.env3.Level(), phase = v.lfo[1].Phase();
    ins.env[1].attack_s = .1f;
    ins.env[2].attack_s = .2f;
    ins.lfo[1].rate_hz = 2;
    ins.lfo[1].pitch_follow = 1;
    Live();
    EXPECT_FLOAT_EQ(v.env2.Level(), env2);
    EXPECT_FLOAT_EQ(v.env3.Level(), env3);
    EXPECT_FLOAT_EQ(v.lfo[1].Phase(), phase);
    vm.TickModulation({}, {}, 480);
    EXPECT_NEAR(v.env2.Level(), env2 + .1f, 1e-6);
    EXPECT_NEAR(v.env3.Level(), env3 + .05f, 1e-6);
    EXPECT_NEAR(v.lfo[1].Phase(), phase + .04f, 1e-5);
    vm.ReleaseTrack(72, 0);
    ins.env[1].release_s = 600;
    ins.env[2].release_s = 600;
    Live();
    const float releasing = v.env2.Level();
    vm.TickModulation({}, {}, 48);
    EXPECT_NEAR(v.env2.Level(), releasing - .01f, 1e-5);
}
TEST_F(VoiceLiveTest, PreparedMapRetainsActualNoteWhenKeyTrackingStartsDisabled) {
    ins.osc.keytrack = 0;
    ins.osc.zones[0] = zone;
    SampleResolver resolver{
        &ref, [](const void* c, uint16_t) { return *static_cast<const SampleRef*>(c); }};
    SequencerVoiceMap map;
    TestSupport::PrepareOneRef(map, 0, ins, resolver);
    VoiceTriggerParams p[4];
    ASSERT_EQ(map.Resolve(0, 72, 127, p), 1);
    vm.Trigger(p[0]);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).increment, 1);
    ins.osc.keytrack = 1;
    Live();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).increment, 2);
}
TEST_F(VoiceLiveTest, MonoChangesNextNotesAndRevertsWithoutReallocatingHeldNotes) {
    ref.channels = 2;
    ref.frames = pcm.size() / 2;
    auto first = TriggerParams();
    EXPECT_FALSE(first.mono);
    vm.Trigger(first);
    ASSERT_EQ(vm.ActiveChannelCount(), 2);
    VoiceSoundUndo undo;
    undo.Capture(ins);
    ins.osc.mono = true;
    Live();
    EXPECT_EQ(vm.ActiveChannelCount(), 2);
    auto second = TriggerParams(62);
    EXPECT_TRUE(second.mono);
    vm.Trigger(second);
    EXPECT_EQ(vm.ActiveChannelCount(), 3);
    ASSERT_TRUE(undo.Revert(ins));
    EXPECT_FALSE(ins.osc.mono);
    Live();
    EXPECT_EQ(vm.ActiveChannelCount(), 3);
    EXPECT_FALSE(TriggerParams().mono);
}

}  // namespace

// The engine's republish path for a Voice edit or Apply: the Voice's Tracks get a new
// prepared map and live params while their notes are still held. Neither may retire a
// held voice instance or change the channels it reserves; only the next note sees the
// edit (voice-model.md: held notes continue through live edits).
TEST_F(VoiceLiveTest, VoiceEditAndApplyKeepHeldInstancesAndTheirChannelCost) {
    ref.channels = 2;
    ref.frames = pcm.size() / 2;
    zone.key_lo = 0;
    zone.key_hi = 127;
    ins.osc.zones[0] = zone;
    SampleResolver resolver{&ref, [](const void* context, uint16_t) {
                                return *static_cast<const SampleRef*>(context);
                            }};
    constexpr uint8_t kTracks = 6;
    SequencerVoiceMap map;
    const auto republish = [&] {
        for (uint8_t track = 0; track < kTracks; ++track)
            ASSERT_TRUE(TestSupport::PrepareOneRef(map, track, ins, resolver));
    };
    republish();
    LiveNoteRuntime notes;
    LiveNoteProducerState producer;
    notes.Init(producer);
    for (uint8_t track = 0; track < 4; ++track)
        ASSERT_TRUE(notes.Press(0, 60 + track, 100, static_cast<uint16_t>(1u << track)));
    ASSERT_TRUE(notes.Drain(&map, vm));
    ASSERT_EQ(vm.ActiveVoiceCount(), 4);
    ASSERT_EQ(vm.ActiveChannelCount(), 8);
    Render();
    struct Held {
        uint64_t group;
        uint32_t age;
        uint8_t channels, track;
    };
    std::array<Held, 4> held{};
    for (uint8_t i = 0; i < 4; ++i) {
        const auto& v = vm.GetVoiceInstance(i);
        held[i] = {v.group_id, v.age, v.render_channels, v.track};
        ASSERT_FALSE(v.IsFree());
    }
    const auto expect_held = [&] {
        for (uint8_t i = 0; i < 4; ++i) {
            const auto& v = vm.GetVoiceInstance(i);
            EXPECT_FALSE(v.IsFree()) << "instance " << int(i);
            EXPECT_EQ(v.group_id, held[i].group);
            EXPECT_EQ(v.age, held[i].age);
            EXPECT_EQ(v.render_channels, held[i].channels);
            EXPECT_EQ(v.track, held[i].track);
        }
        EXPECT_EQ(vm.ActiveVoiceCount(), 4);
        EXPECT_EQ(vm.ActiveChannelCount(), 8);
    };
    // The Osc MONO toggle: preview, then Apply (the same republish plus live params).
    VoiceSoundUndo undo;
    undo.Capture(ins);
    ins.osc.mono = true;
    ins.filter.cutoff_hz = 1234;
    for (int pass = 0; pass < 2; ++pass) {  // preview, then Apply republishing again
        republish();
        for (uint8_t track = 0; track < kTracks; ++track)
            Live(track);
        notes.Drain(&map, vm);
        Render();
        expect_held();
    }
    // Only notes struck afterwards read the edit: Mono costs one channel. The budget
    // (8) steals one whole held stereo note for the first, and fits the second.
    ASSERT_TRUE(notes.Press(0, 64, 100, 1u << 4));
    notes.Drain(&map, vm);
    EXPECT_EQ(vm.ActiveVoiceCount(), 4);
    EXPECT_EQ(vm.ActiveChannelCount(), 7);
    ASSERT_TRUE(notes.Press(0, 65, 100, 1u << 5));
    notes.Drain(&map, vm);
    EXPECT_EQ(vm.ActiveVoiceCount(), 5);
    EXPECT_EQ(vm.ActiveChannelCount(), 8);
    // Revert republishes once more; the held notes still play.
    ASSERT_TRUE(undo.Revert(ins));
    republish();
    for (uint8_t track = 0; track < kTracks; ++track)
        Live(track);
    notes.Drain(&map, vm);
    Render();
    EXPECT_EQ(vm.ActiveVoiceCount(), 5);
    EXPECT_EQ(vm.ActiveChannelCount(), 8);
}

TEST_F(VoiceLiveTest, FilterModeFollowsOnlyItsVoiceAndRevertPreservesCursor) {
    using Mode = SvfFilter::Mode;
    ins.filter.cutoff_hz = 1000;
    auto first = TriggerParams();
    auto other = first;
    other.track = 1;
    vm.Trigger(first);
    vm.Trigger(other);
    Render();
    const auto frame = vm.GetVoiceInstance(0).phase.Frame();
    VoiceSoundUndo undo;
    undo.Capture(ins);
    ins.filter.type = WaveX::Protocol::VOICE_FILTER_HP;
    Live();
    EXPECT_EQ(vm.GetVoiceInstance(0).filter.GetMode(), Mode::HighPass);
    EXPECT_EQ(vm.GetVoiceInstance(1).filter.GetMode(), Mode::LowPass);
    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), frame);
    EXPECT_EQ(TriggerParams().filter_mode, Mode::HighPass);
    ASSERT_TRUE(undo.Revert(ins));
    Live();
    EXPECT_EQ(vm.GetVoiceInstance(0).filter.GetMode(), Mode::LowPass);
    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), frame);
}

TEST_F(VoiceLiveTest, FilterTopologyFollowsTheVoiceOnHeldAndNextNotes) {
    auto first = TriggerParams();
    auto other = first;
    other.track = 1;
    vm.Trigger(first);
    vm.Trigger(other);
    Render();
    const auto frame = vm.GetVoiceInstance(0).phase.Frame();
    VoiceSoundUndo undo;
    undo.Capture(ins);
    ins.filter.topology = WaveX::Protocol::VOICE_FILTER_TOPOLOGY_LADDER;
    Live();
    EXPECT_EQ(vm.GetVoiceInstance(0).filter.GetTopology(), FilterTopology::Ladder);
    EXPECT_EQ(vm.GetVoiceInstance(1).filter.GetTopology(), FilterTopology::WaveXSvf);
    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), frame);
    EXPECT_EQ(TriggerParams().filter_topology, FilterTopology::Ladder);
    vm.Trigger(TriggerParams(62));
    EXPECT_EQ(vm.GetVoiceInstance(2).filter.GetTopology(), FilterTopology::Ladder);
    ASSERT_TRUE(undo.Revert(ins));
    Live();
    EXPECT_EQ(vm.GetVoiceInstance(0).filter.GetTopology(), FilterTopology::WaveXSvf);
    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), frame);
    EXPECT_EQ(TriggerParams().filter_topology, FilterTopology::WaveXSvf);
}

TEST_F(VoiceLiveTest, FilterSlopeAndDriveFollowTheVoiceOnHeldAndNextNotes) {
    auto first = TriggerParams();
    auto other = first;
    other.track = 1;
    vm.Trigger(first);
    vm.Trigger(other);
    Render();
    EXPECT_EQ(vm.GetVoiceInstance(0).filter.GetConfig().slope, SvfFilter::Slope::Db12);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).filter.GetConfig().drive, 0.0f);
    VoiceSoundUndo undo;
    undo.Capture(ins);
    ins.filter.slope = WaveX::Protocol::VOICE_FILTER_SLOPE_24;
    ins.filter.drive = 0.5f;
    Live();
    EXPECT_EQ(vm.GetVoiceInstance(0).filter.GetConfig().slope, SvfFilter::Slope::Db24);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).filter.GetConfig().drive, 0.5f);
    EXPECT_EQ(vm.GetVoiceInstance(1).filter.GetConfig().slope, SvfFilter::Slope::Db12);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).filter.GetConfig().drive, 0.0f);
    EXPECT_EQ(TriggerParams().filter_config.slope, SvfFilter::Slope::Db24);
    EXPECT_FLOAT_EQ(TriggerParams().filter_config.drive, 0.5f);
    vm.Trigger(TriggerParams(62));
    EXPECT_EQ(vm.GetVoiceInstance(2).filter.GetConfig().slope, SvfFilter::Slope::Db24);
    ASSERT_TRUE(undo.Revert(ins));
    Live();
    EXPECT_EQ(vm.GetVoiceInstance(0).filter.GetConfig().slope, SvfFilter::Slope::Db12);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).filter.GetConfig().drive, 0.0f);
}

TEST_F(VoiceLiveTest, ResonanceRouteRemovalAndLiveEditsUseTheOwningNotesBase) {
    ins.filter.resonance = .2f;
    vm.Trigger(TriggerParams());
    auto other = TriggerParams();
    other.track = 1;
    vm.Trigger(other);
    ins.mod_slots[0] = {SRC_VELOCITY, DEST_RESONANCE, 16384, CURVE_LINEAR, 0};
    ModSlotResolver routes{&ins, [](const void* c, uint8_t track) -> const ModSlot* {
                               return track == 0 ? static_cast<const Voice*>(c)->mod_slots
                                                 : nullptr;
                           }};
    vm.TickModulation(routes, {}, 48);
    Render();
    EXPECT_NEAR(vm.GetVoiceInstance(0).filter.Resonance(), .7f, .0001f);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).filter.Resonance(), .2f);
    const auto frame = vm.GetVoiceInstance(0).phase.Frame();
    ins.filter.resonance = .8f;
    Live();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).filter.Resonance(), 1);
    EXPECT_EQ(vm.GetVoiceInstance(0).phase.Frame(), frame);
    ins.mod_slots[0] = {};
    vm.TickModulation(routes, {}, 48);
    Render();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).filter.Resonance(), .8f);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).filter.Resonance(), .2f);
}
TEST_F(VoiceLiveTest, ResonanceLockAndStolenVoiceKeepIndependentBaseAndModulation) {
    auto p = TriggerParams();
    WaveX::Sequencer::ParamLock lock{WaveX::Protocol::PARAM_FILTER_RESONANCE, 32768};
    ApplyParamLocks(p, &lock, 1);
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i)
        vm.Trigger(p);
    ins.mod_slots[0] = {SRC_VELOCITY, DEST_RESONANCE, -32767, CURVE_LINEAR, 0};
    ModSlotResolver routes{
        &ins, [](const void* c, uint8_t) { return static_cast<const Voice*>(c)->mod_slots; }};
    vm.TickModulation(routes, {}, 48);
    Render();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).filter.Resonance(), 0);
    ins.filter.resonance = .9f;
    Live();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).filter.Resonance(), 0);
    ins.mod_slots[0] = {};
    vm.TickModulation(routes, {}, 48);
    Render();
    EXPECT_NEAR(vm.GetVoiceInstance(0).filter.Resonance(), .5f, .0001f);
    ins.mod_slots[0] = {SRC_VELOCITY, DEST_RESONANCE, -32767, CURVE_LINEAR, 0};
    vm.TickModulation(routes, {}, 48);
    Render();
    vm.Trigger(TriggerParams());
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).mod_resonance_offset, 0);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).filter.Resonance(), .9f);
}

TEST_F(VoiceLiveTest, OscillatorPitchRouteKeepsTuningCursorAndTrackOwnership) {
    auto p = TriggerParams();
    vm.Trigger(p);
    p.track = 1;
    vm.Trigger(p);
    ins.mod_slots[0] = {SRC_VELOCITY, DEST_OSC1_PITCH, 32767, CURVE_LINEAR, 0};
    ModSlotResolver routes{&ins, [](const void* c, uint8_t track) -> const ModSlot* {
                               return track == 0 ? static_cast<const Voice*>(c)->mod_slots
                                                 : nullptr;
                           }};
    vm.TickModulation(routes, {}, 48);
    const auto& v = vm.GetVoiceInstance(0);
    EXPECT_EQ(v.phase.Frame(), 0u);
    Render();
    const float up = std::pow(2.f, 2.f / 12);
    EXPECT_NEAR(v.increment, up, 1e-6);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(1).increment, 1);
    const auto frame = v.phase.Frame();
    const auto age = v.age;
    ins.osc.coarse_tune = 12;
    Live();
    EXPECT_EQ(v.phase.Frame(), frame);
    Render();
    EXPECT_NEAR(v.increment, 2 * up, 1e-6);
    ins.mod_slots[0] = {};
    vm.TickModulation(routes, {}, 48);
    Render();
    EXPECT_FLOAT_EQ(v.increment, 2);
    EXPECT_GT(v.phase.Frame(), frame);
    EXPECT_EQ(v.age, age);
}
TEST_F(VoiceLiveTest, PreviewSourcesStayCommonOnly) {
    vm.Trigger(TriggerParams());
    auto p = TriggerParams();
    p.voice_source = false;
    vm.Trigger(p);
    ins.mod_slots[0] = {SRC_VELOCITY, DEST_OSC1_PITCH, 32767, CURVE_LINEAR, 0};
    ins.mod_slots[1] = {SRC_VELOCITY, DEST_PITCH, 32767, CURVE_LINEAR, 0};
    ModSlotResolver routes{
        &ins, [](const void* c, uint8_t) { return static_cast<const Voice*>(c)->mod_slots; }};
    vm.TickModulation(routes, {}, 48);
    Render();
    EXPECT_TRUE(vm.GetVoiceInstance(0).voice_source);
    EXPECT_FALSE(vm.GetVoiceInstance(1).voice_source);
    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, std::pow(2.f, 4.f / 12), 1e-6);
    EXPECT_NEAR(vm.GetVoiceInstance(1).increment, std::pow(2.f, 2.f / 12), 1e-6);
}
TEST_F(VoiceLiveTest, PitchLockAndStolenVoiceDoNotInheritOscillatorModulation) {
    auto p = TriggerParams();
    WaveX::Sequencer::ParamLock lock{WaveX::Protocol::PARAM_PITCH, 49151};
    ApplyParamLocks(p, &lock, 1);
    for (uint8_t i = 0; i < WAVEX_NUM_VOICE_INSTANCES; ++i)
        vm.Trigger(p);
    const float locked = vm.GetVoiceInstance(0).increment;
    ins.mod_slots[0] = {SRC_VELOCITY, DEST_OSC1_PITCH, 32767, CURVE_LINEAR, 0};
    ModSlotResolver routes{
        &ins, [](const void* c, uint8_t) { return static_cast<const Voice*>(c)->mod_slots; }};
    vm.TickModulation(routes, {}, 48);
    Render();
    const float up = std::pow(2.f, 2.f / 12);
    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, locked * up, 1e-6);
    VoiceLiveParams live;
    live.track = 0;
    live.pitch_semitones = -12;
    vm.ApplyLiveParams(PreparedVoiceLiveParams{live});
    Render();
    EXPECT_NEAR(vm.GetVoiceInstance(0).increment, locked * up, 1e-6);
    ins.mod_slots[0] = {};
    vm.TickModulation(routes, {}, 48);
    Render();
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).increment, locked);
    ins.mod_slots[0] = {SRC_VELOCITY, DEST_OSC1_PITCH, 32767, CURVE_LINEAR, 0};
    vm.TickModulation(routes, {}, 48);
    Render();
    vm.Trigger(TriggerParams());
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).mod_oscillator_pitch_mul, 1);
    EXPECT_FLOAT_EQ(vm.GetVoiceInstance(0).increment, .5f);
}

TEST_F(VoiceLiveTest, RateRoutesHaveOneBlockDelayAndClearingPreservesPhase) {
    ins.lfo[0].wave = 3;  // square is initially +1, including self-modulation
    ins.lfo[0].rate_hz = 1;
    ins.lfo[1].rate_hz = 2;
    vm.Trigger(TriggerParams());
    ModSlot slots[kMaxModSlots]{};
    slots[0] = {SRC_LFO_VOICE, DEST_LFO1_RATE, 32767, 0, 0};
    slots[1] = {SRC_LFO_VOICE, DEST_LFO2_RATE, 32767, 0, 0};
    ModSlotResolver resolver{slots,
                             [](const void* p, uint8_t) { return static_cast<const ModSlot*>(p); }};
    const auto& voice = vm.GetVoiceInstance(0);
    vm.TickModulation(resolver, {}, 48);
    EXPECT_NEAR(voice.lfo[0].Phase(), .001f, .00001f);
    EXPECT_NEAR(voice.lfo[1].Phase(), .002f, .00001f);
    vm.TickModulation(resolver, {}, 48);
    EXPECT_NEAR(voice.lfo[0].Phase(), .017f, .00001f);
    EXPECT_NEAR(voice.lfo[1].Phase(), .034f, .00001f);
    slots[0] = slots[1] = {};
    vm.TickModulation(resolver, {}, 48);  // previously published rate advances once
    const auto phase = voice.lfo[0].Phase();
    vm.TickModulation(resolver, {}, 48);
    EXPECT_NEAR(voice.lfo[0].Phase(), phase + .001f, .00001f);
}
TEST_F(VoiceLiveTest, PlaybackIsPreparedAtTriggerAndDoesNotMutateHeldNotes) {
    ins.osc.playback = 2;
    auto params = TriggerParams();
    EXPECT_EQ(params.playback, 2);
    vm.Trigger(params);
    EXPECT_EQ(vm.GetVoiceInstance(0).playback, 2);
    ins.osc.playback = 0;
    Live();
    EXPECT_EQ(vm.GetVoiceInstance(0).playback, 2);
    EXPECT_FALSE(TriggerParams().playback);
}
