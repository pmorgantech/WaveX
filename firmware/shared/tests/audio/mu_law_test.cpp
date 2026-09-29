#include "audio/mu_law.hpp"

#include <gtest/gtest.h>

#include <array>
#include <set>

using namespace WaveX::Audio;

TEST(MuLaw, KnownCodeLevelsAndClippedPcmExtremes) {
    EXPECT_EQ(MuLaw::Decode(0xff), 0);
    EXPECT_EQ(MuLaw::Decode(0x7f), 0);
    EXPECT_EQ(MuLaw::Decode(0xfe), 8);
    EXPECT_EQ(MuLaw::Decode(0x7e), -8);
    EXPECT_EQ(MuLaw::Decode(0xef), 132);
    EXPECT_EQ(MuLaw::Decode(0xdf), 396);
    EXPECT_EQ(MuLaw::Decode(0x80), 32124);
    EXPECT_EQ(MuLaw::Decode(0x00), -32124);
    EXPECT_EQ(MuLaw::Encode(0), 0xff);
    EXPECT_EQ(MuLaw::Encode(32767), 0x80);
    EXPECT_EQ(MuLaw::Encode(-32768), 0x00);
    EXPECT_EQ(MuLaw::Encode(1000), 0xce);
    EXPECT_EQ(MuLaw::Encode(-1000), 0x4e);
}

TEST(MuLaw, AllCodesRetainLevelsAfterReencodingIncludingBothZeros) {
    std::set<int16_t> levels;
    for (unsigned code = 0; code < 256; ++code) {
        const auto pcm = MuLaw::Decode(static_cast<uint8_t>(code));
        levels.insert(pcm);
        EXPECT_EQ(MuLaw::Decode(MuLaw::Encode(pcm)), pcm);
    }
    EXPECT_EQ(levels.size(), 255u);
}

TEST(MuLaw, EntirePcm16DomainIsMonotoneSymmetricAndPreservesSilence) {
    int16_t previous = -32768;
    for (int32_t sample = -32768; sample <= 32767; ++sample) {
        const auto value = MuLaw::Decode(MuLaw::Encode(static_cast<int16_t>(sample)));
        ASSERT_GE(value, previous) << sample;
        if (sample != -32768) {
            ASSERT_EQ(value, -MuLaw::Decode(MuLaw::Encode(static_cast<int16_t>(-sample))));
        }
        previous = value;
    }
    EXPECT_EQ(MuLaw::Decode(MuLaw::Encode(0)), 0);
    // Quiet material retains resolution which a linear 8-bit truncation loses.
    EXPECT_NE(MuLaw::Decode(MuLaw::Encode(16)), 0);
}

TEST(MuLaw, ChunkingAndStereoInterleaveDoNotChangePreparedSamples) {
    std::array<int16_t, 13> whole{
        0, 16, -16, 1000, -1000, 32767, -32768, 200, -200, 15, -15, 12345, -12345};
    auto chunks = whole;
    MuLaw::Prepare(whole.data(), whole.size());
    MuLaw::Prepare(chunks.data(), 3);
    MuLaw::Prepare(chunks.data() + 3, 0);
    MuLaw::Prepare(chunks.data() + 3, 7);
    MuLaw::Prepare(chunks.data() + 10, 3);
    EXPECT_EQ(chunks, whole);
}
