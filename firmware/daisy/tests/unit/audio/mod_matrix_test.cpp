// Tests for the modulation matrix (roadmap Phase 2.5 item 4; design:
// docs/features/param-locks-and-modulation.md §3).
//
// The matrix is pure, so everything about it is checkable here: the curves,
// the depth scaling, that slots on one destination sum rather than overwrite,
// and the identities that stop a patch with no modulation from changing the
// sound at all.

#include "audio/mod_matrix.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>

using namespace WaveX::AudioEngine;

namespace {

class ModMatrix : public ::testing::Test {
   protected:
    void SetUp() override { InitModulationExpTable(); }
};

ModSlot Slot(
    uint8_t source, uint8_t dest, int16_t depth, uint8_t curve = CURVE_LINEAR, uint8_t flags = 0) {
    ModSlot s;
    s.source = source;
    s.dest = dest;
    s.depth = depth;
    s.curve = curve;
    s.flags = flags;
    return s;
}

constexpr int16_t kFullDepth = 32767;

// The most important property in the file: a voice with no modulation must be
// bit-identical to one with no matrix at all. Every multiplier is unity and
// the pan offset is zero, so composing them onto a voice is a no-op.
TEST_F(ModMatrix, EmptyMatrixIsAnIdentity) {
    ModSources sources;
    const ModDestinations out = EvaluateModMatrix(nullptr, 0, sources);
    EXPECT_FLOAT_EQ(out.cutoff_mul, 1.0f);
    EXPECT_FLOAT_EQ(out.gain_mul, 1.0f);
    EXPECT_FLOAT_EQ(out.pitch_mul, 1.0f);
    EXPECT_FLOAT_EQ(out.pan_offset, 0.0f);
}

TEST_F(ModMatrix, SlotWithZeroDepthIsAlsoAnIdentity) {
    ModSlot slots[] = {Slot(SRC_LFO1, DEST_CUTOFF, 0)};
    ModSources sources;
    sources.lfo1 = 1.0f;
    const ModDestinations out = EvaluateModMatrix(slots, 1, sources);
    EXPECT_FLOAT_EQ(out.cutoff_mul, 1.0f);
}

TEST_F(ModMatrix, UnroutedSourceOrDestIsIgnored) {
    ModSlot slots[] = {
        Slot(SRC_NONE, DEST_CUTOFF, kFullDepth),
        Slot(SRC_LFO1, DEST_NONE, kFullDepth),
    };
    ModSources sources;
    sources.lfo1 = 1.0f;
    const ModDestinations out = EvaluateModMatrix(slots, 2, sources);
    EXPECT_FLOAT_EQ(out.cutoff_mul, 1.0f);
}

TEST_F(ModMatrix, FullDepthCutoffMovesTheDocumentedOctaves) {
    ModSlot slots[] = {Slot(SRC_LFO1, DEST_CUTOFF, kFullDepth)};
    ModSources sources;

    sources.lfo1 = 1.0f;
    EXPECT_NEAR(
        EvaluateModMatrix(slots, 1, sources).cutoff_mul, std::pow(2.0f, kModCutoffOctaves), 0.01f);

    sources.lfo1 = -1.0f;
    EXPECT_NEAR(EvaluateModMatrix(slots, 1, sources).cutoff_mul,
                std::pow(2.0f, -kModCutoffOctaves),
                0.001f);
}

// Frequency modulation has to be multiplicative, or the same depth would mean
// something different at 200 Hz than at 2 kHz.
TEST_F(ModMatrix, CutoffIsMultiplicativeAndSymmetricInOctaves) {
    ModSlot slots[] = {Slot(SRC_LFO1, DEST_CUTOFF, kFullDepth)};
    ModSources up, down;
    up.lfo1 = 0.5f;
    down.lfo1 = -0.5f;

    const float a = EvaluateModMatrix(slots, 1, up).cutoff_mul;
    const float b = EvaluateModMatrix(slots, 1, down).cutoff_mul;
    EXPECT_NEAR(a * b, 1.0f, 0.001f) << "equal and opposite depths must cancel";
}

TEST_F(ModMatrix, PitchFullDepthIsTheDocumentedSemitones) {
    ModSlot slots[] = {Slot(SRC_LFO_VOICE, DEST_PITCH, kFullDepth)};
    ModSources sources;
    sources.lfo_voice = 1.0f;
    const float expected = std::pow(2.0f, kModPitchSemitones / 12.0f);
    EXPECT_NEAR(EvaluateModMatrix(slots, 1, sources).pitch_mul, expected, 0.0001f);
}

// A full negative gain depth must mute, not invert. An inverted waveform is
// not "quieter" - it is the same level with the phase flipped.
TEST_F(ModMatrix, GainFloorsAtSilenceRatherThanInverting) {
    ModSlot slots[] = {Slot(SRC_MACRO_1, DEST_GAIN, -kFullDepth)};
    ModSources sources;
    sources.macro[0] = 1.0f;
    const ModDestinations out = EvaluateModMatrix(slots, 1, sources);
    EXPECT_FLOAT_EQ(out.gain_mul, 0.0f);

    // And well past full depth still floors rather than going negative.
    ModSlot deep[] = {Slot(SRC_MACRO_1, DEST_GAIN, -kFullDepth),
                      Slot(SRC_MACRO_2, DEST_GAIN, -kFullDepth)};
    sources.macro[1] = 1.0f;
    EXPECT_FLOAT_EQ(EvaluateModMatrix(deep, 2, sources).gain_mul, 0.0f);
}

TEST_F(ModMatrix, StackedGainRoutesAreCappedAtSixDecibels) {
    ModSlot slots[] = {Slot(SRC_MACRO_1, DEST_GAIN, kFullDepth),
                       Slot(SRC_MACRO_2, DEST_GAIN, kFullDepth),
                       Slot(SRC_VELOCITY, DEST_GAIN, kFullDepth)};
    ModSources sources;
    sources.macro[0] = 1.0f;
    sources.macro[1] = 1.0f;
    sources.velocity = 1.0f;
    EXPECT_FLOAT_EQ(EvaluateModMatrix(slots, 3, sources).gain_mul, 2.0f);
}

TEST_F(ModMatrix, PanOffsetIsClampedToTheVoiceRange) {
    ModSlot slots[] = {Slot(SRC_MACRO_1, DEST_PAN, kFullDepth),
                       Slot(SRC_MACRO_2, DEST_PAN, kFullDepth)};
    ModSources sources;
    sources.macro[0] = 1.0f;
    sources.macro[1] = 1.0f;
    EXPECT_FLOAT_EQ(EvaluateModMatrix(slots, 2, sources).pan_offset, 1.0f);
}

// Two sources on one destination must behave like a mixer, not last-one-wins.
TEST_F(ModMatrix, SlotsOnTheSameDestinationSum) {
    ModSlot one[] = {Slot(SRC_LFO1, DEST_CUTOFF, kFullDepth / 2)};
    ModSlot two[] = {Slot(SRC_LFO1, DEST_CUTOFF, kFullDepth / 2),
                     Slot(SRC_LFO_VOICE2, DEST_CUTOFF, kFullDepth / 2)};
    ModSources sources;
    sources.lfo1 = 1.0f;
    sources.lfo_voice2 = 1.0f;

    const float single = EvaluateModMatrix(one, 1, sources).cutoff_mul;
    const float summed = EvaluateModMatrix(two, 2, sources).cutoff_mul;
    EXPECT_GT(summed, single) << "the second slot was ignored";
    // Two half-depth slots at full source == one full-depth slot.
    ModSlot full[] = {Slot(SRC_LFO1, DEST_CUTOFF, kFullDepth)};
    EXPECT_NEAR(summed, EvaluateModMatrix(full, 1, sources).cutoff_mul, 0.05f);
}

TEST_F(ModMatrix, OpposingSlotsCancel) {
    ModSlot slots[] = {Slot(SRC_LFO1, DEST_CUTOFF, kFullDepth),
                       Slot(SRC_LFO_VOICE2, DEST_CUTOFF, -kFullDepth)};
    ModSources sources;
    sources.lfo1 = 1.0f;
    sources.lfo_voice2 = 1.0f;
    EXPECT_NEAR(EvaluateModMatrix(slots, 2, sources).cutoff_mul, 1.0f, 0.001f);
}

TEST_F(ModMatrix, DestinationsAreIndependent) {
    ModSlot slots[] = {Slot(SRC_LFO1, DEST_CUTOFF, kFullDepth)};
    ModSources sources;
    sources.lfo1 = 1.0f;
    const ModDestinations out = EvaluateModMatrix(slots, 1, sources);
    EXPECT_GT(out.cutoff_mul, 1.0f);
    EXPECT_FLOAT_EQ(out.gain_mul, 1.0f) << "cutoff modulation leaked into gain";
    EXPECT_FLOAT_EQ(out.pitch_mul, 1.0f);
    EXPECT_FLOAT_EQ(out.pan_offset, 0.0f);
}

TEST_F(ModMatrix, UnipolarRemapCentresAUnipolarSource) {
    // A macro at 0.5 remapped to bipolar is 0, i.e. no modulation.
    ModSlot slots[] = {
        Slot(SRC_MACRO_1, DEST_CUTOFF, kFullDepth, CURVE_LINEAR, MOD_FLAG_UNIPOLAR_TO_BIPOLAR)};
    ModSources sources;
    sources.macro[0] = 0.5f;
    EXPECT_NEAR(EvaluateModMatrix(slots, 1, sources).cutoff_mul, 1.0f, 0.001f);

    // At 0 it should modulate fully downward.
    sources.macro[0] = 0.0f;
    EXPECT_LT(EvaluateModMatrix(slots, 1, sources).cutoff_mul, 1.0f);
}

TEST(ModCurves, AllAreExactAtTheEndpoints) {
    for (uint8_t curve: {CURVE_LINEAR, CURVE_EXPONENTIAL, CURVE_S}) {
        EXPECT_FLOAT_EQ(ApplyModCurve(0.0f, curve), 0.0f) << "curve " << int(curve);
        EXPECT_FLOAT_EQ(ApplyModCurve(1.0f, curve), 1.0f) << "curve " << int(curve);
        EXPECT_FLOAT_EQ(ApplyModCurve(-1.0f, curve), -1.0f) << "curve " << int(curve);
    }
}

// Sign preservation is what stops a bipolar source folding: without it a
// negative LFO half would come back positive and the vibrato would double in
// frequency while losing its downward swing.
TEST(ModCurves, PreserveSign) {
    for (uint8_t curve: {CURVE_LINEAR, CURVE_EXPONENTIAL, CURVE_S}) {
        EXPECT_LT(ApplyModCurve(-0.5f, curve), 0.0f) << "curve " << int(curve) << " folded";
        EXPECT_GT(ApplyModCurve(0.5f, curve), 0.0f);
        EXPECT_FLOAT_EQ(ApplyModCurve(-0.5f, curve), -ApplyModCurve(0.5f, curve));
    }
}

TEST(ModCurves, ExponentialGivesFinerControlNearZero) {
    EXPECT_LT(ApplyModCurve(0.25f, CURVE_EXPONENTIAL), ApplyModCurve(0.25f, CURVE_LINEAR));
    EXPECT_LT(ApplyModCurve(0.75f, CURVE_EXPONENTIAL), ApplyModCurve(0.75f, CURVE_LINEAR));
}

TEST(ModCurves, SCurveIsSlowAtBothEndsAndMidwayAtTheMiddle) {
    EXPECT_LT(ApplyModCurve(0.25f, CURVE_S), ApplyModCurve(0.25f, CURVE_LINEAR));
    EXPECT_GT(ApplyModCurve(0.75f, CURVE_S), ApplyModCurve(0.75f, CURVE_LINEAR));
    EXPECT_NEAR(ApplyModCurve(0.5f, CURVE_S), 0.5f, 0.0001f);
}

TEST_F(ModMatrix, AllEightSlotsAreEvaluated) {
    ModSlot slots[kMaxModSlots];
    for (uint8_t i = 0; i < kMaxModSlots; ++i) {
        slots[i] = Slot(SRC_MACRO_1, DEST_CUTOFF, kFullDepth / 8);
    }
    ModSources sources;
    sources.macro[0] = 1.0f;

    ModSlot one[] = {Slot(SRC_MACRO_1, DEST_CUTOFF, kFullDepth)};
    EXPECT_NEAR(EvaluateModMatrix(slots, kMaxModSlots, sources).cutoff_mul,
                EvaluateModMatrix(one, 1, sources).cutoff_mul,
                0.2f);
}

// The analog stage is deferred, so this source must contribute nothing rather
// than reading uninitialised state.
TEST_F(ModMatrix, ParaEnvSourceIsInertWhileAnalogIsDeferred) {
    ModSlot slots[] = {Slot(SRC_PARA_ENV, DEST_CUTOFF, kFullDepth)};
    ModSources sources;
    EXPECT_FLOAT_EQ(EvaluateModMatrix(slots, 1, sources).cutoff_mul, 1.0f);
}

TEST_F(ModMatrix, CountIsClampedToTheSlotLimit) {
    ModSlot slots[kMaxModSlots];
    for (uint8_t i = 0; i < kMaxModSlots; ++i) {
        slots[i] = Slot(SRC_MACRO_1, DEST_GAIN, 0);
    }
    ModSources sources;
    // An over-large count must not read past the array.
    EXPECT_FLOAT_EQ(EvaluateModMatrix(slots, 200, sources).gain_mul, 1.0f);
}

}  // namespace

TEST_F(ModMatrix, RetiredGlobalLfoSourceRemainsZero) {
    ModSources sources;
    EXPECT_FLOAT_EQ(sources.Get(SRC_LFO2), 0);
    sources.lfo_voice2 = .75f;
    EXPECT_FLOAT_EQ(sources.Get(SRC_LFO_VOICE2), .75f);
}

TEST_F(ModMatrix, ResonanceSumsSignedRoutesBeforeClamping) {
    ModSources source;
    source.velocity = .75f;
    source.env_aux = .5f;
    ModSlot slots[] = {Slot(SRC_VELOCITY, DEST_RESONANCE, 32767),
                       Slot(SRC_ENV_AUX, DEST_RESONANCE, -32767)};
    EXPECT_FLOAT_EQ(EvaluateModMatrix(slots, 2, source).resonance_offset, .25f);
    slots[1].depth = 32767;
    EXPECT_FLOAT_EQ(EvaluateModMatrix(slots, 2, source).resonance_offset, 1);
    slots[0].depth = slots[1].depth = -32767;
    EXPECT_FLOAT_EQ(EvaluateModMatrix(slots, 2, source).resonance_offset, -1);
    EXPECT_FLOAT_EQ(EvaluateModMatrix(nullptr, 0, source).resonance_offset, 0);
}
TEST_F(ModMatrix, ResonanceUsesCurveAndPolarityWithoutAffectingOtherDestinations) {
    ModSources source;
    source.velocity = .75f;
    ModSlot slot = Slot(SRC_VELOCITY, DEST_RESONANCE, 32767, CURVE_EXPONENTIAL, 1);
    auto result = EvaluateModMatrix(&slot, 1, source);
    EXPECT_FLOAT_EQ(result.resonance_offset, .25f);
    EXPECT_FLOAT_EQ(result.cutoff_mul, 1);
    EXPECT_FLOAT_EQ(result.pitch_mul, 1);
    EXPECT_FLOAT_EQ(result.gain_mul, 1);
    EXPECT_FLOAT_EQ(result.pan_offset, 0);
}

TEST_F(ModMatrix, OscillatorPitchRoutesSumAndComposeWithCommonPitch) {
    ModSources s;
    s.velocity = 1;
    s.lfo_voice = -.5f;
    ModSlot slots[] = {
        Slot(SRC_VELOCITY, DEST_OSC1_PITCH, 32767),
        Slot(SRC_LFO_VOICE, DEST_OSC1_PITCH, 32767),
        Slot(SRC_VELOCITY, DEST_PITCH, 32767),
    };
    auto out = EvaluateModMatrix(slots, 3, s);
    EXPECT_NEAR(out.oscillator_pitch_mul, std::pow(2.f, 1.f / 12), 1e-6);
    EXPECT_NEAR(out.pitch_mul, std::pow(2.f, 2.f / 12), 1e-6);
    EXPECT_FLOAT_EQ(out.cutoff_mul, 1);
    EXPECT_FLOAT_EQ(out.gain_mul, 1);
    EXPECT_FLOAT_EQ(out.resonance_offset, 0);
    slots[1].depth = 0;
    slots[0].depth = 0;
    out = EvaluateModMatrix(slots, 3, s);
    EXPECT_FLOAT_EQ(out.oscillator_pitch_mul, 1);
}
TEST_F(ModMatrix, OscillatorPitchCurvesPolarityAndCancelledRoutesReturnIdentity) {
    ModSources s;
    s.velocity = .75f;
    ModSlot slots[] = {
        Slot(SRC_VELOCITY, DEST_OSC1_PITCH, 32767, CURVE_EXPONENTIAL, MOD_FLAG_UNIPOLAR_TO_BIPOLAR),
        Slot(
            SRC_VELOCITY, DEST_OSC1_PITCH, -32767, CURVE_EXPONENTIAL, MOD_FLAG_UNIPOLAR_TO_BIPOLAR),
    };
    auto out = EvaluateModMatrix(slots, 1, s);
    EXPECT_NEAR(out.oscillator_pitch_mul, std::pow(2.f, .5f / 12), 1e-6);
    EXPECT_FLOAT_EQ(out.pitch_mul, 1);
    out = EvaluateModMatrix(slots, 2, s);
    EXPECT_FLOAT_EQ(out.oscillator_pitch_mul, 1);
    out = EvaluateModMatrix(nullptr, 0, s);
    EXPECT_FLOAT_EQ(out.oscillator_pitch_mul, 1);
}

TEST_F(ModMatrix, CachedMappingsMatchFreshEvaluationAcrossSourceAndRouteEdits) {
    ModScaleCache cache;
    ModSources sources;
    ModSlot slots[kMaxModSlots] = {};
    const uint8_t destinations[] = {DEST_CUTOFF, DEST_PITCH, DEST_OSC1_PITCH, DEST_LFO1_RATE};
    for (int tick = 0; tick < 120; ++tick) {
        sources.velocity = float((tick / 3) % 11) / 10.f;
        for (uint8_t i = 0; i < 4; ++i) {
            slots[i] = Slot(SRC_VELOCITY,
                            destinations[i],
                            21000,
                            static_cast<uint8_t>((tick / 15) % 3),
                            static_cast<uint8_t>((tick / 30) % 2));
            slots[i + 4] = slots[i];
            slots[i + 4].depth = tick % 5 == 0 ? -21000 : 7000;
        }
        const ModSlot* active = tick % 13 == 0 ? nullptr : slots;
        const auto expected = EvaluateModMatrix(active, kMaxModSlots, sources);
        const auto actual = EvaluateModMatrix(active, kMaxModSlots, sources, &cache);
        EXPECT_EQ(actual.cutoff_mul, expected.cutoff_mul) << tick;
        EXPECT_EQ(actual.pitch_mul, expected.pitch_mul) << tick;
        EXPECT_EQ(actual.oscillator_pitch_mul, expected.oscillator_pitch_mul) << tick;
        EXPECT_EQ(actual.lfo_rate_mul[0], expected.lfo_rate_mul[0]) << tick;
        EXPECT_EQ(actual.gain_mul, expected.gain_mul);
        EXPECT_EQ(actual.pan_offset, expected.pan_offset);
        EXPECT_EQ(actual.resonance_offset, expected.resonance_offset);
    }
}

TEST_F(ModMatrix, LfoRatesSumClampAndClearIndependently) {
    ModSources sources;
    sources.velocity = 1;
    ModSlot slots[] = {
        Slot(SRC_VELOCITY, DEST_LFO1_RATE, 32767),
        Slot(SRC_VELOCITY, DEST_LFO1_RATE, 32767),
        Slot(SRC_VELOCITY, DEST_LFO2_RATE, -32767),
    };
    ModScaleCache cache;
    auto value = EvaluateModMatrix(slots, 3, sources, &cache);
    EXPECT_FLOAT_EQ(value.lfo_rate_mul[0], 16.f);
    EXPECT_FLOAT_EQ(value.lfo_rate_mul[1], .0625f);
    slots[1].depth = -32767;
    value = EvaluateModMatrix(slots, 3, sources, &cache);
    EXPECT_FLOAT_EQ(value.lfo_rate_mul[0], 1.f);
    value = EvaluateModMatrix(nullptr, 0, sources, &cache);
    EXPECT_FLOAT_EQ(value.lfo_rate_mul[0], 1.f);
    EXPECT_FLOAT_EQ(value.lfo_rate_mul[1], 1.f);
}

// Pin float accuracy for changing exponents independently of the cache's own
// implementation. The nominal eight-route cutoff span is +/-32 octaves.
TEST_F(ModMatrix, ExponentialMappingsStayAccurateAcrossMovingSources) {
    ModScaleCache cache;
    double worst_relative = 0;
    for (int i = -32768; i <= 32768; ++i) {
        const float power = static_cast<float>(i) / 1023.f;
        const auto index = static_cast<uint8_t>((i + 32768) % 5);
        const float actual = cache.Scale(index, power);
        const double expected = std::pow(2.0, static_cast<double>(power));
        worst_relative = std::fmax(worst_relative, std::fabs(actual / expected - 1.0));
        ASSERT_EQ(cache.Scale(index, power), actual);
    }
    EXPECT_LE(worst_relative, 1.2e-7);
    for (uint8_t i = 0; i < 5; ++i)
        EXPECT_EQ(cache.Scale(i, 0.f), 1.f);
}

TEST_F(ModMatrix, ExponentialCacheRetainsSpecialValueAndRecoverySemantics) {
    ModScaleCache cache;
    const float infinity = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(cache.Scale(0, -infinity), 0.f);
    EXPECT_EQ(cache.Scale(0, infinity), infinity);
    EXPECT_TRUE(std::isnan(cache.Scale(0, nan)));
    EXPECT_EQ(cache.Scale(0, 0.f), 1.f);
    EXPECT_EQ(cache.Scale(0, -0.f), 1.f);
    EXPECT_EQ(cache.Scale(0, 128.f), infinity);
    EXPECT_EQ(cache.Scale(0, -150.f), 0.f);
    EXPECT_EQ(cache.Scale(0, 1.f), 2.f);
}

TEST_F(ModMatrix, OctaveTablePreservesAccuracyMonotonicityAndIntegerBoundaries) {
    double worst_relative = 0;
    double worst_cents = 0;
    float previous = 0;
    for (int i = -2097152; i <= 2097152; ++i) {
        const float power = static_cast<float>(i) / 32768.f;
        const float actual = ModulationExp2(power);
        const double expected = std::exp2(static_cast<double>(power));
        ASSERT_GE(actual, previous);
        previous = actual;
        worst_relative = std::max(worst_relative, std::fabs(actual / expected - 1));
        worst_cents = std::max(worst_cents, std::fabs(1200 * std::log2(actual / expected)));
    }
    EXPECT_LE(worst_relative, 1.2e-7);
    RecordProperty("worst_relative_ppb", static_cast<int>(std::ceil(worst_relative * 1e9)));
    RecordProperty("worst_microcents", static_cast<int>(std::ceil(worst_cents * 1e6)));
    for (int i = -64; i <= 64; ++i) {
        const float power = static_cast<float>(i);
        const float at = ModulationExp2(power);
        EXPECT_EQ(at, std::exp2(power));
        EXPECT_LE(ModulationExp2(std::nextafter(power, -INFINITY)), at);
        EXPECT_GE(ModulationExp2(std::nextafter(power, INFINITY)), at);
    }
}

TEST_F(ModMatrix, OctaveTableHandlesNonGridInputsAndFallbackRange) {
    uint32_t random = 0x73fe217u;
    double worst_relative = 0;
    for (unsigned i = 0; i < 1000000; ++i) {
        random = random * 1664525u + 1013904223u;
        const float power = static_cast<float>(static_cast<int32_t>(random)) / 33554432.f;
        const double expected = std::exp2(static_cast<double>(power));
        worst_relative = std::max(worst_relative, std::fabs(ModulationExp2(power) / expected - 1));
    }
    EXPECT_LE(worst_relative, 1.2e-7);
    RecordProperty("worst_relative_ppb", static_cast<int>(std::ceil(worst_relative * 1e9)));
    for (float power: {-149.f, -126.25f, -65.5f, 65.5f, 126.25f})
        EXPECT_EQ(ModulationExp2(power), std::exp2(power));
}
