// Boot-time generator for the ROM waveform tables (Voice/Preset roadmap Stage 8b).
//
// The persistent QSPI image bakes the tables into flash (scripts/gen_rom_waveforms.py).
// The SRAM debug image has no room for 139 KB of `.rodata`, so it links none of them and
// builds each table into the sample arena at boot with this generator instead. It is
// the same algorithm and the same parameters as the script: harmonic cap below
// GUARD * engine rate at the zone's top key, the mild Lanczos taper over the upper half of
// the harmonics, a radix-2 FFT of the sine series, -1 dBFS peak normalisation and
// round-to-nearest-even into int16. A host test compares every sample of every table
// with the Python output (within +/-1 LSB; double arithmetic matches it to far better).
//
// The maths is self-contained (a Taylor sine/cosine and a stepped semitone ratio): the
// libm double sin/cos/pow would add about 14 KB of argument-reduction code and tables to
// an image that has none to spare.
//
// Header-only, HAL-free, valid C++17, no heap. Main loop only: one table is about 11k
// butterflies. The caller supplies the workspace (48 KB); the debug image keeps it in its
// SDRAM runtime block rather than in AXI SRAM.
#pragma once

#include "audio/rom_waveforms.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace WaveX {
namespace Audio {
namespace RomWaveforms {
namespace Generator {

constexpr double kPi = 3.14159265358979323846;
/// Highest kept harmonic stays below kGuard * engine rate (script: GUARD).
constexpr double kGuard = 0.45;
/// The table's own Nyquist bin is excluded (script: MAX_HARMONIC).
constexpr uint32_t kMaxHarmonic = kTableFrames / 2 - 1;
constexpr double kPeakDbfs = -1.0;
/// 10^(kPeakDbfs / 20), fixed so no pow() is linked.
constexpr double kPeakGain = 0.8912509381337456;

/// sin(x) and cos(x) in double precision for |x| up to a few radians: reduction to
/// [-pi/4, pi/4] by the nearest quarter turn, then a Taylor series (error ~1e-16).
inline void SinCos(double x, double& sine, double& cosine) {
    constexpr double kHalfPiHigh = 1.5707963267948966;
    constexpr double kHalfPiLow = 6.123233995736766e-17;
    const double q = std::nearbyint(x * (2.0 / kPi));
    const double r = (x - q * kHalfPiHigh) - q * kHalfPiLow;
    const double r2 = r * r;
    double s = 1.0, c = 1.0;
    // sin r = r * (1 - r2/(2*3) * (1 - r2/(4*5) * ...)), cos likewise.
    for (int n = 25; n >= 3; n -= 2)
        s = 1.0 - s * r2 / (static_cast<double>(n - 1) * n);
    for (int n = 24; n >= 2; n -= 2)
        c = 1.0 - c * r2 / (static_cast<double>(n - 1) * n);
    s *= r;
    switch (static_cast<int>(q) & 3) {
        case 0:
            sine = s, cosine = c;
            break;
        case 1:
            sine = c, cosine = -s;
            break;
        case 2:
            sine = -s, cosine = -c;
            break;
        default:
            sine = -c, cosine = s;
            break;
    }
}

/// FFT scratch and the twiddle table. Roughly 48 KB; build with Prepare().
struct Workspace {
    double re[kTableFrames];
    double im[kTableFrames];
    double cosine[kTableFrames / 2];
    double sine[kTableFrames / 2];
};
constexpr size_t kWorkspaceBytes = sizeof(Workspace);

/// Fills the twiddle table (1024 sin/cos pairs, about 1 ms on the Daisy). Once per workspace.
inline void Prepare(Workspace& ws) {
    for (uint32_t t = 0; t < kTableFrames / 2; ++t) {
        SinCos(2.0 * kPi * t / kTableFrames, ws.sine[t], ws.cosine[t]);
    }
}

/// Highest harmonic kept for a zone (script: harmonic_cap).
inline uint32_t HarmonicCap(uint8_t zone) {
    // 440 * 2^((key - 69) / 12) as whole octaves times a stepped semitone ratio.
    constexpr double kSemitone = 1.0594630943592953;  // 2^(1/12)
    const int steps = static_cast<int>(ZoneKeyHigh(zone)) - 69;
    const int octaves = steps >= 0 ? steps / 12 : -((11 - steps) / 12);  // floor(steps / 12)
    double freq = 440.0;
    for (int o = 0; o < octaves; ++o)
        freq *= 2.0;
    for (int o = 0; o > octaves; --o)
        freq *= 0.5;
    for (int i = 0; i < steps - 12 * octaves; ++i)
        freq *= kSemitone;
    const double cap = std::floor(kGuard * kEngineRateHz / freq);
    return cap > kMaxHarmonic ? kMaxHarmonic : static_cast<uint32_t>(cap);
}

/// Taper of harmonic n for a series capped at `cap` (script: sigma).
inline double Sigma(uint32_t n, uint32_t cap) {
    const uint32_t start = cap / 2;
    if (n <= start)
        return 1.0;
    const double x = 0.5 * (n - start) / (cap - start + 1);
    double sine, cosine;
    SinCos(kPi * x, sine, cosine);
    return sine / (kPi * x);
}

/// Sine-series coefficient of harmonic n (zero when absent; script: coefficient).
inline double Coefficient(Wave wave, uint32_t n) {
    switch (wave) {
        case Wave::Saw:
            return (2.0 / kPi) * ((n % 2) ? 1.0 : -1.0) / n;
        case Wave::Square:
            return (n % 2 == 0) ? 0.0 : (4.0 / kPi) / n;
        case Wave::Triangle: {
            if (n % 2 == 0)
                return 0.0;
            const double sign = (((n - 1) / 2) % 2 == 0) ? 1.0 : -1.0;
            return sign * (8.0 / (kPi * kPi)) / (static_cast<double>(n) * n);
        }
        case Wave::Sine:
            return n == 1 ? 1.0 : 0.0;
    }
    return 0.0;
}

/// In-place forward FFT (e^-i) of ws.re / ws.im.
inline void Fft(Workspace& ws) {
    constexpr uint32_t n = kTableFrames;
    uint32_t j = 0;
    for (uint32_t i = 1; i < n; ++i) {
        uint32_t bit = n >> 1;
        while (j & bit) {
            j ^= bit;
            bit >>= 1;
        }
        j |= bit;
        if (i < j) {
            const double r = ws.re[i], m = ws.im[i];
            ws.re[i] = ws.re[j];
            ws.im[i] = ws.im[j];
            ws.re[j] = r;
            ws.im[j] = m;
        }
    }
    for (uint32_t size = 2; size <= n; size *= 2) {
        const uint32_t half = size / 2;
        const uint32_t stride = n / size;
        for (uint32_t start = 0; start < n; start += size) {
            for (uint32_t k = 0; k < half; ++k) {
                const double wr = ws.cosine[k * stride];
                const double wi = -ws.sine[k * stride];
                const uint32_t a = start + k;
                const uint32_t b = a + half;
                const double tr = ws.re[b] * wr - ws.im[b] * wi;
                const double ti = ws.re[b] * wi + ws.im[b] * wr;
                ws.re[b] = ws.re[a] - tr;
                ws.im[b] = ws.im[a] - ti;
                ws.re[a] += tr;
                ws.im[a] += ti;
            }
        }
    }
}

/// Builds table `index` into `out` (kTableFrames samples). `ws` must be Prepare()d.
/// False for an index past the last table.
inline bool Generate(uint8_t index, int16_t* out, Workspace& ws) {
    if (index >= kTableCount || !out)
        return false;
    const Wave wave = TableWave(index);
    uint32_t cap = 1;
    if (wave != Wave::Sine)
        cap = HarmonicCap(TableZone(index));
    for (uint32_t i = 0; i < kTableFrames; ++i) {
        ws.re[i] = 0.0;
        ws.im[i] = 0.0;
    }
    for (uint32_t n = 1; n <= cap; ++n) {
        const double c = Coefficient(wave, n);
        if (c != 0.0)
            ws.re[n] = wave == Wave::Sine ? c : c * Sigma(n, cap);
    }
    Fft(ws);
    // x[k] = -im[k]: Im of sum c_n e^{-i...} is -sum c_n sin(...). Peak, then scale.
    double peak = 0.0;
    for (uint32_t k = 0; k < kTableFrames; ++k)
        peak = std::fmax(peak, std::fabs(ws.im[k]));
    const double scale = 32767.0 * kPeakGain / peak;
    for (uint32_t k = 0; k < kTableFrames; ++k)
        out[k] = static_cast<int16_t>(std::nearbyint(-ws.im[k] * scale));
    return true;
}

}  // namespace Generator
}  // namespace RomWaveforms
}  // namespace Audio
}  // namespace WaveX
