#include <gtest/gtest.h>

#include "bench/raw_dsp_stats.hpp"
#include "bench/raw_dsp_workload.hpp"
#include <cmath>
#include <cstring>
#include <vector>

using namespace WaveX::RawDspBench;
using WaveX::AudioEngine::FilterTopology;

TEST(RawDspStats, CountsDeadlinesQuantilesAndCounterWrapDurations) {
    CycleStats stats;
    for (unsigned i = 0; i < 99; ++i)
        stats.Record(480000, 480000);
    stats.Record(480001, 480000);
    EXPECT_EQ(stats.calls, 100u);
    EXPECT_EQ(stats.overruns, 1u);
    EXPECT_EQ(stats.total, 48000001u);
    EXPECT_GE(stats.P99UpperBound(), 480000u);
    EXPECT_LE(stats.P99UpperBound(), 480001u);
    const uint32_t start = UINT32_MAX - 99;
    stats.Record(uint32_t{100} - start, 160000);
    EXPECT_EQ(stats.last, 200u);
    stats = {};
    stats.Record(UINT32_MAX, 480000);
    EXPECT_EQ(stats.P99UpperBound(), UINT32_MAX);
    EXPECT_EQ(stats.histogram.back(), 1u);
}

TEST(RawDspStats, ExactBinsAndHighOutlierDoNotDistortP99) {
    CycleStats stats;
    EXPECT_EQ(stats.P99UpperBound(), 0u);
    for (unsigned i = 0; i < 999; ++i)
        stats.Record(512, 1000);
    stats.Record(900000, 1000);
    EXPECT_EQ(stats.P99UpperBound(), 512u);
    EXPECT_EQ(stats.max, 900000u);
    EXPECT_EQ(stats.overruns, 1u);
}

namespace {
class RawDspWorkload : public testing::Test {
   protected:
    Tables tables;
    void SetUp() override { tables.Init(); }
};
}  // namespace

TEST_F(RawDspWorkload, EveryCaseKeepsEightIdentitiesAndFiniteNonSilentOutput) {
    for (auto topology: {FilterTopology::WaveXSvf, FilterTopology::Ladder}) {
        for (auto scenario: {Scenario::A, Scenario::B, Scenario::C, Scenario::D, Scenario::E}) {
            Workload work;
            // Exercise the actual NOLOAD initialization contract.
            std::memset(static_cast<void*>(&work), 0, sizeof(work));
            ASSERT_TRUE(work.Init(tables, scenario, topology));
            std::array<uint64_t, 8> groups;
            for (uint8_t v = 0; v < 8; ++v) {
                const auto& voice = work.Voices().GetVoiceInstance(v);
                EXPECT_EQ(voice.note, kNotes[v]);
                EXPECT_EQ(voice.bench_source.sample != nullptr, scenario != Scenario::A);
                groups[v] = voice.group_id;
            }
            double energy = 0;
            float previous_cutoff = 0;
            unsigned cutoff_changes = 0, env_changes = 0;
            float previous_env = 0;
            for (unsigned block = 0; block < 1200; ++block) {
                float left[48], right[48];
                work.Process(left, right, 48);
                for (unsigned f = 0; f < 48; ++f) {
                    ASSERT_TRUE(std::isfinite(left[f]) && std::isfinite(right[f]));
                    energy += left[f] * left[f] + right[f] * right[f];
                }
                const auto& voice = work.Voices().GetVoiceInstance(0);
                if (block > 500) {
                    cutoff_changes += previous_cutoff != voice.mod_cutoff_mul;
                    env_changes += previous_env != voice.env3.Level();
                }
                previous_cutoff = voice.mod_cutoff_mul;
                previous_env = voice.env3.Level();
                // Never allow high cutoff to take the filter's cheap bypass.
                EXPECT_LT(voice.base_cutoff_hz * voice.mod_cutoff_mul, 24000.f);
            }
            EXPECT_GT(energy, 1.0);
            EXPECT_EQ(work.Voices().ActiveVoiceCount(), 8);
            EXPECT_EQ(work.Voices().HeldVoiceCount(), 8);
            if (scenario >= Scenario::C) {
                EXPECT_GT(cutoff_changes, 600u);
                EXPECT_GT(env_changes, 300u);
            }
            for (uint8_t v = 0; v < 8; ++v)
                EXPECT_EQ(work.Voices().GetVoiceInstance(v).group_id, groups[v]);
        }
    }
}

TEST_F(RawDspWorkload, BlockSizesPreserveTheSameControlClockAndSamples) {
    constexpr size_t count = 48000;
    std::vector<float> baseline(count), scratch(count), result(count);
    for (auto scenario: {Scenario::C, Scenario::D, Scenario::E}) {
        Workload reference;
        ASSERT_TRUE(reference.Init(tables, scenario, FilterTopology::Ladder));
        for (size_t i = 0; i < count; i += 48)
            reference.Process(baseline.data() + i, scratch.data() + i, 48);
        for (size_t block: {16u, 32u, 48u}) {
            Workload candidate;
            ASSERT_TRUE(candidate.Init(tables, scenario, FilterTopology::Ladder));
            for (size_t i = 0; i < count; i += block)
                candidate.Process(result.data() + i, scratch.data() + i, block);
            EXPECT_EQ(result, baseline);
            EXPECT_EQ(candidate.Frames(), count);
        }
    }
}

TEST_F(RawDspWorkload, SecondOscillatorAndFiltersChangeTheRenderedSignal) {
    std::array<std::vector<float>, 5> rendered;
    for (uint8_t index = 0; index < 5; ++index) {
        Workload work;
        ASSERT_TRUE(work.Init(tables, static_cast<Scenario>(index + 1), FilterTopology::WaveXSvf));
        rendered[index].resize(4800);
        float right[48];
        for (size_t offset = 0; offset < 4800; offset += 48)
            work.Process(rendered[index].data() + offset, right, 48);
        if (index)
            EXPECT_NE(rendered[index], rendered[index - 1]);
    }
}
