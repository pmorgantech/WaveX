#include "audio/mirage_doc.hpp"

#include <gtest/gtest.h>

#include <limits>
#include <vector>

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
    EXPECT_EQ(clock.increment, 125u);  // 1 MHz scan units over 48 kHz, reduced
    EXPECT_EQ(clock.period, 204u);
    unsigned edges = 0;
    for (unsigned frame = 0; frame < 20400; ++frame) {
        const auto before = clock.First() ? 0 : clock.phase;
        float after[2] = {-1, -1};
        const auto count = clock.Steps(after);
        ASSERT_LE(count, 1u);
        EXPECT_EQ(count, before + 125 >= 204 ? 1u : 0u);
        edges += count;
        if (count) {
            EXPECT_GE(after[0], 0);
            EXPECT_LT(after[0], 1);
        }
    }
    EXPECT_EQ(edges, 12500u);
    EXPECT_EQ(clock.phase, 0u);
}
TEST(MirageDocReference, VariableClocksTakeUpToTwoEdgesPerHostFrameInOrder) {
    HoldClock clock;
    clock.Init(48000, 10000000, 139);  // 71.94 kHz: 1 or 2 edges per frame
    EXPECT_EQ(clock.increment, 625u);
    EXPECT_EQ(clock.host_units, 3u);
    unsigned edges = 0;
    double last = 0;
    for (unsigned frame = 0; frame < 4170; ++frame) {
        float after[2];
        const auto count = clock.Steps(after);
        ASSERT_GE(count, 1u);
        ASSERT_LE(count, 2u);
        for (uint32_t k = 0; k < count; ++k) {
            const double at = double(frame) + 1 - after[k];  // host time of the edge
            if (edges)
                EXPECT_NEAR(at - last, 139 * 3 / 625., 1e-5);
            last = at;
            ++edges;
        }
    }
    EXPECT_EQ(edges, 4170u * 625 / 417);
    // Faster than two edges per frame clamps to the least divisor.
    clock.SetDivisor(1);
    EXPECT_EQ(clock.period, 105u * 3);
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
TEST(MirageDocReference, StepTableRunsFromSilenceToTheFullStep) {
    std::vector<float> table(StepTableSize);
    BuildSteps(table.data());
    EXPECT_NEAR(table[0], -1.f, 1e-6f);  // edge at the frame's end: nothing yet
    EXPECT_NEAR(table[StepPhases * StepTaps + StepTaps - 1], 0.f, 1e-6f);
    EXPECT_NEAR(table[StepTaps / 2], -.5f, 1e-6f);  // centered: half the step
    // Row StepPhases continues row 0 one tap later: the grid is seamless.
    for (uint32_t j = 0; j + 1 < StepTaps; ++j)
        EXPECT_EQ(table[StepPhases * StepTaps + j], table[j + 1]);
    float previous = -1.f;
    for (uint32_t j = 0; j < StepTaps; ++j)
        for (uint32_t p = 0; p < StepPhases; ++p) {
            const float value = table[p * StepTaps + j];
            EXPECT_GT(value, -1.1f);
            EXPECT_LT(value, .1f);  // Gibbs ripple stays bounded
            if (j == StepTaps / 2 && p > 0)
                EXPECT_GT(value, previous);  // monotonic through the edge
            previous = value;
        }
}
TEST(MirageDocReference, HeldLevelsSettleExactlyAfterTheStepWindow) {
    std::vector<float> table(StepTableSize);
    BuildSteps(table.data());
    HoldClock clock;
    clock.Init(48000);
    clock.left = 12800;
    clock.right = -6400;
    clock.Edge(table.data(), .3f, 12800 / 32768.f, -6400 / 32768.f, true);
    float left = 0, right = 0;
    for (uint32_t n = 0; n < StepTaps; ++n)
        clock.Take(left, right, true);
    clock.Take(left, right, true);
    EXPECT_FLOAT_EQ(left, 12800 / 32768.f);
    EXPECT_FLOAT_EQ(right, -6400 / 32768.f);
    clock.Take(left, right, false);  // mono reads the left ring only
    EXPECT_FLOAT_EQ(right, left);
}
