#include "audio/cpu_load_stats.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <type_traits>

using WaveX::AudioEngine::CpuLoadStats;

TEST(CpuLoadStats, FirstSampleInitializesStatisticsAndOverloadIsNotClamped) {
    CpuLoadStats stats;
    stats.Init(48000, 48, 480000000);
    EXPECT_TRUE(std::isnan(stats.GetAvgCpuLoad()));
    EXPECT_TRUE(std::isnan(stats.GetMinCpuLoad()));
    EXPECT_TRUE(std::isnan(stats.GetMaxCpuLoad()));
    stats.RecordCycles(600000);
    EXPECT_FLOAT_EQ(stats.GetAvgCpuLoad(), 1.25f);
    EXPECT_FLOAT_EQ(stats.GetMinCpuLoad(), 1.25f);
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), 1.25f);
    stats.RecordCycles(0);
    EXPECT_FLOAT_EQ(stats.GetMinCpuLoad(), 0);
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), 1.25f);
}

TEST(CpuLoadStats, DefaultOneHertzSmoothingMatchesStepResponseAndKeepsExtrema) {
    CpuLoadStats stats;
    stats.Init(48000, 48, 480000000);
    stats.RecordCycles(120000);
    for (unsigned i = 0; i < 32; ++i)
        stats.RecordCycles(360000);
    const double normalized = 2.0 * 3.141592653 / 1000.0;
    const double decay = 1.0 / (1.0 + normalized);
    EXPECT_NEAR(stats.GetAvgCpuLoad(), .75 - .5 * std::pow(decay, 32), 2e-6);
    EXPECT_FLOAT_EQ(stats.GetMinCpuLoad(), .25f);
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), .75f);
}

TEST(CpuLoadStats, ResetDiscardsHistoryAndReinitUsesNewTimebase) {
    CpuLoadStats stats;
    stats.Init(48000, 48, 480000000);
    stats.RecordCycles(600000);
    stats.Reset();
    EXPECT_TRUE(std::isnan(stats.GetAvgCpuLoad()));
    EXPECT_TRUE(std::isnan(stats.GetMinCpuLoad()));
    EXPECT_TRUE(std::isnan(stats.GetMaxCpuLoad()));
    stats.RecordCycles(120000);
    EXPECT_FLOAT_EQ(stats.GetAvgCpuLoad(), .25f);
    EXPECT_FLOAT_EQ(stats.GetMinCpuLoad(), .25f);
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), .25f);
    stats.Init(24000, 48, 240000000);
    stats.RecordCycles(240000);
    EXPECT_FLOAT_EQ(stats.GetAvgCpuLoad(), .5f);
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), .5f);
    stats.Init(48000, 96, 480000000);
    stats.RecordCycles(240000);
    EXPECT_FLOAT_EQ(stats.GetAvgCpuLoad(), .25f);
}

TEST(CpuLoadStats, ExplicitInitializationOverwritesAllNoLoadState) {
    CpuLoadStats stats;
    static_assert(std::is_trivially_copyable<CpuLoadStats>::value, "byte poisoning is intentional");
    std::memset(static_cast<void*>(&stats), 0xa5, sizeof(stats));
    stats.Init(48000, 48, 480000000);
    stats.RecordCycles(240000);
    EXPECT_FLOAT_EQ(stats.GetAvgCpuLoad(), .5f);
    EXPECT_FLOAT_EQ(stats.GetMinCpuLoad(), .5f);
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), .5f);
    stats.RecordCycles(240000);
    EXPECT_NEAR(stats.GetAvgCpuLoad(), .5f, 1e-7);
}

TEST(CpuLoadStats, ExtremaAgeOutAfterTwoWindows) {
    CpuLoadStats stats;
    stats.Init(48000, 48, 480000000, 1.0f, 0.01f);  // 10-block windows
    stats.RecordCycles(600000);                     // 1.25 spike
    for (unsigned i = 0; i < 9; ++i)
        stats.RecordCycles(240000);  // .5
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), 1.25f);
    for (unsigned i = 0; i < 10; ++i)
        stats.RecordCycles(240000);
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), 1.25f) << "the previous window still holds it";
    stats.RecordCycles(120000);  // .25 starts a third window
    EXPECT_FLOAT_EQ(stats.GetMaxCpuLoad(), .5f);
    EXPECT_FLOAT_EQ(stats.GetMinCpuLoad(), .25f);
}
