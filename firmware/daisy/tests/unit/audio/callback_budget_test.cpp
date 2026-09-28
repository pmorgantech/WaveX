#include "profiling/callback_budget.hpp"

#include <gtest/gtest.h>

#include "audio/snapshot_mailbox.hpp"

using WaveX::Profiling::CallbackBudgetReport;
using WaveX::Profiling::CallbackBudgetWindow;

TEST(CallbackBudget, DisabledUntilValidInitialization) {
    CallbackBudgetWindow meter;
    EXPECT_FALSE(meter.Record(UINT32_MAX));
    for (const auto invalid: {0u, UINT32_MAX}) {
        EXPECT_FALSE(meter.Init(invalid, 1, invalid, 3));
        EXPECT_FALSE(meter.Record(UINT32_MAX));
        EXPECT_EQ(meter.Report().calls, 0u);
    }
    EXPECT_FALSE(meter.Init(480000000, 0, 48));
    EXPECT_FALSE(meter.Init(480000000, 48000, 0));
    EXPECT_FALSE(meter.Init(480000000, 48000, 48, 0));
    EXPECT_FALSE(meter.Init(1, 48000, 1));
}

TEST(CallbackBudget, BoundaryCountsAreCumulativeAndOverBudgetIsStrict) {
    CallbackBudgetWindow meter;
    ASSERT_TRUE(meter.Init(1000, 10, 1, 8));
    uint64_t sum = 0;
    unsigned count = 0;
    for (uint32_t cycles: {69u, 70u, 79u, 80u, 89u, 90u, 100u, 101u}) {
        sum += cycles;
        EXPECT_EQ(meter.Record(cycles), ++count == 8);
    }
    const auto& r = meter.Report();
    EXPECT_EQ(r.window, 1u);
    EXPECT_EQ(r.calls, 8u);
    EXPECT_EQ(r.budget, 100u);
    EXPECT_EQ(r.total_cycles, sum);
    EXPECT_EQ(r.min, 69u);
    EXPECT_EQ(r.max, 101u);
    EXPECT_EQ(r.ge70, 7u);
    EXPECT_EQ(r.ge80, 5u);
    EXPECT_EQ(r.ge90, 3u);
    EXPECT_EQ(r.over, 1u);
    EXPECT_EQ(r.longest, 1u);
}

TEST(CallbackBudget, FractionalPercentageThresholdsRoundUp) {
    CallbackBudgetWindow meter;
    ASSERT_TRUE(meter.Init(1011, 10, 1, 8));
    for (uint32_t cycles: {70u, 71u, 80u, 81u, 90u, 91u, 101u, 102u})
        meter.Record(cycles);
    const auto& r = meter.Report();
    EXPECT_EQ(r.budget, 101u);
    EXPECT_EQ(r.ge70, 7u);
    EXPECT_EQ(r.ge80, 5u);
    EXPECT_EQ(r.ge90, 3u);
    EXPECT_EQ(r.over, 1u);
}

TEST(CallbackBudget, ConsecutiveRunsCrossWindowsButBreakAtBudget) {
    CallbackBudgetWindow meter;
    ASSERT_TRUE(meter.Init(1000, 10, 1, 3));
    for (unsigned i = 0; i < 3; ++i)
        meter.Record(101);
    EXPECT_EQ(meter.Report().longest, 3u);
    EXPECT_FALSE(meter.Record(101));
    EXPECT_FALSE(meter.Record(100));
    EXPECT_TRUE(meter.Record(101));
    EXPECT_EQ(meter.Report().window, 2u);
    EXPECT_EQ(meter.Report().over, 2u);
    EXPECT_EQ(meter.Report().longest, 4u);
    for (unsigned i = 0; i < 3; ++i)
        meter.Record(101);
    EXPECT_EQ(meter.Report().longest, 4u);
    for (unsigned i = 0; i < 3; ++i)
        meter.Record(0);
    EXPECT_EQ(meter.Report().longest, 0u);
}

TEST(CallbackBudget, NewWindowResetsStatsWithoutErasingCompletedValue) {
    CallbackBudgetWindow meter;
    ASSERT_TRUE(meter.Init(1000, 10, 1, 2));
    meter.Record(1);
    ASSERT_TRUE(meter.Record(2));
    const auto first = meter.Report();
    EXPECT_EQ(first.min, 1u);
    meter.Record(90);
    ASSERT_TRUE(meter.Record(110));
    const auto& second = meter.Report();
    EXPECT_EQ(second.window, 2u);
    EXPECT_EQ(second.calls, 2u);
    EXPECT_EQ(second.total_cycles, 200u);
    EXPECT_EQ(second.min, 90u);
    EXPECT_EQ(second.max, 110u);
    EXPECT_EQ(second.ge70, 2u);
    EXPECT_EQ(second.over, 1u);
    EXPECT_EQ(first.total_cycles, 3u);
}

TEST(CallbackBudget, ReinitializeResetsTimebaseWindowAndConsecutiveRun) {
    CallbackBudgetWindow meter;
    ASSERT_TRUE(meter.Init(480000000, 48000, 48, 1));
    ASSERT_TRUE(meter.Record(480001));
    EXPECT_EQ(meter.Report().over, 1u);
    ASSERT_TRUE(meter.Init(480000000, 44100, 48, 1));
    ASSERT_TRUE(meter.Record(522449));
    EXPECT_EQ(meter.Report().window, 1u);
    EXPECT_EQ(meter.Report().budget, 522448u);
    EXPECT_EQ(meter.Report().longest, 1u);
}

TEST(CallbackBudget, WindowSumDoesNotOverflowThirtyTwoBits) {
    CallbackBudgetWindow meter;
    ASSERT_TRUE(meter.Init(480000000, 48000, 48, 3));
    for (unsigned i = 0; i < 3; ++i)
        meter.Record(UINT32_MAX);
    EXPECT_EQ(meter.Report().total_cycles, uint64_t(UINT32_MAX) * 3);
    EXPECT_EQ(meter.Report().over, 3u);
    EXPECT_EQ(meter.Report().longest, 3u);
}

TEST(CallbackBudget, LatestMailboxReportExposesSkippedWindowsAndOwnsItsValue) {
    CallbackBudgetWindow meter;
    WaveX::AudioEngine::SnapshotMailbox<CallbackBudgetReport> mailbox;
    mailbox.Init(CallbackBudgetReport{});
    ASSERT_TRUE(meter.Init(1000, 10, 1, 2));
    CallbackBudgetReport report;
    EXPECT_FALSE(mailbox.ConsumeLatest(report));
    for (unsigned i = 0; i < 6; ++i)
        if (meter.Record(101))
            mailbox.Publish(meter.Report());
    ASSERT_TRUE(mailbox.ConsumeLatest(report));
    EXPECT_EQ(report.window, 3u);
    EXPECT_EQ(report.calls, 2u);
    EXPECT_EQ(report.over, 2u);
    EXPECT_EQ(report.longest, 6u);
    meter.Record(0);
    EXPECT_EQ(report.over, 2u);
    EXPECT_FALSE(mailbox.ConsumeLatest(report));
}
