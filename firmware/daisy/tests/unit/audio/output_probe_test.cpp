#include "profiling/output_probe.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>

using WaveX::Profiling::OutputProbe;

TEST(OutputProbe, KnownSequenceHasFourFramesPerSymbol) {
    OutputProbe probe;
    probe.Init();
    std::array<float, 24> output;
    probe.Process(output.data(), output.size());
    constexpr int symbols[] = {-16210, 4576, 7183, -6800, -28722, -17045};
    for (size_t i = 0; i < output.size(); ++i)
        EXPECT_FLOAT_EQ(output[i], symbols[i / 4] * (.05f / 32768.f));
}

TEST(OutputProbe, CallbackPartitionsDoNotChangePhysicalSequence) {
    OutputProbe whole, sliced;
    whole.Init();
    sliced.Init();
    std::array<float, 480> expected, actual;
    whole.Process(expected.data(), expected.size());
    size_t offset = 0;
    for (size_t count: {1u, 47u, 0u, 48u, 17u, 31u, 336u}) {
        sliced.Process(actual.data() + offset, count);
        offset += count;
    }
    ASSERT_EQ(offset, actual.size());
    EXPECT_EQ(actual, expected);
}

TEST(OutputProbe, ExplicitInitRestoresSequenceFromZeroedOrUsedStorage) {
    OutputProbe probe;
    std::memset(&probe, 0, sizeof(probe));
    probe.Init();
    std::array<float, 48> first, restarted;
    probe.Process(first.data(), first.size());
    probe.Process(restarted.data(), restarted.size());
    EXPECT_NE(first, restarted);
    probe.Init();
    probe.Process(restarted.data(), restarted.size());
    EXPECT_EQ(first, restarted);
}

TEST(OutputProbe, LevelIsBoundedAndOnlyRequestedFramesAreWritten) {
    OutputProbe probe;
    probe.Init();
    std::array<float, 4098> output;
    output.fill(1.f);
    probe.Process(output.data() + 1, output.size() - 2);
    EXPECT_EQ(output.front(), 1.f);
    EXPECT_EQ(output.back(), 1.f);
    for (size_t i = 1; i + 1 < output.size(); ++i) {
        EXPECT_GE(output[i], -.05f);
        EXPECT_LT(output[i], .05f);
    }
}
