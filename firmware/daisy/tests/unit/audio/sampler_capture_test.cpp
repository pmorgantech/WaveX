#include "audio/sampler_capture.hpp"

#include <gtest/gtest.h>

#include "audio/sampler_input_filter.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
using namespace WaveX::AudioEngine;
using namespace WaveX::Protocol;
namespace {
struct Render {
    SampleMetadata meta;
    SampleCapture job;
    std::vector<float> scratch = std::vector<float>(SampleCapture::kWorkspaceFloats);
    std::vector<int16_t> output;
    void Run(const std::vector<int16_t>& source,
             uint32_t rate,
             uint8_t channels = 2,
             unsigned chunk = 32,
             uint8_t op = SAMPLE_PROCESS_EII) {
        meta.sample_rate = rate;
        meta.total_frames = source.size() / channels;
        meta.start_frame = 0;
        meta.end_frame = meta.loop_end = meta.total_frames;
        meta.channels = channels;
        meta.bits_per_sample = 16;
        output.resize(SampleCapture::OutputFrames(meta.total_frames, rate, op) * channels);
        ASSERT_TRUE(job.Begin(source.data(), output.data(), meta, scratch.data(), op));
        for (unsigned i = 0; i < 100000 && job.Busy(); ++i)
            job.Pump(chunk);
        ASSERT_FALSE(job.Busy());
    }
};
TEST(SampleCapture, RateDurationStereoLevelAndSilence) {
    for (uint32_t rate: {22050u, 44100u, 48000u, 96000u}) {
        std::vector<int16_t> source(rate / 10 * 2);
        for (size_t i = 0; i < source.size(); i += 2) {
            source[i] = 1000;
            source[i + 1] = -500;
        }
        Render render;
        render.Run(source, rate);
        ASSERT_EQ(render.job.Metadata().sample_rate, 27778u);
        EXPECT_EQ(render.job.Metadata().total_frames, 2778u);
        // DPCM settles on the normalized level within its integrator's step.
        for (size_t i = 0; i < render.output.size(); i += 2) {
            EXPECT_NEAR(render.output[i], 32767, 32);
            EXPECT_NEAR(render.output[i + 1], -16384, 164);  // 1%: mu-law step at DC
        }
    }
    Render silent;
    silent.Run(std::vector<int16_t>(2048, 0), 48000);
    EXPECT_TRUE(
        std::all_of(silent.output.begin(), silent.output.end(), [](int16_t v) { return v == 0; }));
}
TEST(SampleCapture, CaptureFilterRejectsAboveNyquistAndChunksHaveNoSeams) {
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
TEST(SampleCapture, RemapsMarkersAndRejectsCollapsedLoop) {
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
    std::vector<int16_t> source(4800, 1), out(2778);
    std::vector<float> scratch(SampleCapture::kWorkspaceFloats);
    SampleCapture job;
    ASSERT_TRUE(job.Begin(source.data(), out.data(), m, scratch.data()));
    EXPECT_EQ(job.Metadata().start_frame, 278u);
    EXPECT_EQ(job.Metadata().end_frame, 2500u);
    EXPECT_EQ(job.Metadata().loop_start, 556u);
    EXPECT_EQ(job.Metadata().loop_end, 2222u);
    m.sample_rate = 192000;
    m.loop_start = 482;  // both map to frame 70
    m.loop_end = 483;
    EXPECT_FALSE(job.Begin(source.data(), out.data(), m, scratch.data()));
}
TEST(SampleCapture, NormalizesAfterFilterOvershootInsteadOfClippingBeforePeakScan) {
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
    EXPECT_GE(maximum, 32700);
    // Filter ringing exceeds the input's full-scale step. The common gain must
    // therefore reduce the constant channel below what a clipped scan would yield
    // (8192); the elliptic S3528 rings about 20% of the step.
    EXPECT_LT(r.output[801], 7900);
    EXPECT_GT(r.output[801], 5000);
}
TEST(SamplerCapture, LinearProfilesPreserveLevelStereoAndSilenceAtTheirOwnRate) {
    for (auto op: {SAMPLE_PROCESS_DSS1, SAMPLE_PROCESS_MIRAGE}) {
        const auto recipe = WaveX::Audio::CaptureRecipe(op);
        for (uint32_t rate: {22050u, 44100u, 48000u, 96000u}) {
            std::vector<int16_t> source(rate / 10 * 2);
            for (size_t i = 0; i < source.size(); i += 2) {
                source[i] = 1024;
                source[i + 1] = -512;
            }
            Render a, b;
            a.Run(source, rate, 2, 1, op);
            b.Run(source, rate, 2, 31, op);
            EXPECT_EQ(a.output, b.output);
            EXPECT_EQ(a.job.Metadata().sample_rate, recipe.rate);
            EXPECT_EQ(a.job.Metadata().total_frames, (recipe.rate + 5) / 10);
            for (size_t i = 0; i < a.output.size(); i += 2) {
                EXPECT_EQ(a.output[i], 1024);
                EXPECT_EQ(a.output[i + 1], -512);
            }
        }
        Render silent;
        silent.Run(std::vector<int16_t>(2048, 0), 48000, 1, 32, op);
        EXPECT_TRUE(std::all_of(
            silent.output.begin(), silent.output.end(), [](int16_t value) { return value == 0; }));
    }
}
TEST(SamplerCapture, LinearQuantizerIsMonotoneBoundedAndHasUniformLevels) {
    for (uint8_t bits: {uint8_t{8}, uint8_t{12}}) {
        const int step = 1 << (16 - bits);
        int previous = -32768;
        for (int value = -32768; value <= 32767; ++value) {
            const int result = WaveX::Audio::QuantizeLinear(static_cast<int16_t>(value), bits);
            ASSERT_GE(result, previous);
            ASSERT_EQ(result % step, 0);
            ASSERT_LE(std::abs(result - value), step - 1);
            previous = result;
        }
        EXPECT_EQ(WaveX::Audio::QuantizeLinear(0, bits), 0);
        EXPECT_EQ(WaveX::Audio::QuantizeLinear(-32768, bits), -32768);
        EXPECT_EQ(WaveX::Audio::QuantizeLinear(32767, bits), 32768 - step);
        EXPECT_EQ(WaveX::Audio::QuantizeLinear(-32768, bits, true), step - 32768);
        EXPECT_EQ(WaveX::Audio::QuantizeLinear(32767, bits, true), 32768 - step);
        EXPECT_EQ(WaveX::Audio::QuantizeLinear(-1000, bits, true),
                  WaveX::Audio::QuantizeLinear(-1000, bits));
    }
}
TEST(SamplerCapture, DssResolutionRecipesDropLowBitsOfTheTwelveBitWord) {
    EXPECT_EQ(WaveX::Audio::TruncateLinear(1008, 6), 0);
    EXPECT_EQ(WaveX::Audio::TruncateLinear(-496, 6), -1024);
    EXPECT_EQ(WaveX::Audio::TruncateLinear(-32768, 6), -32768);
    EXPECT_EQ(WaveX::Audio::TruncateLinear(32767, 10), 32704);
    const uint8_t bits[] = {10, 8, 7, 6};
    const uint8_t ops[] = {SAMPLE_PROCESS_DSS1_10,
                           SAMPLE_PROCESS_DSS1_8,
                           SAMPLE_PROCESS_DSS1_7,
                           SAMPLE_PROCESS_DSS1_6};
    for (int k = 0; k < 4; ++k) {
        const auto recipe = WaveX::Audio::CaptureRecipe(ops[k]);
        EXPECT_EQ(recipe.rate, 32000u);
        EXPECT_EQ(recipe.dac_bits, bits[k]);
        std::vector<int16_t> source(4800);
        for (size_t i = 0; i < source.size(); ++i)
            source[i] = std::lround(20000 * std::sin(2 * 3.141592653589793 * 440 * i / 48000));
        Render r;
        r.Run(source, 48000, 1, 32, ops[k]);
        const int step = 1 << (16 - bits[k]);
        for (auto v: r.output)
            ASSERT_EQ(((int(v) % step) + step) % step, 0);
    }
}
TEST(SamplerCapture, MirageRecipeUsesTheDocScanRateAndTheChipsLevelRange) {
    const auto recipe = WaveX::Audio::CaptureRecipe(SAMPLE_PROCESS_MIRAGE);
    EXPECT_EQ(recipe.rate, 29412u);
    EXPECT_TRUE(recipe.symmetric);
    EXPECT_FALSE(WaveX::Audio::CaptureRecipe(SAMPLE_PROCESS_EMAX).symmetric);
    std::vector<int16_t> source(4800, -32768);
    Render r;
    r.Run(source, 48000, 1, 32, SAMPLE_PROCESS_MIRAGE);
    ASSERT_GT(r.output.size(), 1000u);
    EXPECT_EQ(r.output[r.output.size() / 2], -32512);
}
TEST(SamplerCapture, EveryLinearProfileFiltersBeforeQuantizingAndMapsLoopMarkers) {
    SampleMetadata m;
    m.sample_rate = 48000;
    m.total_frames = 4800;
    m.start_frame = 480;
    m.end_frame = 4320;
    m.loop_start = 960;
    m.loop_end = 3840;
    m.loop_enabled = 1;
    m.channels = 2;
    m.bits_per_sample = 16;
    m.gain_db_x10 = -60;
    std::vector<int16_t> source(9600);
    for (unsigned i = 0; i < 4800; ++i) {
        source[2 * i] = std::lround(12000 * std::sin(2 * 3.141592653589793 * 1000 * i / 48000));
        source[2 * i + 1] =
            std::lround(12000 * std::sin(2 * 3.141592653589793 * 20000 * i / 48000));
    }
    for (auto op: {SAMPLE_PROCESS_DSS1, SAMPLE_PROCESS_MIRAGE}) {
        SampleCapture job;
        std::vector<float> work(SampleCapture::kWorkspaceFloats);
        std::vector<int16_t> output(SampleCapture::OutputFrames(4800, 48000, op) * 2);
        ASSERT_TRUE(job.Begin(source.data(), output.data(), m, work.data(), op));
        job.Pump(0);
        EXPECT_EQ(job.Progress(), 0);
        while (job.Busy())
            job.Pump();
        const auto& result = job.Metadata();
        EXPECT_EQ(result.gain_db_x10, -60);
        EXPECT_EQ(result.start_frame, (uint64_t(480) * result.sample_rate + 24000) / 48000);
        EXPECT_EQ(result.loop_start, (uint64_t(960) * result.sample_rate + 24000) / 48000);
        EXPECT_EQ(result.loop_end, (uint64_t(3840) * result.sample_rate + 24000) / 48000);
        double pass = 0, stop = 0;
        for (size_t i = 128; i < output.size() - 128; i += 2) {
            pass += double(output[i]) * output[i];
            stop += double(output[i + 1]) * output[i + 1];
        }
        // The modelled filters let 20 kHz alias at their own attenuation: the
        // CEM3328 at 15 kHz, and the DSS-1's fixed 20 kHz low-pass.
        using namespace WaveX::Audio::InputFilter;
        const double expected =
            op == SAMPLE_PROCESS_MIRAGE
                ? std::abs(Cem3328(20000, 15000)) / std::abs(Cem3328(1000, 15000))
                : std::abs(Butterworth4(20000, 20000)) / std::abs(Butterworth4(1000, 20000));
        EXPECT_NEAR(std::sqrt(stop / pass), expected, .01);
        EXPECT_EQ(job.Progress(), 100);
        EXPECT_FALSE(job.Begin(source.data(), source.data(), m, work.data(), op));
    }
}
}  // namespace
// Least-squares sine fit at a known frequency; returns SINAD in dB and the
// fitted amplitude.
static double SineSinad(const std::vector<int16_t>& y,
                        double f,
                        double fs,
                        double* amplitude = nullptr) {
    const double w = 2 * 3.141592653589793 * f / fs;
    double s[3][3] = {}, r[3] = {};
    const size_t a = 200, b = y.size() - 200;
    for (size_t n = a; n < b; ++n) {
        const double v[3] = {std::sin(w * n), std::cos(w * n), 1};
        for (int i = 0; i < 3; ++i) {
            r[i] += v[i] * y[n];
            for (int j = 0; j < 3; ++j)
                s[i][j] += v[i] * v[j];
        }
    }
    for (int i = 0; i < 3; ++i)
        for (int k = i + 1; k < 3; ++k) {
            const double f2 = s[k][i] / s[i][i];
            for (int j = i; j < 3; ++j)
                s[k][j] -= f2 * s[i][j];
            r[k] -= f2 * r[i];
        }
    double x[3];
    for (int i = 2; i >= 0; --i) {
        double t = r[i];
        for (int j = i + 1; j < 3; ++j)
            t -= s[i][j] * x[j];
        x[i] = t / s[i][i];
    }
    double signal = 0, error = 0;
    for (size_t n = a; n < b; ++n) {
        const double m = x[0] * std::sin(w * n) + x[1] * std::cos(w * n);
        signal += m * m;
        error += (y[n] - m - x[2]) * (y[n] - m - x[2]);
    }
    if (amplitude)
        *amplitude = std::hypot(x[0], x[1]);
    return 10 * std::log10(signal / error);
}
TEST(SamplerCapture, TwelveBitProfilesReachTheirQuantizerFloorAtHighFrequencies) {
    // Nearest-phase selection measured 49.8 dB here; ideal 12-bit at -1 dBFS is 73 dB.
    for (auto op: {SAMPLE_PROCESS_DSS1}) {
        std::vector<int16_t> source(44100);
        for (size_t i = 0; i < source.size(); ++i)
            source[i] = std::lround(29204 * std::sin(2 * 3.141592653589793 * 10000 * i / 44100));
        Render r;
        r.Run(source, 44100, 1, 32, op);
        EXPECT_GT(SineSinad(r.output, 10000, r.job.Metadata().sample_rate), 71.) << int(op);
    }
}
TEST(SamplerCapture, MirageCaptureFollowsTheCem3328Response) {
    // Gain of tones through the recipe matches the analog model, not a brick wall.
    for (double f: {1000., 5000., 10000., 12000.}) {
        std::vector<int16_t> source(44100);
        for (size_t i = 0; i < source.size(); ++i)
            source[i] = std::lround(29204 * std::sin(2 * 3.141592653589793 * f * i / 44100));
        Render r;
        r.Run(source, 44100, 1, 32, SAMPLE_PROCESS_MIRAGE);
        double amplitude = 0;
        SineSinad(r.output, f, r.job.Metadata().sample_rate, &amplitude);
        const double expected =
            20 * std::log10(std::abs(WaveX::Audio::InputFilter::Cem3328(f, 15000)));
        EXPECT_NEAR(20 * std::log10(amplitude / 29204), expected, .15) << f;
    }
}
TEST(SampleCapture, DpcmNoiseFollowsSlopeAndTheS3528PassbandIsFlat) {
    // Closed-loop DPCM: a slow tone codes fine steps, a bright one coarse ones.
    // Plain mu-law PCM measured a flat 38.7 dB at every frequency.
    const auto sinad = [](double f) {
        std::vector<int16_t> source(44100);
        for (size_t i = 0; i < source.size(); ++i)
            source[i] = std::lround(29204 * std::sin(2 * 3.141592653589793 * f * i / 44100));
        Render r;
        r.Run(source, 44100, 1, 32);
        return SineSinad(r.output, f, r.job.Metadata().sample_rate);
    };
    EXPECT_GT(sinad(100), 60.);
    EXPECT_LT(sinad(10000), 40.);
    EXPECT_GT(sinad(10000), 28.);
    // Stereo-linked: 1 kHz left and 12 kHz right at equal level stay within
    // the elliptic filter's 0.1 dB ripple plus coding noise.
    std::vector<int16_t> source(44100 * 2);
    for (size_t i = 0; i < 44100; ++i) {
        source[2 * i] = std::lround(16000 * std::sin(2 * 3.141592653589793 * 1000 * i / 44100));
        source[2 * i + 1] =
            std::lround(16000 * std::sin(2 * 3.141592653589793 * 12000 * i / 44100));
    }
    Render r;
    r.Run(source, 44100, 2, 32);
    std::vector<int16_t> left, right;
    for (size_t i = 0; i < r.output.size(); i += 2) {
        left.push_back(r.output[i]);
        right.push_back(r.output[i + 1]);
    }
    double a = 0, b = 0;
    const double fs = r.job.Metadata().sample_rate;
    SineSinad(left, 1000, fs, &a);
    SineSinad(right, 12000, fs, &b);
    EXPECT_NEAR(20 * std::log10(b / a), 0, .3);
}
TEST(SampleCapture, EmaxRecipesUseTheEightMegahertzClockAndTheirOwnFilter) {
    const struct {
        uint8_t op;
        uint32_t divisor;
    } cases[] = {{SAMPLE_PROCESS_EMAX_10K, 800},
                 {SAMPLE_PROCESS_EMAX_15K, 512},
                 {SAMPLE_PROCESS_EMAX_20K, 400},
                 {SAMPLE_PROCESS_EMAX, 288},
                 {SAMPLE_PROCESS_EMAX_31K, 256},
                 {SAMPLE_PROCESS_EMAX_42K, 192}};
    for (const auto& c: cases) {
        const auto recipe = WaveX::Audio::CaptureRecipe(c.op);
        EXPECT_NEAR(double(recipe.rate), 8e6 / c.divisor, .5);
        EXPECT_NEAR(double(recipe.filter_hz), .45 * 8e6 / c.divisor, .5);
        EXPECT_EQ(recipe.coding, WaveX::Audio::CaptureCoding::EmaxDpcm);
        EXPECT_EQ(recipe.filter, WaveX::Audio::CaptureFilter::Rf5609);
        EXPECT_EQ(recipe.dac_bits, 12);
        EXPECT_TRUE(recipe.normalize);
    }
    EXPECT_EQ(WaveX::Audio::CaptureRecipe(SAMPLE_PROCESS_EMAX).rate, 27778u);
}
TEST(SampleCapture, EmaxCodingIsLogDpcmThroughTheTwelveBitDac) {
    const auto render = [](double f, uint8_t op = SAMPLE_PROCESS_EMAX) {
        std::vector<int16_t> source(44100);
        for (size_t i = 0; i < source.size(); ++i)
            source[i] = std::lround(29204 * std::sin(2 * 3.141592653589793 * f * i / 44100));
        Render r;
        r.Run(source, 44100, 1, 32, op);
        return r;
    };
    // DPCM noise follows slope: a slow tone codes fine differences, a bright
    // one coarse ones. Every level is a 12-bit DAC word; the peak is normalized.
    const auto slow = render(100), bright = render(10000);
    EXPECT_GT(SineSinad(slow.output, 100, slow.job.Metadata().sample_rate), 55.);
    const double sinad = SineSinad(bright.output, 10000, bright.job.Metadata().sample_rate);
    EXPECT_LT(sinad, 45.);
    EXPECT_GT(sinad, 25.);
    int peak = 0;
    for (auto v: slow.output) {
        ASSERT_EQ(((int(v) % 16) + 16) % 16, 0);
        peak = std::max(peak, std::abs(int(v)));
    }
    EXPECT_GT(peak, 32000);
    EXPECT_EQ(slow.job.Metadata().gain_db_x10, 0);
    // The RF5609 model rejects what would alias: a 20 kHz tone at 27,778 Hz
    // would fold to 7.8 kHz. Both tones share one normalized render.
    std::vector<int16_t> two(44100);
    for (size_t i = 0; i < two.size(); ++i)
        two[i] = std::lround(14000 * (std::sin(2 * 3.141592653589793 * 1000 * i / 44100) +
                                      std::sin(2 * 3.141592653589793 * 20000 * i / 44100)));
    Render mixed;
    mixed.Run(two, 44100, 1, 32, SAMPLE_PROCESS_EMAX);
    double alias = 0, pass = 0;
    SineSinad(mixed.output, 27778 - 20000, 27778, &alias);
    SineSinad(mixed.output, 1000, 27778, &pass);
    EXPECT_LT(alias / pass, .01);
    // Silence stays exactly zero.
    Render silent;
    silent.Run(std::vector<int16_t>(4096, 0), 48000, 1, 32, SAMPLE_PROCESS_EMAX_42K);
    EXPECT_TRUE(std::all_of(
        silent.output.begin(), silent.output.end(), [](int16_t value) { return value == 0; }));
}
TEST(SampleCapture, EmaxClosedLoopTracksItsTargetThroughTheLeak) {
    // The leaky accumulator, y = 0.9805 y + 0.4375 level (ConvertWithMoss),
    // follows a moderate tone within one coarse AM6072 step.
    float y = 0;
    for (int n = 0; n < 2000; ++n) {
        const float target = 20000.f * std::sin(n * .07f);
        const float predicted = WaveX::Audio::kEmaxLeak * y;
        const float error = (target - predicted) / WaveX::Audio::kEmaxCodeGain;
        const auto code = WaveX::Audio::MuLaw::Encode(
            static_cast<int16_t>(std::lround(std::clamp(error, -32768.f, 32767.f))));
        y = predicted + WaveX::Audio::kEmaxCodeGain * WaveX::Audio::MuLaw::Decode(code);
        if (n > 50)
            ASSERT_NEAR(y, target, 600.f) << n;
    }
}
TEST(SampleCapture, DssRecipesShareTheFixedTwentyKilohertzInputFilter) {
    const struct {
        uint8_t op;
        uint32_t rate;
    } cases[] = {{SAMPLE_PROCESS_DSS1_48K, 48000},
                 {SAMPLE_PROCESS_DSS1, 32000},
                 {SAMPLE_PROCESS_DSS1_24K, 24000},
                 {SAMPLE_PROCESS_DSS1_16K, 16000},
                 {SAMPLE_PROCESS_DSS1_6, 32000}};
    for (const auto& c: cases) {
        const auto recipe = WaveX::Audio::CaptureRecipe(c.op);
        EXPECT_EQ(recipe.rate, c.rate);
        EXPECT_EQ(recipe.filter, WaveX::Audio::CaptureFilter::Dss1);
        EXPECT_EQ(recipe.filter_hz, 20000);
        EXPECT_EQ(recipe.linear_bits, 12);
    }
    EXPECT_NEAR(20 * std::log10(std::abs(WaveX::Audio::InputFilter::Butterworth4(20000, 20000))),
                -3.01,
                .01);
    // At 16 kHz a 12 kHz tone is above Nyquist; the hardware's filter passes
    // it at -0.5 dB, so it folds to 4 kHz nearly intact.
    std::vector<int16_t> source(44100);
    for (size_t i = 0; i < source.size(); ++i)
        source[i] = std::lround(16000 * std::sin(2 * 3.141592653589793 * 12000 * i / 44100));
    Render r;
    r.Run(source, 44100, 1, 32, SAMPLE_PROCESS_DSS1_16K);
    double folded = 0;
    SineSinad(r.output, 4000, 16000, &folded);
    const double expected = std::abs(WaveX::Audio::InputFilter::Butterworth4(12000, 20000));
    EXPECT_NEAR(folded / 16000, expected, .02);
}
