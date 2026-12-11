#include "audio/mirage_doc.hpp"

#include <gtest/gtest.h>

#include <limits>

using namespace WaveX::Audio::MirageDoc;
TEST(MirageDocReference, SelectedClockAndNativeAccumulatorAddressing) {
    EXPECT_DOUBLE_EQ(ScanHz, 8000000.0 / 272.0);
    Accumulator a;
    a.Advance(512);
    EXPECT_EQ(a.Address(0, 0), 1u);
    EXPECT_EQ(a.Address(0, 1), 0u);
    EXPECT_EQ(a.Address(1, 0), 2u);
    a.value = 0xFFFFFE;
    a.Advance(5);
    EXPECT_EQ(a.value, 3u);
    a.value = 256u * 512;
    EXPECT_EQ(a.Address(0, 0), 0u);
    EXPECT_EQ(a.Address(1, 1), 256u);
    EXPECT_EQ(a.Address(8, 0), 0u);
}
TEST(MirageDocReference, FrequencyWordRoundingAndSaturation) {
    EXPECT_EQ(FrequencyWord(1), 512);
    EXPECT_EQ(FrequencyWord(30000.f / float(ScanHz)), 522);
    // The Mirage capture recipe's rate plays its root at exactly one frame per scan.
    EXPECT_EQ(FrequencyWord(29412.f / float(ScanHz)), 512);
    EXPECT_EQ(FrequencyWord(2 * 30000.f / float(ScanHz)), 1044);
    EXPECT_EQ(FrequencyWord(.49f / 512), 0);
    EXPECT_EQ(FrequencyWord(.51f / 512), 1);
    EXPECT_EQ(FrequencyWord(-1), 0);
    EXPECT_EQ(FrequencyWord(std::numeric_limits<float>::quiet_NaN()), 0);
    EXPECT_EQ(FrequencyWord(std::numeric_limits<float>::infinity()), 65535);
}
TEST(MirageDocReference, RationalClockIncludesEdgesExactlyOnHostBoundaries) {
    HoldClock clock;
    clock.Init(48000);
    unsigned edges = 0;
    for (unsigned frame = 0; frame < 20400; ++frame) {
        const auto before = clock.First() ? 0 : clock.phase;
        const auto after = clock.Step();
        if (before + 1000000 >= clock.period)
            ++edges;
        EXPECT_GE(after, 0);
        EXPECT_LT(after, 1);
    }
    EXPECT_EQ(edges, 12500u);
    EXPECT_EQ(clock.phase, 0u);
}
TEST(MirageDocReference, SignedEightBitLevelsPreserveSilenceAndSaturate) {
    EXPECT_EQ(Quantize(0), 0);
    EXPECT_EQ(Quantize(127), 0);
    EXPECT_EQ(Quantize(128), 256);
    EXPECT_EQ(Quantize(-128), -256);
    EXPECT_EQ(Quantize(32767), 32512);
    EXPECT_EQ(Quantize(-32512), -32512);
    EXPECT_EQ(Quantize(-32768), -32512);  // code 0 is the chip's end marker
    for (int value = -32768; value <= 32767; ++value)
        EXPECT_EQ(Quantize(static_cast<int16_t>(value)) % 256, 0);
}
