#include <gtest/gtest.h>

#include "audio/sequencer_voice_map.hpp"
#include "preset_test_support.hpp"
#include <cmath>
#include <memory>

using namespace WaveX;
using namespace WaveX::AudioEngine;

namespace {
// Eight Voices addressed by Voice Pool slot. Each zone resolves to a distinct
// 64-frame buffer so a prepared trigger's sample pointer says which zone it is.
class PresetFlattenTest : public ::testing::Test {
   protected:
    static constexpr int kVoices = 8;
    static constexpr int kSamples = 256;
    int16_t samples[kSamples][64]{};
    Voice voices[kVoices];
    SequencerVoiceMap map;
    uint16_t next_sample = 1;
    Preset preset;

    SampleResolver resolver{this, [](const void* ctx, uint16_t id) {
                                const auto* self = static_cast<const PresetFlattenTest*>(ctx);
                                SampleRef ref;
                                if (id > 0 && id <= kSamples) {
                                    ref.data = self->samples[id - 1];
                                    ref.frames = 64;
                                }
                                return ref;
                            }};
    SequencerVoiceMap::VoiceSource source{
        this, [](const void* ctx, uint8_t slot) -> const Voice* {
            const auto* self = static_cast<const PresetFlattenTest*>(ctx);
            return slot < kVoices && self->voices[slot].origin != VoiceOrigin::None
                       ? &self->voices[slot]
                       : nullptr;
        }};

    // Appends a zone to `voice` and returns the sample pointer it resolves to.
    const int16_t* AddZone(
        uint8_t voice, uint8_t key_lo, uint8_t key_hi, uint8_t vel_lo = 1, uint8_t vel_hi = 127) {
        auto& v = voices[voice];
        v.origin = VoiceOrigin::Built;
        for (auto& z: v.osc.zones) {
            if (z.in_use)
                continue;
            z.in_use = true;
            z.sample_id = next_sample++;
            z.key_lo = key_lo;
            z.key_hi = key_hi;
            z.vel_lo = vel_lo;
            z.vel_hi = vel_hi;
            z.root_note = 60;
            return samples[z.sample_id - 1];
        }
        ADD_FAILURE() << "voice " << int(voice) << " has no free zone";
        return nullptr;
    }
    VoiceRef& Ref(uint8_t voice, uint8_t key_lo = 0, uint8_t key_hi = 127) {
        auto& r = preset.refs[preset.count++];
        r = VoiceRef{};
        r.voice = voice;
        r.key_lo = key_lo;
        r.key_hi = key_hi;
        return r;
    }
    bool Prepare(uint8_t track = 0, const WaveX::Allocation::Override& allocation = {}) {
        return map.PrepareTrack(track, &preset, source, resolver, {}, allocation);
    }
};
}  // namespace

TEST_F(PresetFlattenTest, TwoRefsSplitAtAKeyEachOwnTheirHalf) {
    const auto* low = AddZone(0, 0, 127);
    const auto* high = AddZone(1, 0, 127);
    Ref(0, 0, 59);
    Ref(1, 60, 127);
    ASSERT_TRUE(Prepare());
    EXPECT_EQ(map.tracks[0].count, 2);  // one zone per ref
    VoiceTriggerParams out[4];
    ASSERT_EQ(map.Resolve(0, 59, 100, out), 1);
    EXPECT_EQ(out[0].sample, low);
    EXPECT_EQ(out[0].layer, 0);
    ASSERT_EQ(map.Resolve(0, 60, 100, out), 1);
    EXPECT_EQ(out[0].sample, high);
    EXPECT_EQ(out[0].layer, 1);
    EXPECT_EQ(map.Resolve(0, 0, 100, out), 1);
    EXPECT_EQ(map.Resolve(0, 127, 100, out), 1);
}

TEST_F(PresetFlattenTest, ARefWindowNarrowsTheVoiceZonesItIntersects) {
    const auto* zone_a = AddZone(0, 30, 50);
    const auto* zone_b = AddZone(0, 51, 80);
    Ref(0, 40, 60);  // the window cuts zone A to 40-50 and zone B to 51-60
    ASSERT_TRUE(Prepare());
    ASSERT_EQ(map.tracks[0].count, 2);
    EXPECT_EQ(map.tracks[0].keys[0].key_lo, 40);
    EXPECT_EQ(map.tracks[0].keys[0].key_hi, 50);
    EXPECT_EQ(map.tracks[0].keys[1].key_lo, 51);
    EXPECT_EQ(map.tracks[0].keys[1].key_hi, 60);
    VoiceTriggerParams out[4];
    EXPECT_EQ(map.Resolve(0, 39, 100, out), 0);
    ASSERT_EQ(map.Resolve(0, 45, 100, out), 1);
    EXPECT_EQ(out[0].sample, zone_a);
    ASSERT_EQ(map.Resolve(0, 55, 100, out), 1);
    EXPECT_EQ(out[0].sample, zone_b);
    EXPECT_EQ(map.Resolve(0, 61, 100, out), 0);
}

TEST_F(PresetFlattenTest, ALayeredStackFiresEveryRefInOrder) {
    const auto* first = AddZone(0, 0, 127);
    const auto* second = AddZone(1, 0, 127);
    const auto* third = AddZone(2, 0, 127);
    Ref(0);
    Ref(1);
    Ref(2);
    ASSERT_TRUE(Prepare());
    VoiceTriggerParams out[4];
    ASSERT_EQ(map.Resolve(0, 64, 100, out), 3);
    EXPECT_EQ(out[0].sample, first);
    EXPECT_EQ(out[1].sample, second);
    EXPECT_EQ(out[2].sample, third);
    for (uint8_t i = 0; i < 3; ++i)
        EXPECT_EQ(out[i].layer, i);
}

TEST_F(PresetFlattenTest, VelocityWindowsIntersectTheZoneAndKeepTheZoneFadeSpan) {
    const auto* soft = AddZone(0, 0, 127, 1, 90);
    voices[0].osc.zones[0].flags = ZONE_FLAG_VEL_XFADE;  // ramps up across 1-90
    auto& ref = Ref(0);
    ref.vel_lo = 64;
    ref.vel_hi = 127;
    ASSERT_TRUE(Prepare());
    ASSERT_EQ(map.tracks[0].count, 1);
    EXPECT_EQ(map.tracks[0].keys[0].vel_lo, 64);
    EXPECT_EQ(map.tracks[0].keys[0].vel_hi, 90);
    EXPECT_EQ(map.tracks[0].keys[0].fade_lo, 1);
    EXPECT_EQ(map.tracks[0].keys[0].fade_hi, 90);
    VoiceTriggerParams out[4];
    EXPECT_EQ(map.Resolve(0, 60, 63, out), 0);
    ASSERT_EQ(map.Resolve(0, 60, 64, out), 1);
    EXPECT_EQ(out[0].sample, soft);
    // The crossfade still ramps over the zone's own 1-90 span, not the window.
    ASSERT_EQ(map.Resolve(0, 60, 90, out), 1);
    VoiceTriggerParams full;
    SequencerVoiceMap reference;
    Preset whole;
    whole.count = 1;
    whole.refs[0].voice = 0;
    ASSERT_TRUE(reference.PrepareTrack(0, &whole, source, resolver));
    ASSERT_EQ(reference.Resolve(0, 60, 90, &full, 1), 1);
    EXPECT_FLOAT_EQ(out[0].gain_mul, full.gain_mul);
    EXPECT_EQ(map.Resolve(0, 60, 91, out), 0);
    // Two refs with disjoint velocity windows are a velocity switch.
    preset = Preset{};
    const auto* loud = AddZone(1, 0, 127);
    auto& soft_ref = Ref(0);
    soft_ref.vel_hi = 63;
    auto& loud_ref = Ref(1);
    loud_ref.vel_lo = 64;
    ASSERT_TRUE(Prepare());
    ASSERT_EQ(map.Resolve(0, 60, 63, out), 1);
    EXPECT_EQ(out[0].sample, soft);
    ASSERT_EQ(map.Resolve(0, 60, 64, out), 1);
    EXPECT_EQ(out[0].sample, loud);
}

TEST_F(PresetFlattenTest, RefAndPresetGainPanAndTuneFoldIntoThePreparedTrigger) {
    AddZone(0, 0, 127);
    auto& plain = Ref(0);
    ASSERT_TRUE(Prepare(0));
    VoiceTriggerParams base;
    ASSERT_EQ(map.Resolve(0, 60, 100, &base, 1), 1);

    plain.volume = 0.5f;
    plain.pan = 0.25f;
    plain.coarse_tune = 7;
    plain.fine_tune = 50;
    preset.master_volume = 0.5f;
    preset.transpose = -2;
    ASSERT_TRUE(Prepare(1));
    VoiceTriggerParams folded;
    ASSERT_EQ(map.Resolve(1, 60, 100, &folded, 1), 1);
    EXPECT_FLOAT_EQ(folded.gain_mul, base.gain_mul * 0.25f);
    EXPECT_FLOAT_EQ(folded.pan, base.pan + 0.25f);
    EXPECT_FLOAT_EQ(folded.zone_pan, base.zone_pan + 0.25f);  // survives live Voice edits
    const float ratio = std::pow(2.0f, (7.0f - 2.0f + 0.5f) / 12.0f);
    EXPECT_NEAR(folded.pitch_ratio_mul, base.pitch_ratio_mul * ratio, 1e-5);
    EXPECT_NEAR(folded.dry_pitch_ratio, base.dry_pitch_ratio * ratio, 1e-5);
    // Track 0 was prepared before the fold and is untouched.
    ASSERT_EQ(map.Resolve(0, 60, 100, &base, 1), 1);
    EXPECT_FLOAT_EQ(base.pan, folded.pan - 0.25f);
}

TEST_F(PresetFlattenTest, AtMostFourLayersFireAcrossRefsTakenInOrder) {
    const int16_t* zones[3][2];
    for (uint8_t v = 0; v < 3; ++v) {
        zones[v][0] = AddZone(v, 0, 127);
        zones[v][1] = AddZone(v, 0, 127);
        Ref(v);
    }
    ASSERT_TRUE(Prepare());
    EXPECT_EQ(map.tracks[0].count, 6);
    VoiceTriggerParams out[kMaxLayerTriggers + 2];
    ASSERT_EQ(map.Resolve(0, 64, 100, out), kMaxLayerTriggers);
    EXPECT_EQ(out[0].sample, zones[0][0]);
    EXPECT_EQ(out[1].sample, zones[0][1]);
    EXPECT_EQ(out[2].sample, zones[1][0]);
    EXPECT_EQ(out[3].sample, zones[1][1]);  // the third ref never fires
    EXPECT_EQ(out[2].layer, 1);
    EXPECT_EQ(map.Resolve(0, 64, 100, out, 2), 2);
}

TEST_F(PresetFlattenTest, MoreThanTheKeyCapacityIsReportedNotSilentlyAccepted) {
    // Four full Voices flatten to exactly 128 keys; a fifth ref overflows.
    for (uint8_t v = 0; v < 5; ++v) {
        for (uint8_t z = 0; z < kMaxZones; ++z)
            AddZone(v, 0, 127);
        Ref(v);
    }
    preset.count = 4;
    EXPECT_EQ(FlattenedKeyCountBy(preset, [this](uint8_t slot) { return source.Get(slot); }), 128);
    EXPECT_TRUE(Prepare());
    EXPECT_EQ(map.tracks[0].count, 128);
    preset.count = 5;
    EXPECT_EQ(FlattenedKeyCountBy(preset, [this](uint8_t slot) { return source.Get(slot); }), 160);
    EXPECT_FALSE(Prepare());  // the caller learns the stack no longer fits
    EXPECT_EQ(map.tracks[0].count, kMaxPresetKeys);
    VoiceTriggerParams out[4];
    EXPECT_EQ(map.Resolve(0, 64, 100, out), 4);  // what fit still plays, in order
    for (uint8_t i = 0; i < 4; ++i)
        EXPECT_EQ(out[i].layer, 0);
}

TEST_F(PresetFlattenTest, DrumRowKindComesFromThePresetTypeNotTheVoiceMode) {
    AddZone(0, 36, 36);
    voices[0].mode = VoiceMode::Keyboard;
    Ref(0);
    preset.type = PresetType::Drum;  // a keyboard Voice in a drum Preset: a drum row
    ASSERT_TRUE(Prepare(3));
    EXPECT_EQ(map.DrumTracks(), 1u << 3);
    voices[1].mode = VoiceMode::Drum;
    AddZone(1, 36, 36);
    Preset melodic;
    melodic.type = PresetType::Melodic;  // a kit Voice in a melodic Preset: a note row
    melodic.count = 1;
    melodic.refs[0].voice = 1;
    ASSERT_TRUE(map.PrepareTrack(5, &melodic, source, resolver));
    EXPECT_EQ(map.DrumTracks(), 1u << 3);
    EXPECT_TRUE(map.tracks[5].keyboard);
    ASSERT_TRUE(map.PrepareTrack(3, nullptr, source, resolver));  // unbound: not a drum row
    EXPECT_EQ(map.DrumTracks(), 0u);
}

TEST_F(PresetFlattenTest, TheDirectPadLookupServesOnlySingleKitPresets) {
    voices[0].mode = VoiceMode::Drum;
    for (uint8_t pad = 0; pad < 16; ++pad)
        AddZone(0, static_cast<uint8_t>(36 + pad), static_cast<uint8_t>(36 + pad));
    Ref(0);
    preset.type = PresetType::Drum;
    ASSERT_TRUE(Prepare());
    EXPECT_TRUE(map.tracks[0].direct_drum);
    EXPECT_EQ(map.tracks[0].drum_base, 36);
    VoiceTriggerParams out[4];
    EXPECT_EQ(map.Resolve(0, 36, 100, out), 1);
    EXPECT_EQ(map.Resolve(0, 51, 100, out), 1);
    EXPECT_EQ(map.Resolve(0, 52, 100, out), 0);
    // A second ref (a layered kit) falls back to the ordered scan and fires both.
    voices[1].mode = VoiceMode::Drum;
    for (uint8_t pad = 0; pad < 16; ++pad)
        AddZone(1, static_cast<uint8_t>(36 + pad), static_cast<uint8_t>(36 + pad));
    Ref(1);
    ASSERT_TRUE(Prepare());
    EXPECT_FALSE(map.tracks[0].direct_drum);
    ASSERT_EQ(map.Resolve(0, 40, 100, out), 2);
    EXPECT_EQ(out[0].layer, 0);
    EXPECT_EQ(out[1].layer, 1);
    EXPECT_EQ(map.Resolve(0, 52, 100, out), 0);
}

TEST_F(PresetFlattenTest, AllocationPolicyIsTheTrackOverrideElseTheFirstMatchingRefsVoice) {
    voices[0].allocation = {
        WaveX::Allocation::PlayMode::Mono, 1, WaveX::Allocation::StealFrom::OwnOnly};
    voices[1].allocation = {
        WaveX::Allocation::PlayMode::Poly, 5, WaveX::Allocation::StealFrom::Any};
    AddZone(0, 0, 59);
    AddZone(1, 60, 127);
    Ref(0, 0, 59);
    Ref(1, 60, 127);
    ASSERT_TRUE(Prepare());
    const auto low = map.Describe(map.Select(0, 40, 100));
    const auto high = map.Describe(map.Select(0, 70, 100));
    EXPECT_EQ(low.policy, voices[0].allocation);
    EXPECT_EQ(high.policy, voices[1].allocation);
    EXPECT_EQ(map.tracks[0].policy, voices[0].allocation);  // the summary: first ref
    EXPECT_FALSE(map.tracks[0].override_policy);

    WaveX::Allocation::Override forced;
    forced.inherit = false;
    forced.policy = {WaveX::Allocation::PlayMode::Poly, 2, WaveX::Allocation::StealFrom::OwnFirst};
    ASSERT_TRUE(Prepare(0, forced));
    EXPECT_TRUE(map.tracks[0].override_policy);
    EXPECT_EQ(map.Describe(map.Select(0, 40, 100)).policy, forced.policy);
    EXPECT_EQ(map.Describe(map.Select(0, 70, 100)).policy, forced.policy);
    // The override outlives a mailbox copy.
    SequencerVoiceMap copy;
    copy.CopyLiveFrom(map);
    EXPECT_EQ(copy.Describe(copy.Select(0, 70, 100)).policy, forced.policy);
}

TEST_F(PresetFlattenTest, PadAllocationFieldsComeFromTheKeyThatFired) {
    voices[0].mode = VoiceMode::Drum;
    voices[1].mode = VoiceMode::Drum;
    AddZone(0, 36, 36);
    AddZone(1, 36, 36);
    voices[0].osc.zones[0].pad_limit = 2;
    voices[0].osc.zones[0].steal_group = 3;
    voices[1].osc.zones[0].pad_limit = 6;
    voices[1].osc.zones[0].protect = true;
    Ref(0, 0, 127);
    Ref(1, 0, 127);
    preset.type = PresetType::Drum;
    ASSERT_TRUE(Prepare());
    const auto both = map.Describe(map.Select(0, 36, 100));
    EXPECT_EQ(both.count, 2);
    EXPECT_EQ(both.pad.id, 37);  // pad identity is the note
    EXPECT_EQ(both.pad_limit, 2);
    EXPECT_EQ(both.pad.steal, 3);
    EXPECT_TRUE(both.pad.protect);  // any protected layer protects the whole note
    // Narrow the first ref away from the note: the second key's fields apply.
    preset.refs[0].key_lo = 37;
    ASSERT_TRUE(Prepare());
    const auto only = map.Describe(map.Select(0, 36, 100));
    EXPECT_EQ(only.count, 1);
    EXPECT_EQ(only.pad_limit, 6);
    EXPECT_EQ(only.pad.steal, 0);
}

TEST_F(PresetFlattenTest, UnresolvedEmptyAndMissingVoicesContributeNothing) {
    AddZone(1, 0, 127);
    voices[1].osc.zones[1].in_use = true;  // a zone whose sample does not resolve
    voices[1].osc.zones[1].sample_id = 0;
    Ref(0);  // empty Voice slot
    Ref(1);
    Ref(7);  // never populated
    ASSERT_TRUE(Prepare());
    EXPECT_EQ(map.tracks[0].count, 1);
    VoiceTriggerParams out[4];
    ASSERT_EQ(map.Resolve(0, 60, 100, out), 1);
    EXPECT_EQ(out[0].layer, 1);  // the layer is the ref index, not the key index
}
