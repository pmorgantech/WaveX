#pragma once

// Host reference for the experiment in docs/features/virtual-analog-filters.md.
// This is a single-nonlinearity ladder, NOT a circuit model of the SSM2044.
// Parameters/coefficient arithmetic match ZdfLadder; only the loop equation
// changes. Each instance owns four float TPT histories, committed once per
// sample. The double-precision bracketed solve is deliberately offline.

#include "../../firmware/daisy/src/audio/ladder_zdf.hpp"
#include <cmath>

namespace WaveX {
namespace FilterExperiment {

class ImplicitLadder {
   public:
    using Mode = AudioEngine::ZdfLadder::Mode;
    struct Solution {
        float input;
        double residual;
    };

    // Solve u = phi(a - b*u), b = k*G^4 >= 0. Since phi is monotone and
    // bounded by +/-1, F(u) = u - phi(a-b*u) is strictly increasing and
    // bracketed by [-1,1]. Forty-eight bisections bound root error by 2^-48
    // before rounding to float. Report residual AFTER that rounding.
    static Solution Solve(double a, double b) {
        if (a == 0.0)
            return {0.0f, 0.0};
        double lo = -1.0, hi = 1.0;
        for (int i = 0; i < 48; ++i) {
            const double mid = (lo + hi) * 0.5;
            if (mid - Clip(a - b * mid) > 0.0)
                hi = mid;
            else
                lo = mid;
        }
        const float u = static_cast<float>((lo + hi) * 0.5);
        return {u, static_cast<double>(u) - Clip(a - b * u)};
    }

    void Init(float sample_rate) {
        sample_rate_ = sample_rate > 0.0f ? sample_rate : 48000.0f;
        mode_ = Mode::LP24;
        compensation_ = 0.5f;
        k_ = 0.0f;
        SetInputDrive(1.0f);
        SetRes(0.0f);
        SetFreq(5000.0f);
        Reset();
    }

    void Reset() {
        for (float& s: states_)
            s = 0.0f;
        residual_ = 0.0;
    }

    void SetFreq(float hz) {
        const float top = sample_rate_ * 0.45f;
        hz = hz < 5.0f ? 5.0f : (hz > top ? top : hz);
        const float g = AudioEngine::TanPi(hz / sample_rate_);
        G_ = g / (1.0f + g);
        G2_ = G_ * G_;
        G3_ = G2_ * G_;
        one_minus_G_ = 1.0f - G_;
    }

    void SetRes(float res) {
        constexpr float max = AudioEngine::ZdfLadder::kMaxResonance;
        res = res < 0.0f ? 0.0f : (res > max ? max : res);
        k_ = 4.0f * res;
        input_gain_ = 1.0f + compensation_ * k_;
    }

    void SetInputDrive(float drive) {
        drive_ = drive < 0.0f ? 0.0f : (drive > 4.0f ? 4.0f : drive);
        drive_scaled_ = drive_ > 1.0f ? 1.0f + (drive_ - 1.0f) * 0.5f : drive_;
    }

    // Separate comparison axis: 0 exposes the uncompensated ladder's bass
    // loss. Default 0.5 matches WaveX. Keep drive scaling fixed in both cases
    // so only resonance compensation changes; this is not chip calibration.
    void SetPassbandCompensation(float amount) {
        compensation_ = amount < 0.0f ? 0.0f : (amount > 0.5f ? 0.5f : amount);
        input_gain_ = 1.0f + compensation_ * k_;
    }

    void SetFilterMode(Mode mode) { mode_ = mode; }
    double LastResidual() const { return residual_; }

    float Process(float in) {
        const float S =
            one_minus_G_ * (G3_ * states_[0] + G2_ * states_[1] + G_ * states_[2] + states_[3]);
        const float x = in * drive_scaled_ * input_gain_;
        const Solution solved = Solve(x - k_ * S, k_ * G2_ * G2_);
        residual_ = solved.residual;
        const float u = solved.input;
        const float y1 = Stage(u, states_[0]);
        const float y2 = Stage(y1, states_[1]);
        const float y3 = Stage(y2, states_[2]);
        const float y4 = Stage(y3, states_[3]);
        switch (mode_) {
            case Mode::LP24:
                return y4;
            case Mode::LP12:
                return y2;
            case Mode::BP24:
                return (y2 + y4) * 4.0f - y3 * 8.0f;
            case Mode::BP12:
                return (y1 - y2) * 2.0f;
            case Mode::HP24:
                return u + y4 - (y1 + y3) * 4.0f + y2 * 6.0f;
            case Mode::HP12:
                return u + y2 - y1 * 2.0f;
            default:
                return 0.0f;
        }
    }

   private:
    static double Clip(double x) {
        if (x > 3.0)
            return 1.0;
        if (x < -3.0)
            return -1.0;
        const double x2 = x * x;
        return x * (27.0 + x2) / (27.0 + 9.0 * x2);
    }
    float Stage(float x, float& s) const {
        const float v = (x - s) * G_;
        const float y = v + s;
        s = y + v;
        return y;
    }

    float sample_rate_ = 48000.0f;
    float G_ = 0.0f, G2_ = 0.0f, G3_ = 0.0f, one_minus_G_ = 1.0f;
    float k_ = 0.0f, input_gain_ = 1.0f;
    float compensation_ = 0.5f, drive_ = 1.0f, drive_scaled_ = 1.0f;
    float states_[4] = {};
    double residual_ = 0.0;
    Mode mode_ = Mode::LP24;
};

}  // namespace FilterExperiment
}  // namespace WaveX
