#include "audio/voice.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <memory>
#include <vector>

using namespace WaveX::AudioEngine;

namespace {

// A tiny fake sample tracks keyed by sample_id. Two frames minimum so
// SampleRef::valid() passes and VoiceManager would accept it. The frame
// count ENCODES the sample_id (frames = 2 + id), so a test can tell from a
// trigger's sample_frames WHICH zone actually resolved it - count-only
// assertions can't distinguish "the right zone fired" from "the wrong zone
// fired".
struct FakeSampleBank {
    std::array<int16_t, 8> data{{100, 100, 100, 100, 100, 100, 100, 100}};

    static SampleRef Resolve(const void* ctx, uint16_t sample_id) {
        auto* self = static_cast<const FakeSampleBank*>(ctx);
        if (sample_id == 0)
            return SampleRef{};  // id 0 = "no sample loaded"
        SampleRef r;
        r.data = self->data.data();
        r.frames = 2u + sample_id;  // identifies the zone that resolved
        r.channels = 1;
        r.sample_rate_hz = 44100;
        return r;
    }

    SampleResolver Resolver() const { return SampleResolver{this, &Resolve}; }
};

// The frame count FakeSampleBank reports for a given sample_id.
uint32_t FramesFor(uint16_t sample_id) {
    return 2u + sample_id;
}

Zone MakeZone(uint16_t sample_id,
              uint8_t key_lo,
              uint8_t key_hi,
              uint8_t vel_lo,
              uint8_t vel_hi,
              uint8_t root = 60) {
    Zone z;
    z.sample_id = sample_id;
    z.key_lo = key_lo;
    z.key_hi = key_hi;
    z.vel_lo = vel_lo;
    z.vel_hi = vel_hi;
    z.root_note = root;
    z.in_use = true;
    return z;
}

}  // namespace

TEST(VoiceTest, UnusedZonesNeverMatch) {
    Voice ins;  // all zones in_use=false by default
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];
    EXPECT_EQ(ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, kMaxLayerTriggers), 0);
}

TEST(VoiceTest, SingleZoneInRangeMatches) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 48, 72, 1, 127);
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = ResolveNoteOn(ins, 5, 60, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 1);
    EXPECT_EQ(out[0].note, 60);
    EXPECT_EQ(out[0].velocity, 100);
    EXPECT_EQ(out[0].root_note, 60);
    EXPECT_EQ(out[0].track, 5);
    EXPECT_EQ(out[0].sample_frames, FramesFor(1));
    EXPECT_EQ(out[0].sample_rate_hz, 44100u);
}

// Key and velocity ranges are documented INCLUSIVE at both ends - an
// off-by-one on either boundary silences (or doubles) real notes.
TEST(VoiceTest, KeyAndVelocityBoundariesAreInclusive) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 48, 72, 10, 90);
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    // Exactly on each boundary: matches.
    EXPECT_EQ(ResolveNoteOn(ins, 0, 48, 50, tracks.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_EQ(ResolveNoteOn(ins, 0, 72, 50, tracks.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_EQ(ResolveNoteOn(ins, 0, 60, 10, tracks.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_EQ(ResolveNoteOn(ins, 0, 60, 90, tracks.Resolver(), out, kMaxLayerTriggers), 1);

    // One outside each boundary: no match.
    EXPECT_EQ(ResolveNoteOn(ins, 0, 47, 50, tracks.Resolver(), out, kMaxLayerTriggers), 0);
    EXPECT_EQ(ResolveNoteOn(ins, 0, 73, 50, tracks.Resolver(), out, kMaxLayerTriggers), 0);
    EXPECT_EQ(ResolveNoteOn(ins, 0, 60, 9, tracks.Resolver(), out, kMaxLayerTriggers), 0);
    EXPECT_EQ(ResolveNoteOn(ins, 0, 60, 91, tracks.Resolver(), out, kMaxLayerTriggers), 0);
}

// Velocity 0 sits below the default vel_lo of 1, so a zone left at defaults
// never fires on it (velocity-0 note-ons are note-offs in MIDI).
TEST(VoiceTest, VelocityZeroDoesNotMatchDefaultZone) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 0, 127, 1, 127);
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];
    EXPECT_EQ(ResolveNoteOn(ins, 0, 60, 0, tracks.Resolver(), out, kMaxLayerTriggers), 0);
}

TEST(VoiceTest, NoteOutOfKeyRangeDoesNotMatch) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 48, 72, 1, 127);
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];
    EXPECT_EQ(ResolveNoteOn(ins, 0, 40, 100, tracks.Resolver(), out, kMaxLayerTriggers), 0);
    EXPECT_EQ(ResolveNoteOn(ins, 0, 80, 100, tracks.Resolver(), out, kMaxLayerTriggers), 0);
}

// Non-overlapping velocity ranges = hard velocity switching (E-mu style).
// Only the matching layer fires.
TEST(VoiceTest, VelocitySwitchSelectsOneZone) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 0, 127, 1, 63);    // soft
    ins.osc.zones[1] = MakeZone(2, 0, 127, 64, 127);  // hard
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t soft = ResolveNoteOn(ins, 0, 60, 30, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(soft, 1);
    EXPECT_EQ(out[0].sample_frames, FramesFor(1)) << "velocity 30 must select the SOFT zone";

    uint8_t hard = ResolveNoteOn(ins, 0, 60, 120, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(hard, 1);
    EXPECT_EQ(out[0].sample_frames, FramesFor(2)) << "velocity 120 must select the HARD zone";

    // The switch point itself: 63 is the top of soft, 64 the bottom of hard.
    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 63, tracks.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_EQ(out[0].sample_frames, FramesFor(1));
    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 64, tracks.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_EQ(out[0].sample_frames, FramesFor(2));
}

// Overlapping ranges layer: both fire (bounded by kMaxLayerTriggers).
TEST(VoiceTest, OverlappingZonesLayer) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 0, 127, 1, 127);
    ins.osc.zones[1] = MakeZone(2, 0, 127, 1, 127);
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 2);
    // Both zones fired, in zone order, each carrying its own sample.
    EXPECT_EQ(out[0].sample_frames, FramesFor(1));
    EXPECT_EQ(out[1].sample_frames, FramesFor(2));
}

TEST(VoiceTest, LayerCountIsCappedByMax) {
    Voice ins;
    for (uint8_t z = 0; z < 6; ++z)
        ins.osc.zones[z] = MakeZone(1, 0, 127, 1, 127);
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    // Six matching zones, but the resolver caps at kMaxLayerTriggers (4).
    uint8_t n = ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    EXPECT_EQ(n, kMaxLayerTriggers);

    // And a caller-supplied smaller cap is honored.
    uint8_t n2 = ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, 2);
    EXPECT_EQ(n2, 2);
}

TEST(VoiceTest, ZoneWithUnresolvableSampleIsSkipped) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(0, 0, 127, 1, 127);  // sample_id 0 => resolver returns invalid
    ins.osc.zones[1] = MakeZone(1, 0, 127, 1, 127);  // valid
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    // Only the valid zone produces a trigger; the invalid one doesn't consume
    // a slot.
    uint8_t n = ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 1);
    EXPECT_EQ(out[0].sample_frames, FramesFor(1)) << "the trigger must come from the VALID zone";
}

TEST(VoiceTest, NullOutputOrZeroMaxIsRejected) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 0, 127, 1, 127);
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    EXPECT_EQ(ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), nullptr, kMaxLayerTriggers), 0);
    EXPECT_EQ(ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, 0), 0);
}

// Drum mode: note is forced to root (no pitch tracking), so every pad plays
// its sample at recorded pitch regardless of which key triggered it.
TEST(VoiceTest, DrumModeForcesRootNote) {
    Voice ins;
    ins.mode = VoiceMode::Drum;
    ins.osc.zones[0] = MakeZone(1, 36, 36, 1, 127, /*root=*/60);  // pad at key 36
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = ResolveNoteOn(ins, 0, 36, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 1);
    // note forced to root => 12-TET ratio 1.0 (no pitch tracking).
    EXPECT_EQ(out[0].note, 60);
    EXPECT_EQ(out[0].trigger_note, 36);
    EXPECT_EQ(out[0].root_note, 60);
}

TEST(VoiceTest, OneShotFlagFlowsIntoTriggerParams) {
    Voice ins;
    Zone z = MakeZone(1, 0, 127, 1, 127);
    z.flags = ZONE_FLAG_ONE_SHOT;
    ins.osc.zones[0] = z;
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    ASSERT_EQ(ResolveNoteOn(ins, 2, 64, 100, tracks.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_TRUE(out[0].one_shot);
    EXPECT_EQ(out[0].trigger_note, 64);
}

// A one-shot ignores note-off, so a loop on it could never end and would
// hold its voice until stolen: one-shot wins over the zone's loop.
TEST(VoiceTest, OneShotZoneNeverLoops) {
    Voice ins;
    Zone z = MakeZone(1, 0, 127, 1, 127);
    z.flags = ZONE_FLAG_ONE_SHOT;
    z.loop_mode = ZONE_LOOP_FORWARD;
    ins.osc.zones[0] = z;
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    ASSERT_EQ(ResolveNoteOn(ins, 2, 64, 100, tracks.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_TRUE(out[0].one_shot);
    EXPECT_FALSE(out[0].loop);

    ins.osc.zones[0].flags = 0;
    ASSERT_EQ(ResolveNoteOn(ins, 2, 64, 100, tracks.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_TRUE(out[0].loop);
}

TEST(VoiceTest, KeyboardModeKeepsIncomingNote) {
    Voice ins;
    ins.mode = VoiceMode::Keyboard;
    ins.osc.zones[0] = MakeZone(1, 0, 127, 1, 127, /*root=*/60);
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = ResolveNoteOn(ins, 0, 67, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 1);
    EXPECT_EQ(out[0].note, 67);  // pitch-tracks
    EXPECT_EQ(out[0].root_note, 60);
}

TEST(VoiceTest, TuneRatioFoldsCoarseAndFine) {
    // +12 semitones = one octave = ratio 2.0.
    EXPECT_NEAR(TuneRatio(12, 0), 2.0f, 1e-5f);
    // -12 = half.
    EXPECT_NEAR(TuneRatio(-12, 0), 0.5f, 1e-5f);
    // +100 cents = +1 semitone.
    EXPECT_NEAR(TuneRatio(0, 100), std::pow(2.0f, 1.0f / 12.0f), 1e-5f);
    // identity.
    EXPECT_NEAR(TuneRatio(0, 0), 1.0f, 1e-6f);
}

TEST(VoiceTest, ZoneTuneFlowsIntoPitchRatioMul) {
    Voice ins;
    Zone z = MakeZone(1, 0, 127, 1, 127);
    z.coarse_tune = 12;  // +1 octave
    ins.osc.zones[0] = z;
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 1);
    EXPECT_NEAR(out[0].pitch_ratio_mul, 2.0f, 1e-5f);
}

TEST(VoiceTest, ZoneGainFlowsIntoGainMul) {
    Voice ins;
    Zone z = MakeZone(1, 0, 127, 1, 127);
    z.gain = 0.25f;
    ins.osc.zones[0] = z;
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 1);
    EXPECT_FLOAT_EQ(out[0].gain_mul, 0.25f);  // no xfade flag => just zone gain
}

// Velocity crossfade up: gain rises across the span. At vel_lo it's 1/span,
// at vel_hi it's 1.0.
TEST(VoiceTest, VelocityCrossfadeUpRamps) {
    Zone z = MakeZone(1, 0, 127, 1, 100);
    z.flags = ZONE_FLAG_VEL_XFADE;
    EXPECT_NEAR(VelocityXfadeGain(z, 100), 1.0f, 1e-5f);         // top of span
    EXPECT_NEAR(VelocityXfadeGain(z, 1), 1.0f / 100.0f, 1e-5f);  // bottom
    EXPECT_GT(VelocityXfadeGain(z, 80), VelocityXfadeGain(z, 40));
}

TEST(VoiceTest, VelocityCrossfadeDownRamps) {
    Zone z = MakeZone(1, 0, 127, 1, 100);
    z.flags = ZONE_FLAG_VEL_XFADE_DOWN;
    EXPECT_NEAR(VelocityXfadeGain(z, 1), 1.0f, 1e-5f);  // bottom of span = loudest
    EXPECT_LT(VelocityXfadeGain(z, 80), VelocityXfadeGain(z, 40));
}

// Two overlapping zones with opposite ramps sum toward a smooth crossfade
// (both fire; their combined gains vary continuously with velocity).
TEST(VoiceTest, OppositeCrossfadeZonesBlend) {
    Voice ins;
    Zone up = MakeZone(1, 0, 127, 1, 127);
    up.flags = ZONE_FLAG_VEL_XFADE;
    Zone down = MakeZone(2, 0, 127, 1, 127);
    down.flags = ZONE_FLAG_VEL_XFADE_DOWN;
    ins.osc.zones[0] = up;
    ins.osc.zones[1] = down;
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = ResolveNoteOn(ins, 0, 60, 64, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 2);
    // Exact ramp arithmetic over the shared [1,127] span (span = 127):
    // up = velocity/127, down = (128 - velocity)/127. At velocity 64 the two
    // meet at 64/127 each, and at ANY velocity they sum to the constant
    // 128/127 - the property that makes the crossfade level-preserving.
    EXPECT_NEAR(out[0].gain_mul, 64.0f / 127.0f, 1e-5f);
    EXPECT_NEAR(out[1].gain_mul, 64.0f / 127.0f, 1e-5f);
    for (int vel_i: {1, 30, 100, 127}) {
        const uint8_t vel = static_cast<uint8_t>(vel_i);
        uint8_t m = ResolveNoteOn(ins, 0, 60, vel, tracks.Resolver(), out, kMaxLayerTriggers);
        ASSERT_EQ(m, 2) << "vel " << int(vel);
        EXPECT_NEAR(out[0].gain_mul + out[1].gain_mul, 128.0f / 127.0f, 1e-5f)
            << "vel " << int(vel);
    }
}

TEST(VoiceTest, ChokeGroupAndRegionFlowThrough) {
    Voice ins;
    Zone z = MakeZone(1, 0, 127, 1, 127);
    z.choke_group = 3;
    z.start_frame = 2;
    z.end_frame = 4;
    z.loop_mode = 1;
    z.loop_start = 2;
    z.loop_end = 4;
    z.cutoff_hz = 800.0f;
    // Cutoff is the Voice's unless the zone claims it (§3.2); this test
    // is about a zone's OWN fields reaching the trigger, so it claims it.
    z.flags = ZONE_FLAG_OWN_FILTER_ENV;
    z.pan = 0.25f;
    ins.osc.zones[0] = z;
    FakeSampleBank tracks;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = ResolveNoteOn(ins, 0, 60, 100, tracks.Resolver(), out, kMaxLayerTriggers);
    ASSERT_EQ(n, 1);
    EXPECT_EQ(out[0].choke_group, 3);
    EXPECT_EQ(out[0].start_frame, 2u);
    EXPECT_EQ(out[0].end_frame, 4u);
    EXPECT_TRUE(out[0].loop);
    EXPECT_FLOAT_EQ(out[0].filter_cutoff_hz, 800.0f);
    EXPECT_FLOAT_EQ(out[0].pan, 0.25f);
}

// Tracks routes a slot to its voice and resolves through it.
TEST(VoiceTest, BankResolvesThroughSlot) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    auto* sound = voices.Create();
    ASSERT_TRUE(sound);
    ASSERT_TRUE(tracks.BindVoice(4, sound->id));
    sound->sound.osc.zones[0] = MakeZone(1, 0, 127, 1, 127);
    FakeSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];

    uint8_t n = tracks.ResolveNote(4, 60, 100, samples.Resolver(), out, kMaxLayerTriggers);
    EXPECT_EQ(n, 1);
    EXPECT_EQ(out[0].track, 4);

    // A different, empty slot resolves nothing.
    EXPECT_EQ(tracks.ResolveNote(5, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 0);
}

TEST(VoiceTest, BankSlotOutOfRangeIsSafe) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    FakeSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];
    EXPECT_EQ(tracks.ResolveNote(200, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 0);
}

// --- Modulation matrix storage (param-locks-and-modulation.md §9 stage 4) --
//
// mod_slots is a fixed 8-entry array with no separate "populated count" -
// these pin that a fresh Voice's array is all identity (SRC_NONE/
// DEST_NONE), matching what EvaluateModMatrix() already treats as a no-op,
// and that a slot is addressable and independent of every other slot and
// every other voice in the tracks.

TEST(VoiceTest, FreshVoiceHasIdentityModSlots) {
    Voice ins;
    for (uint8_t i = 0; i < kMaxModSlots; ++i) {
        EXPECT_EQ(ins.mod_slots[i].source, SRC_NONE);
        EXPECT_EQ(ins.mod_slots[i].dest, DEST_NONE);
        EXPECT_EQ(ins.mod_slots[i].depth, 0);
    }
}

TEST(VoiceTest, ModSlotsAreIndependentPerVoiceAndPerSlotIndex) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    ModSlot a;
    a.source = SRC_LFO1;
    a.dest = DEST_CUTOFF;
    a.depth = 12345;
    auto* sound = voices.Create();
    ASSERT_TRUE(sound);
    ASSERT_TRUE(tracks.BindVoice(2, sound->id));
    sound->sound.mod_slots[3] = a;

    // A different slot index on the same voice is untouched.
    EXPECT_EQ(tracks.VoiceSoundAt(2).mod_slots[4].source, SRC_NONE);
    // A different voice slot entirely is untouched.
    EXPECT_EQ(tracks.VoiceSoundAt(5).mod_slots[3].source, SRC_NONE);
    // The written entry reads back exactly.
    EXPECT_EQ(tracks.VoiceSoundAt(2).mod_slots[3].source, SRC_LFO1);
    EXPECT_EQ(tracks.VoiceSoundAt(2).mod_slots[3].dest, DEST_CUTOFF);
    EXPECT_EQ(tracks.VoiceSoundAt(2).mod_slots[3].depth, 12345);
}

// --- Sample-record inheritance and Voice defaults vs zone overrides ---
//
// Two things a bare sample bound to a Track (SfzLoader::BindSample) needs
// from the resolution path that an SFZ import never did: a zone that leaves
// its region/loop/gain at 0 inherits the SampleRef's own record (the sidecar
// markers the editor auditioned), and a zone that does not set
// ZONE_FLAG_OWN_FILTER_ENV takes filter/ADSR from the **Voice**
// (track-and-patch-model.md §3.2) rather than from its own fields - which is
// what lets a 16-pad kit be given one envelope instead of sixteen.

namespace {

// A resolver whose SampleRef carries a full playback record.
struct MarkedSampleBank {
    std::array<int16_t, 200> data{};

    static SampleRef Resolve(const void* ctx, uint16_t sample_id) {
        auto* self = static_cast<const MarkedSampleBank*>(ctx);
        if (sample_id == 0)
            return SampleRef{};
        SampleRef r;
        r.data = self->data.data();
        r.frames = 200;
        r.channels = 1;
        r.sample_rate_hz = 48000;
        r.start_frame = 10;
        r.end_frame = 150;
        r.loop_enabled = true;
        r.loop_start = 20;
        r.loop_end = 140;
        r.fade_in_ms = 5;
        r.fade_out_ms = 7;
        r.gain_mul = 0.5f;
        return r;
    }

    SampleResolver Resolver() const { return SampleResolver{this, &Resolve}; }
};

}  // namespace

TEST(VoiceTest, ZoneInheritsSampleRecordWhereItLeavesZero) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 0, 127, 1, 127);  // region/loop/gain untouched
    MarkedSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];

    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_EQ(out[0].start_frame, 10u);
    EXPECT_EQ(out[0].end_frame, 150u);
    EXPECT_TRUE(out[0].loop);
    EXPECT_EQ(out[0].loop_start, 20u);
    EXPECT_EQ(out[0].loop_end, 140u);
    EXPECT_EQ(out[0].fade_in_ms, 5);
    EXPECT_EQ(out[0].fade_out_ms, 7);
    // zone.gain (1) x xfade (1) x the record's gain.
    EXPECT_FLOAT_EQ(out[0].gain_mul, 0.5f);
}

TEST(VoiceTest, ZoneOverridesSampleRecordWhereItSetsAValue) {
    Voice ins;
    Zone z = MakeZone(1, 0, 127, 1, 127);
    z.start_frame = 30;
    z.end_frame = 80;
    z.loop_start = 40;
    z.loop_end = 70;
    z.loop_mode = ZONE_LOOP_OFF;  // explicit off beats the record's loop
    z.gain = 2.0f;
    ins.osc.zones[0] = z;
    MarkedSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];

    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_EQ(out[0].start_frame, 30u);
    EXPECT_EQ(out[0].end_frame, 80u);
    EXPECT_FALSE(out[0].loop);
    EXPECT_EQ(out[0].loop_start, 40u);
    EXPECT_EQ(out[0].loop_end, 70u);
    EXPECT_FLOAT_EQ(out[0].gain_mul, 1.0f);  // 2.0 x 0.5

    // Forward loops regardless of what the record says.
    ins.osc.zones[0].loop_mode = ZONE_LOOP_FORWARD;
    FakeSampleBank plain;  // no loop in its record
    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 100, plain.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_TRUE(out[0].loop);
}

TEST(VoiceTest, ResolverWithoutRecordLeavesWholeSampleNoLoopUnity) {
    // A resolver that carries no record (0 => whole sample, no loop, unity):
    // the previous behaviour must be exactly preserved.
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 0, 127, 1, 127);
    FakeSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];

    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_EQ(out[0].start_frame, 0u);
    EXPECT_EQ(out[0].end_frame, 0u);
    EXPECT_FALSE(out[0].loop);
    EXPECT_EQ(out[0].fade_in_ms, 0);
    EXPECT_EQ(out[0].fade_out_ms, 0);
    EXPECT_FLOAT_EQ(out[0].gain_mul, 1.0f);
}

// A zone with no override follows the Voice. This is the default and
// the case the Pad Map depends on: set the envelope once, every pad has it.
TEST(VoiceTest, ZoneWithoutOverrideFollowsTheVoice) {
    Voice ins;
    ins.filter.cutoff_hz = 1234.0f;
    ins.filter.resonance = 0.3f;
    ins.env[0].attack_s = 0.2f;
    ins.env[0].decay_s = 0.3f;
    ins.env[0].sustain = 0.4f;
    ins.env[0].release_s = 0.5f;

    Zone z = MakeZone(1, 0, 127, 1, 127);
    z.cutoff_hz = 3000.0f;  // present, but not the zone's to use
    z.attack_s = 0.9f;
    z.flags = 0;
    ins.osc.zones[0] = z;

    FakeSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];
    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_FLOAT_EQ(out[0].filter_cutoff_hz, 1234.0f);
    EXPECT_FLOAT_EQ(out[0].filter_resonance, 0.3f);
    EXPECT_FLOAT_EQ(out[0].attack_s, 0.2f);
    EXPECT_FLOAT_EQ(out[0].decay_s, 0.3f);
    EXPECT_FLOAT_EQ(out[0].sustain_level, 0.4f);
    EXPECT_FLOAT_EQ(out[0].release_s, 0.5f);
}

// The override is what an SFZ import sets on every region, so an imported
// Voice keeps sounding exactly as its file says.
TEST(VoiceTest, ZoneWithOverrideKeepsItsOwnFilterAndEnvelope) {
    Voice ins;
    ins.filter.cutoff_hz = 1234.0f;
    ins.env[0].attack_s = 0.2f;

    Zone z = MakeZone(1, 0, 127, 1, 127);
    z.cutoff_hz = 3000.0f;
    z.attack_s = 0.9f;
    z.decay_s = 0.8f;
    z.sustain = 0.7f;
    z.release_s = 0.6f;
    z.flags = ZONE_FLAG_OWN_FILTER_ENV;
    ins.osc.zones[0] = z;

    FakeSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];
    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_FLOAT_EQ(out[0].filter_cutoff_hz, 3000.0f);
    EXPECT_FLOAT_EQ(out[0].attack_s, 0.9f);
    EXPECT_FLOAT_EQ(out[0].decay_s, 0.8f);
    EXPECT_FLOAT_EQ(out[0].sustain_level, 0.7f);
    EXPECT_FLOAT_EQ(out[0].release_s, 0.6f);
}

// Resonance has no per-zone field, so it comes from the Voice whether
// the zone overrides the rest or not - stated here so a later zone
// resonance field cannot change this silently.
TEST(VoiceTest, ResonanceAlwaysComesFromTheVoice) {
    Voice ins;
    ins.filter.resonance = 0.42f;
    FakeSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];

    for (uint8_t flags: {uint8_t(0), uint8_t(ZONE_FLAG_OWN_FILTER_ENV)}) {
        Zone z = MakeZone(1, 0, 127, 1, 127);
        z.flags = flags;
        ins.osc.zones[0] = z;
        ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 1);
        EXPECT_FLOAT_EQ(out[0].filter_resonance, 0.42f) << "flags " << int(flags);
    }
}

// A default Voice must resolve to exactly the values the engine used
// before it owned any: an untouched Track sounds the same as it always did.
TEST(VoiceTest, DefaultVoiceMatchesTheOldEngineDefaults) {
    Voice ins;
    ins.osc.zones[0] = MakeZone(1, 0, 127, 1, 127);
    FakeSampleBank samples;
    VoiceTriggerParams out[kMaxLayerTriggers];

    ASSERT_EQ(ResolveNoteOn(ins, 0, 60, 100, samples.Resolver(), out, kMaxLayerTriggers), 1);
    EXPECT_FLOAT_EQ(out[0].filter_cutoff_hz, 20000.0f);
    EXPECT_FLOAT_EQ(out[0].filter_resonance, 0.0f);
    EXPECT_FLOAT_EQ(out[0].attack_s, 0.001f);
    EXPECT_FLOAT_EQ(out[0].decay_s, 0.05f);
    EXPECT_FLOAT_EQ(out[0].sustain_level, 0.8f);
    EXPECT_FLOAT_EQ(out[0].release_s, 0.1f);
}

TEST(VoiceTest, FreshVoiceHasNoOrigin) {
    // Origin::None is what makes an unbound slot drop its notes: nothing to
    // resolve against, rather than a guess at a registry.
    Voice ins;
    EXPECT_EQ(ins.origin, VoiceOrigin::None);
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    for (uint8_t s = 0; s < kNumTracks; ++s) {
        EXPECT_EQ(tracks.VoiceSoundAt(s).origin, VoiceOrigin::None);
    }
}

// ---------------------------------------------------------------------------
// Track settings and MIDI routing (track-and-patch-model.md §2.2)
// ---------------------------------------------------------------------------

// Tests speak in MIDI channel numbers as a user reads them (1..16); the
// routing API takes the wire's 0-based nibble. Converting here by name keeps
// "MIDI channel 5" out of the tests as a bare 4.
static uint8_t OnMidiChannel(uint8_t display_channel) {
    return WaveX::Protocol::MidiDisplayToWireChannel(display_channel);
}

// The default is multi/poly mode: Track t listens on MIDI channel t+1, which
// is precisely the 1:1 mapping the engine had before Tracks had a midi_in.
// A user who never opens the Track page must hear no change.
TEST(TrackRoutingTest, DefaultIsOneChannelPerTrack) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    // Track index t is displayed as "Track t+1" and listens on MIDI t+1:
    // Track 1 -> MIDI 1, straight down the line.
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        EXPECT_EQ(tracks.At(t).midi_in, t + 1) << "track " << int(t);
    }
    for (uint8_t midi_ch = 1; midi_ch <= 16; ++midi_ch) {
        uint8_t out[kNumTracks];
        const uint8_t n = tracks.TracksForMidiChannel(OnMidiChannel(midi_ch), out, kNumTracks);
        ASSERT_EQ(n, 1) << "MIDI channel " << int(midi_ch);
        EXPECT_EQ(out[0], midi_ch - 1);
    }
}

// Several Tracks on one channel is a layer - the point of routing on the
// backend rather than filtering on the frontend.
TEST(TrackRoutingTest, OmniTracksAllHearEveryChannel) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    tracks.At(2).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OMNI;
    tracks.At(7).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OMNI;
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        if (t != 2 && t != 7)
            tracks.At(t).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OFF;
    }

    for (uint8_t ch = 0; ch < 16; ++ch) {
        uint8_t out[kNumTracks];
        const uint8_t n = tracks.TracksForMidiChannel(ch, out, kNumTracks);
        ASSERT_EQ(n, 2) << "channel " << int(ch);
        EXPECT_EQ(out[0], 2);
        EXPECT_EQ(out[1], 7);
    }
}

TEST(TrackRoutingTest, TwoTracksOnOneChannelBothFire) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    tracks.At(0).midi_in = 5;
    tracks.At(9).midi_in = 5;
    // Track 4 defaults to MIDI 5 (t+1), so it is a third listener on this
    // channel unless it is moved out of the way. Setting it Off keeps this
    // test about the pair it names; DefaultsAlsoLayerOnTheSameChannel below
    // covers the case where the default is left in place.
    tracks.At(4).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OFF;

    uint8_t out[kNumTracks];
    const uint8_t n = tracks.TracksForMidiChannel(OnMidiChannel(5), out, kNumTracks);
    ASSERT_EQ(n, 2);
    EXPECT_EQ(out[0], 0);
    EXPECT_EQ(out[1], 9);
}

// Pointing a second Track at a channel that already has its default listener
// layers onto it rather than stealing it - the behaviour that makes "two
// Tracks omni" a layer, seen here with an ordinary channel.
TEST(TrackRoutingTest, DefaultsAlsoLayerOnTheSameChannel) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    tracks.At(0).midi_in = 5;  // Track 4 already listens on MIDI 5 by default

    uint8_t out[kNumTracks];
    const uint8_t n = tracks.TracksForMidiChannel(OnMidiChannel(5), out, kNumTracks);
    ASSERT_EQ(n, 2);
    EXPECT_EQ(out[0], 0);
    EXPECT_EQ(out[1], 4);
}

TEST(TrackRoutingTest, OffTracksHearNothing) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        tracks.At(t).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OFF;
    }
    for (uint8_t ch = 0; ch < 16; ++ch) {
        uint8_t out[kNumTracks];
        EXPECT_EQ(tracks.TracksForMidiChannel(ch, out, kNumTracks), 0) << "channel " << int(ch);
    }
}

// A sequencer-only Track: Off to MIDI, still reachable by a Track-addressed
// note. The engine's RouteNote() handles that case; here we pin down that
// Off really does exclude it from channel fan-out.
TEST(TrackRoutingTest, OffTrackIsSkippedButOthersStillFire) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    tracks.At(3).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OFF;

    uint8_t out[kNumTracks];
    const uint8_t n = tracks.TracksForMidiChannel(OnMidiChannel(4), out, kNumTracks);
    EXPECT_EQ(n, 0);  // Track index 3 ("Track 4") would have taken MIDI 4

    const uint8_t m = tracks.TracksForMidiChannel(OnMidiChannel(5), out, kNumTracks);
    ASSERT_EQ(m, 1);
    EXPECT_EQ(out[0], 4);
}

// The fan-out writes at most `max` entries. A caller sizing its buffer at
// fewer than 16 must not be overrun.
TEST(TrackRoutingTest, FanOutRespectsTheCallersCapacity) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        tracks.At(t).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OMNI;
    }
    uint8_t out[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t n = tracks.TracksForMidiChannel(0, out, 3);
    EXPECT_EQ(n, 3);
    EXPECT_EQ(out[0], 0);
    EXPECT_EQ(out[1], 1);
    EXPECT_EQ(out[2], 2);
    EXPECT_EQ(out[3], 0xFF);  // untouched
}

// Settings survive a Voice being replaced: they describe the Track's
// place in the machine, not the sound bound to it (§2.1).
TEST(TrackRoutingTest, SettingsAreIndependentOfTheVoice) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    tracks.At(6).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OMNI;
    tracks.At(6).poly_limit = 4;
    tracks.At(6).priority = 2;
    tracks.At(6).program_change = 1;

    auto* sound = voices.Create();
    ASSERT_TRUE(sound);
    ASSERT_TRUE(tracks.BindVoice(6, sound->id));

    EXPECT_EQ(tracks.At(6).midi_in, WaveX::Protocol::TRACK_MIDI_IN_OMNI);
    EXPECT_EQ(tracks.At(6).poly_limit, 4);
    EXPECT_EQ(tracks.At(6).priority, 2);
    EXPECT_EQ(tracks.At(6).program_change, 1);
}

TEST(TrackRoutingTest, ResetRoutingRestoresMultiMode) {
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        tracks.At(t).midi_in = WaveX::Protocol::TRACK_MIDI_IN_OFF;
    }
    tracks.ResetRouting();
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        EXPECT_EQ(tracks.At(t).midi_in, t + 1) << "track " << int(t);
    }
}

TEST(VoicePoolTest, TrackReferencesShareSoundAndUnassignPreservesIt) {
    VoicePool pool;
    PresetPool presets;
    Tracks tracks{&pool, &presets};
    auto* sound = pool.Create();
    ASSERT_NE(sound, nullptr);
    sound->sound.origin = VoiceOrigin::Built;
    ASSERT_TRUE(tracks.BindVoice(0, sound->id));
    ASSERT_TRUE(tracks.BindVoice(15, sound->id));
    tracks.At(15).midi_in = 3;
    sound->sound.filter.cutoff_hz = 1234;
    EXPECT_FLOAT_EQ(tracks.VoiceSoundAt(0).filter.cutoff_hz, 1234);
    EXPECT_FLOAT_EQ(tracks.VoiceSoundAt(15).filter.cutoff_hz, 1234);
    EXPECT_EQ(tracks.References(sound->id), 0x8001);
    EXPECT_FALSE(tracks.Remove(sound->id));
    ASSERT_TRUE(tracks.BindVoice(0, 0));
    ASSERT_TRUE(tracks.BindVoice(15, 0));
    EXPECT_EQ(tracks.Bound(0), nullptr);
    EXPECT_EQ(pool.Find(sound->id), sound);
    EXPECT_EQ(tracks.At(15).midi_in, 3);
    EXPECT_EQ(pool.Count(), 1);
}

TEST(VoicePoolTest, StorageReuseAndProjectReplacementNeverReuseAnId) {
    VoicePool pool;
    auto* first = pool.Create();
    ASSERT_TRUE(first);
    const uint32_t old = first->id;
    ASSERT_TRUE(pool.Remove(old));
    auto* replacement = pool.Create();
    ASSERT_TRUE(replacement);
    EXPECT_GT(replacement->id, old);
    EXPECT_EQ(pool.Find(old), nullptr);
    VoicePool next_project;
    auto* next = next_project.Create();
    ASSERT_TRUE(next);
    EXPECT_GT(next->id, replacement->id);
    std::printf("Voice Pool: %zu bytes; Record: %zu; Tracks: %zu\n",
                sizeof(VoicePool),
                sizeof(VoicePool::Record),
                sizeof(Tracks));
}

TEST(VoicePoolTest, CreateAtRestoresANumberedSlotAndRefusesOccupiedOrInvalidSlots) {
    auto pool = std::make_unique<VoicePool>();
    const uint8_t last = VoicePool::kCapacity - 1;
    auto* high = pool->CreateAt(last);
    ASSERT_TRUE(high);
    EXPECT_EQ(pool->Slot(high->id), last);
    EXPECT_EQ(pool->CreateAt(last), nullptr);
    EXPECT_EQ(pool->CreateAt(VoicePool::kCapacity), nullptr);
    auto* low = pool->Create();
    ASSERT_TRUE(low);
    EXPECT_EQ(pool->Slot(low->id), 0);
    EXPECT_GT(low->id, high->id);
    EXPECT_EQ(pool->Count(), 2);
}
