#include "audio/preset.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>

using namespace WaveX;

TEST(Preset, DefaultsAreAnEmptyMelodicUnityPresetWithFullRangeRefs) {
    const Preset p;
    EXPECT_EQ(p.count, 0);
    EXPECT_EQ(p.type, PresetType::Melodic);
    EXPECT_FLOAT_EQ(p.master_volume, 1.0f);
    EXPECT_EQ(p.transpose, 0);
    EXPECT_FLOAT_EQ(p.effect_send, 0.0f);
    EXPECT_TRUE(PresetCheck::Valid(p));
    const VoiceRef r;
    EXPECT_EQ(r.voice, kNoVoice);  // an unset row names no Voice
    EXPECT_EQ(r.key_lo, 0);
    EXPECT_EQ(r.key_hi, 127);
    EXPECT_EQ(r.vel_lo, 1);
    EXPECT_EQ(r.vel_hi, 127);
    EXPECT_FLOAT_EQ(r.volume, 1.0f);
    EXPECT_FLOAT_EQ(r.pan, 0.0f);
    EXPECT_FALSE(PresetCheck::Ref(r));    // ... so it is not a valid ref until it does
    EXPECT_EQ(kPresetPoolCapacity, 128);  // Program Change 0-127 reaches slots 1-128
    EXPECT_EQ(kMaxPresetRefs, 8);
    EXPECT_EQ(kMaxPresetKeys, 128);
}

TEST(Preset, RefBoundsAreEnforcedOnEveryField) {
    VoiceRef r;
    r.voice = 5;
    EXPECT_TRUE(PresetCheck::Ref(r));
    auto bad = r;
    bad.voice = kVoicePoolCapacity;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad = r;
    bad.key_lo = 100;
    bad.key_hi = 99;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad = r;
    bad.key_hi = 128;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad = r;
    bad.vel_lo = 0;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad = r;
    bad.vel_lo = 90;
    bad.vel_hi = 80;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad = r;
    bad.volume = -0.1f;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad.volume = kMaxRefVolume + 0.1f;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad.volume = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad = r;
    bad.pan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad.pan = 1.01f;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad = r;
    bad.coarse_tune = kMaxRefCoarse + 1;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad = r;
    bad.fine_tune = kMaxRefFine + 1;
    EXPECT_FALSE(PresetCheck::Ref(bad));
    bad.fine_tune = -kMaxRefFine;
    EXPECT_TRUE(PresetCheck::Ref(bad));
}

TEST(Preset, StackHoldsEightRefsAndRemovalClosesTheGapInOrder) {
    Preset p;
    for (uint8_t i = 0; i < kMaxPresetRefs; ++i) {
        VoiceRef r;
        r.voice = static_cast<uint8_t>(10 + i);
        ASSERT_TRUE(PresetAddRef(p, r));
    }
    VoiceRef ninth;
    ninth.voice = 99;
    EXPECT_FALSE(PresetAddRef(p, ninth));  // never silently dropped, never a ninth
    EXPECT_EQ(p.count, kMaxPresetRefs);
    EXPECT_TRUE(PresetCheck::Valid(p));
    ASSERT_TRUE(PresetRemoveRef(p, 2));
    EXPECT_EQ(p.count, 7);
    EXPECT_EQ(p.refs[1].voice, 11);
    EXPECT_EQ(p.refs[2].voice, 13);  // later refs keep their order
    EXPECT_EQ(p.refs[7].voice, kNoVoice);
    EXPECT_FALSE(PresetRemoveRef(p, 7));
    VoiceRef invalid;  // names no Voice
    EXPECT_FALSE(PresetAddRef(p, invalid));
}

TEST(Preset, GlobalsFlagsAndNamesAreValidated) {
    Preset p;
    p.master_volume = kMaxRefVolume;
    p.transpose = -kMaxRefCoarse;
    p.effect_send = 1.0f;
    EXPECT_TRUE(PresetCheck::Valid(p));
    auto bad = p;
    bad.master_volume = 4.5f;
    EXPECT_FALSE(PresetCheck::Valid(bad));
    bad = p;
    bad.effect_send = 1.2f;
    EXPECT_FALSE(PresetCheck::Valid(bad));
    bad = p;
    bad.transpose = 49;
    EXPECT_FALSE(PresetCheck::Valid(bad));
    bad = p;
    bad.type = static_cast<PresetType>(2);
    EXPECT_FALSE(PresetCheck::Valid(bad));
    bad = p;
    bad.flags = kPresetFlagBridge;
    EXPECT_TRUE(PresetCheck::Valid(bad));
    bad.flags = 4;
    EXPECT_FALSE(PresetCheck::Valid(bad));
    bad = p;
    bad.count = kMaxPresetRefs + 1;
    EXPECT_FALSE(PresetCheck::Valid(bad));
    bad = p;
    for (auto& c: bad.name)
        c = 'x';  // no terminator
    EXPECT_FALSE(PresetCheck::Valid(bad));
}
