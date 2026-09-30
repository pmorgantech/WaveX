#include "../../../../../tools/ladder_compare/implicit_ladder.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>

using WaveX::AudioEngine::ZdfLadder;
using WaveX::FilterExperiment::ImplicitLadder;

TEST(ImplicitLadderTest, RootIsBracketedAndResidualIsSmallIncludingClipBoundaries) {
    for (double b: {0.0, 0.01, 0.5, 2.0, 5.6}) {
        for (double a: {-20.0, -8.6, -3.0, -1.0, -0.00001, 0.0, 0.00001, 1.0, 3.0, 8.6, 20.0}) {
            const auto solution = ImplicitLadder::Solve(a, b);
            EXPECT_LE(std::abs(solution.input), 1.0f);
            EXPECT_LT(std::abs(solution.residual), 3.0e-7) << a << ", " << b;
            EXPECT_FLOAT_EQ(solution.input, -ImplicitLadder::Solve(-a, b).input);
        }
    }
}

TEST(ImplicitLadderTest, SmallSignalAgreesWithExistingLinearCoreInEveryMode) {
    for (auto mode: {ZdfLadder::Mode::LP24,
                     ZdfLadder::Mode::LP12,
                     ZdfLadder::Mode::BP24,
                     ZdfLadder::Mode::BP12,
                     ZdfLadder::Mode::HP24,
                     ZdfLadder::Mode::HP12}) {
        for (float cutoff: {80.0f, 1000.0f, 11999.0f, 12000.0f, 18000.0f, 21600.0f}) {
            ZdfLadder baseline;
            ImplicitLadder candidate;
            baseline.Init(48000.0f);
            candidate.Init(48000.0f);
            baseline.SetFreq(cutoff);
            candidate.SetFreq(cutoff);
            baseline.SetRes(0.5f);
            candidate.SetRes(0.5f);
            baseline.SetFilterMode(mode);
            candidate.SetFilterMode(mode);
            double error = 0.0, energy = 0.0;
            for (int i = 0; i < 2048; ++i) {
                const float input = i == 0 ? 0.0001f : 0.0f;
                const float a = baseline.Process(input), b = candidate.Process(input);
                error += static_cast<double>(a - b) * (a - b);
                energy += static_cast<double>(a) * a;
            }
            EXPECT_LT(error / energy, 1.0e-8) << cutoff << ", " << static_cast<int>(mode);
        }
    }
}

TEST(ImplicitLadderTest, SaturatedFeedbackProducesADistinctVariation) {
    ZdfLadder baseline;
    ImplicitLadder candidate;
    baseline.Init(48000.0f);
    candidate.Init(48000.0f);
    baseline.SetFreq(18000.0f);
    candidate.SetFreq(18000.0f);
    baseline.SetRes(1.35f);
    candidate.SetRes(1.35f);
    baseline.SetInputDrive(4.0f);
    candidate.SetInputDrive(4.0f);
    double error = 0.0;
    for (int i = 0; i < 4096; ++i) {
        const float input = 0.8f * std::sin(0.31f * static_cast<float>(i));
        const float delta = baseline.Process(input) - candidate.Process(input);
        error += static_cast<double>(delta) * delta;
        EXPECT_LT(std::abs(candidate.LastResidual()), 3.0e-7);
    }
    EXPECT_GT(error / 4096.0, 0.001);
}

TEST(ImplicitLadderTest, InitFromZeroedStorageAndResetProduceExactSilence) {
    ImplicitLadder candidate;
    std::memset(static_cast<void*>(&candidate), 0, sizeof(candidate));
    candidate.Init(48000.0f);
    candidate.SetRes(1.35f);
    for (int i = 0; i < 100; ++i)
        EXPECT_FLOAT_EQ(candidate.Process(0.0f), 0.0f);
    candidate.Process(0.5f);
    candidate.Reset();
    EXPECT_FLOAT_EQ(candidate.Process(0.0f), 0.0f);
}

TEST(ImplicitLadderTest, ModulatedExtremeSettingsRemainFiniteWithBoundedResidual) {
    ImplicitLadder candidate;
    candidate.Init(48000.0f);
    for (auto mode: {ZdfLadder::Mode::LP24,
                     ZdfLadder::Mode::LP12,
                     ZdfLadder::Mode::BP24,
                     ZdfLadder::Mode::BP12,
                     ZdfLadder::Mode::HP24,
                     ZdfLadder::Mode::HP12}) {
        candidate.SetFilterMode(mode);
        for (int i = 0; i < 10000; ++i) {
            if (i % 48 == 0) {
                candidate.SetFreq(i % 96 == 0 ? 5.0f : 21600.0f);
                candidate.SetRes(i % 144 == 0 ? 0.0f : 1.4f);
                candidate.SetInputDrive(i % 192 == 0 ? 0.0f : 4.0f);
            }
            const float out = candidate.Process(i % 2 == 0 ? 2.0f : -2.0f);
            ASSERT_TRUE(std::isfinite(out));
            ASSERT_LT(std::abs(out), 32.0f);
            ASSERT_LT(std::abs(candidate.LastResidual()), 3.0e-7);
        }
    }
}

TEST(ImplicitLadderTest, UncompensatedLowLevelDcHasExpectedResonanceBassLoss) {
    ImplicitLadder candidate;
    candidate.Init(48000.0f);
    candidate.SetFreq(1000.0f);
    candidate.SetRes(0.5f);  // k = 2, uncompensated DC gain = 1/(1+k).
    candidate.SetPassbandCompensation(0.0f);
    float out = 0.0f;
    for (int i = 0; i < 10000; ++i)
        out = candidate.Process(0.0001f);
    EXPECT_NEAR(out, 0.0001f / 3.0f, 1.0e-8f);
}
