#pragma once
#include "audio/sampler_capture_recipe.hpp"
#include <complex>

namespace WaveX::Audio::InputFilter {
// Continuous-time responses of the capture recipes' analog input filters.
// Foreground-only: the capture job samples them once to build its kernel.

// Ensoniq Mirage: the sampled input passes through a voice's CEM3328 (MAME
// enmirage.cpp), a 4-pole low-pass, 24 dB/octave (musician's manual,
// parameters 36 and 74). Modelled at zero resonance as four identical poles
// at the cutoff.
inline std::complex<double> Cem3328(double hz, double cutoff_hz) {
    const std::complex<double> pole{1., hz / cutoff_hz};
    const auto two = pole * pole;
    return 1. / (two * two);
}

// E-mu Emulator II: an AMI S3528 switched-capacitor low-pass, 7th-order
// elliptic, clocked for 12.5 kHz while sampling (EII service manual; the
// Tuth/eii-emu analysis). Prototype: 0.1 dB ripple, 51 dB stopband, passband
// edge 1 rad/s (scipy.signal.ellip(7, 0.1, 51, 1, analog=True)).
constexpr double kS3528Zeros[3] = {2.2298580441627256, 1.3939071030200285, 1.216907021874574};
constexpr double kS3528RealPole = -0.5195233782208057;
constexpr double kS3528Poles[3][2] = {{-0.37117828945302367, 0.6269829596425377},
                                      {-0.16153587816934348, 0.9284647159876485},
                                      {-0.04111904949148292, 1.0245159562477963}};
constexpr double kS3528Gain = 0.018000456670479587;
inline std::complex<double> S3528(double hz, double cutoff_hz) {
    const std::complex<double> s{0., hz / cutoff_hz};
    std::complex<double> h = kS3528Gain / (s - kS3528RealPole);
    for (int i = 0; i < 3; ++i) {
        // Conjugate pairs: (s - jz)(s + jz) and (s - p)(s - conj(p)).
        h *= (s * s + kS3528Zeros[i] * kS3528Zeros[i]);
        const std::complex<double> p{kS3528Poles[i][0], kS3528Poles[i][1]};
        h /= (s - p) * (s - std::conj(p));
    }
    return h;
}

// Korg DSS-1: an op-amp low-pass fixed at 20 kHz for every sampling rate
// (service manual, IC67/IC68). Its order is undocumented: modelled as a
// 4-pole Butterworth, an assumption.
inline std::complex<double> Butterworth4(double hz, double cutoff_hz) {
    const std::complex<double> s{0., hz / cutoff_hz};
    constexpr double kDamping[2] = {0.7653668647301796, 1.8477590650225735};
    return 1. / ((s * s + kDamping[0] * s + 1.) * (s * s + kDamping[1] * s + 1.));
}

inline std::complex<double> Response(CaptureFilter filter, double hz, double cutoff_hz) {
    switch (filter) {
        case CaptureFilter::Cem3328:
            return Cem3328(hz, cutoff_hz);
        case CaptureFilter::S3528:
        case CaptureFilter::Rf5609:  // same 7th-order elliptic prototype
            return S3528(hz, cutoff_hz);
        case CaptureFilter::Dss1:
            return Butterworth4(hz, cutoff_hz);
        default:
            return 1.;
    }
}

// Impulse-response span holding all but 1e-8 of its energy.
inline double ResponseSeconds(CaptureFilter filter, double cutoff_hz) {
    switch (filter) {
        case CaptureFilter::Cem3328:
            return .18e-3 * 15000. / cutoff_hz;
        case CaptureFilter::S3528:
        case CaptureFilter::Rf5609:
            return 2.6e-3 * 12500. / cutoff_hz;
        case CaptureFilter::Dss1:  // slowest pole decays at 0.383 of the cutoff
            return .5e-3 * 20000. / cutoff_hz;
        default:
            return 0;
    }
}
}  // namespace WaveX::Audio::InputFilter
