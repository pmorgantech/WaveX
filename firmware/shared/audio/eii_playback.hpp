#pragma once
#include "audio/sampler_input_filter.hpp"
#include <cstdint>

namespace WaveX::Audio::EiiPlayback {
// E-mu Emulator II playback (hardware research 2026-12-11, from the eii-emu
// reading of the service schematics): each channel's 8254 counter divides a
// 10 MHz clock by an integer N and fetches one sample per period, so pitch
// moves in 1/N steps (about 4.8 cents at N = 360). The switched-capacitor
// integrator holds each decoded level for a whole period. The firmware's
// note-to-N table is unknown: N is the nearest divisor to the wanted rate.
constexpr uint32_t ClockHz = 10000000;
constexpr uint32_t BootDivisor = 360;  // 27,777.8 Hz
constexpr uint32_t MaxDivisor = 65535;

// The S3528 after the DAC runs from a fixed clock set once per voice from the
// sample's recorded rate, so it does NOT track the played pitch: notes below
// the root keep the images between (fs' - cutoff) and the cutoff. The cutoff
// is 0.45 of the recorded rate (12.5 kHz at 27,778 Hz, as while sampling).
constexpr float CutoffRatio = .45f;

// tan(x) for 0 <= x < pi/2 without libm: the design runs at note start in the
// audio callback, where QSPI-resident library code must not be called.
// Series to x^13 / x^12: relative error below 1e-7 up to 1.42 rad (0.45 Nyquist).
inline double Tan(double x) {
    const double x2 = x * x;
    double s = 1, c = 1, ts = 1, tc = 1;
    for (int k = 1; k <= 6; ++k) {
        ts *= -x2 / ((2 * k) * (2 * k + 1));
        tc *= -x2 / ((2 * k - 1) * (2 * k));
        s += ts;
        c += tc;
    }
    return x * s / c;
}

// The S3528's 7th-order elliptic prototype (sampler_input_filter.hpp) mapped
// to the host rate by the bilinear transform, prewarped at the cutoff: one
// first-order and three second-order sections, direct form II transposed.
struct Reconstruction {
    float first[3] = {};      // b0, b1, a1
    float second[3][5] = {};  // b0, b1, b2, a1, a2
    float state[2][7] = {};   // per channel: 1 + 2 * 3
    bool active = false;

    void Design(float cutoff_hz, float host_hz) {
        for (auto& channel: state)
            for (auto& value: channel)
                value = 0;
        active = cutoff_hz > 0 && cutoff_hz < CutoffRatio * host_hz;
        if (!active)
            return;
        using namespace InputFilter;
        constexpr double kPi = 3.14159265358979323846;
        const double k = 1. / Tan(kPi * cutoff_hz / host_hz);
        const double sigma = -kS3528RealPole;
        const double a0 = k + sigma;
        first[0] = static_cast<float>(kS3528Gain / a0);
        first[1] = first[0];
        first[2] = static_cast<float>((sigma - k) / a0);
        for (int i = 0; i < 3; ++i) {
            const double zero = kS3528Zeros[i] * kS3528Zeros[i];
            const double re = kS3528Poles[i][0], im = kS3528Poles[i][1];
            const double damping = -2 * re, magnitude = re * re + im * im;
            const double d0 = k * k + damping * k + magnitude;
            second[i][0] = static_cast<float>((k * k + zero) / d0);
            second[i][1] = static_cast<float>(2 * (zero - k * k) / d0);
            second[i][2] = second[i][0];
            second[i][3] = static_cast<float>(2 * (magnitude - k * k) / d0);
            second[i][4] = static_cast<float>((k * k - damping * k + magnitude) / d0);
        }
    }
    float Process(float x, uint32_t channel) {
        float* z = state[channel];
        float y = first[0] * x + z[0];
        z[0] = first[1] * x - first[2] * y;
        for (int i = 0; i < 3; ++i) {
            const float* c = second[i];
            float* s = z + 1 + 2 * i;
            const float in = y;
            y = c[0] * in + s[0];
            s[0] = c[1] * in - c[3] * y + s[1];
            s[1] = c[2] * in - c[4] * y;
        }
        return y;
    }
};
}  // namespace WaveX::Audio::EiiPlayback
