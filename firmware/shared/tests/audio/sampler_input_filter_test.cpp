#include "audio/sampler_input_filter.hpp"

#include <gtest/gtest.h>

#include <cmath>

using namespace WaveX::Audio;
namespace {
double Db(std::complex<double> h) {
    return 20 * std::log10(std::abs(h));
}
}  // namespace
TEST(SamplerInputFilter, Cem3328IsFourPolesAtTheCutoff) {
    EXPECT_NEAR(Db(InputFilter::Cem3328(0, 15000)), 0, 1e-12);
    EXPECT_NEAR(Db(InputFilter::Cem3328(15000, 15000)), -12.0412, 1e-3);
    // 24 dB/octave far above the cutoff.
    EXPECT_NEAR(
        Db(InputFilter::Cem3328(240000, 15000)) - Db(InputFilter::Cem3328(480000, 15000)), 24., .1);
}
TEST(SamplerInputFilter, S3528IsTheSeventhOrderEllipticPrototype) {
    EXPECT_NEAR(Db(InputFilter::S3528(0, 12500)), 0, 1e-6);  // odd order: unit DC gain
    for (double f = 0; f <= 12500; f += 250)
        EXPECT_GT(Db(InputFilter::S3528(f, 12500)), -.1001) << f;
    EXPECT_NEAR(Db(InputFilter::S3528(12500, 12500)), -.1, 1e-6);
    for (double f = 15000; f <= 60000; f += 500)
        EXPECT_LT(Db(InputFilter::S3528(f, 12500)), -50.7) << f;
}
TEST(SamplerInputFilter, IdealHasNoResponseAndNoSpan) {
    EXPECT_EQ(InputFilter::Response(CaptureFilter::Ideal, 20000, 15000), std::complex<double>(1.));
    EXPECT_EQ(InputFilter::ResponseSeconds(CaptureFilter::Ideal, 15000), 0.);
    EXPECT_GT(InputFilter::ResponseSeconds(CaptureFilter::S3528, 12500), 2e-3);
}
