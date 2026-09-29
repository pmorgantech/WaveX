#include "audio/eii_resample.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>
using namespace WaveX::AudioEngine;
using namespace WaveX::Protocol;
namespace {
struct Render {
    SampleMetadata meta;
    EiiResample job;
    std::vector<float> scratch = std::vector<float>(EiiResample::kWorkspaceFloats);
    std::vector<int16_t> output;
    void Run(const std::vector<int16_t>& source,
             uint32_t rate,
             uint8_t channels = 2,
             unsigned chunk = 32) {
        meta.sample_rate = rate;
        meta.total_frames = source.size() / channels;
        meta.start_frame = 0;
        meta.end_frame = meta.loop_end = meta.total_frames;
        meta.channels = channels;
        meta.bits_per_sample = 16;
        output.resize(EiiResample::OutputFrames(meta.total_frames, rate) * channels);
        ASSERT_TRUE(job.Begin(source.data(), output.data(), meta, scratch.data()));
        for (unsigned i = 0; i < 100000 && job.Busy(); ++i)
            job.Pump(chunk);
        ASSERT_FALSE(job.Busy());
    }
};
TEST(EiiResample, RateDurationStereoLevelAndSilence) {
    for (uint32_t rate: {22050u, 44100u, 48000u, 96000u}) {
        std::vector<int16_t> source(rate / 10 * 2);
        for (size_t i = 0; i < source.size(); i += 2) {
            source[i] = 1000;
            source[i + 1] = -500;
        }
        Render render;
        render.Run(source, rate);
        ASSERT_EQ(render.job.Metadata().sample_rate, 27700u);
        EXPECT_EQ(render.job.Metadata().total_frames, 2770u);
        for (size_t i = 0; i < render.output.size(); i += 2) {
            EXPECT_EQ(render.output[i], 32124);
            EXPECT_EQ(render.output[i + 1], -16764);
        }
    }
    Render silent;
    silent.Run(std::vector<int16_t>(2048, 0), 48000);
    EXPECT_TRUE(
        std::all_of(silent.output.begin(), silent.output.end(), [](int16_t v) { return v == 0; }));
}
TEST(EiiResample, CaptureFilterRejectsAboveNyquistAndChunksHaveNoSeams) {
    constexpr uint32_t frames = 4800;
    std::vector<int16_t> source(frames * 2);
    for (uint32_t i = 0; i < frames; ++i) {
        source[2 * i] = std::lround(12000 * std::sin(2 * 3.141592653589793 * 1000 * i / 48000));
        source[2 * i + 1] =
            std::lround(12000 * std::sin(2 * 3.141592653589793 * 20000 * i / 48000));
    }
    Render a, b;
    a.Run(source, 48000, 2, 1);
    b.Run(source, 48000, 2, 31);
    EXPECT_EQ(a.output, b.output);
    double pass = 0, stop = 0;
    for (size_t i = 128; i < a.output.size() - 128; i += 2) {
        pass += double(a.output[i]) * a.output[i];
        stop += double(a.output[i + 1]) * a.output[i + 1];
    }
    EXPECT_LT(std::sqrt(stop / pass), .01);
    int crossings = 0;
    for (size_t i = 130; i < a.output.size() - 128; i += 2)
        if (a.output[i] >= 0 && a.output[i - 2] < 0)
            ++crossings;
    EXPECT_NEAR(crossings, 95, 2);  // duration/root pitch preserved, apart from discarded edges
}
TEST(EiiResample, RemapsMarkersAndRejectsCollapsedLoop) {
    SampleMetadata m;
    m.sample_rate = 48000;
    m.total_frames = 4800;
    m.channels = 1;
    m.bits_per_sample = 16;
    m.start_frame = 480;
    m.end_frame = 4320;
    m.loop_start = 960;
    m.loop_end = 3840;
    m.loop_enabled = 1;
    std::vector<int16_t> source(4800, 1), out(2770);
    std::vector<float> scratch(EiiResample::kWorkspaceFloats);
    EiiResample job;
    ASSERT_TRUE(job.Begin(source.data(), out.data(), m, scratch.data()));
    EXPECT_EQ(job.Metadata().start_frame, 277u);
    EXPECT_EQ(job.Metadata().end_frame, 2493u);
    EXPECT_EQ(job.Metadata().loop_start, 554u);
    EXPECT_EQ(job.Metadata().loop_end, 2216u);
    m.sample_rate = 192000;
    m.loop_start = 480;
    m.loop_end = 481;
    EXPECT_FALSE(job.Begin(source.data(), out.data(), m, scratch.data()));
}
TEST(EiiResample, NormalizesAfterFilterOvershootInsteadOfClippingBeforePeakScan) {
    std::vector<int16_t> source(2048 * 2);
    for (unsigned i = 0; i < 2048; ++i) {
        source[i * 2] = i < 1024 ? -32000 : 32000;
        source[i * 2 + 1] = 8000;
    }
    Render r;
    r.Run(source, 48000);
    int maximum = 0;
    for (auto sample: r.output)
        maximum = std::max(maximum, std::abs(int(sample)));
    EXPECT_EQ(maximum, 32124);
    // Filter ringing exceeds the input's full-scale step. The common gain must
    // therefore reduce the constant channel below what a clipped scan would yield.
    EXPECT_LT(r.output[801], 7900);
    EXPECT_GT(r.output[801], 6800);
}
}  // namespace
