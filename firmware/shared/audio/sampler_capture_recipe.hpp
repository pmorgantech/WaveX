#pragma once

#include "spi_protocol/protocol.h"

#include "audio/mirage_doc.hpp"

namespace WaveX::Audio {
// Analog input filter ahead of the converter. Ideal is a brick wall at the
// recipe's Nyquist; the others model a documented hardware filter, so content
// above Nyquist aliases as far as that filter lets it.
enum class CaptureFilter : uint8_t { Ideal, Cem3328, S3528, Rf5609, Dss1 };

// How the converted signal is stored: uniform linear levels, or a closed-loop
// DPCM whose decoder is the stored sound.
enum class CaptureCoding : uint8_t { Linear, EiiDpcm, EmaxDpcm };

// Capture recipes: published rates, converters and input filters where known.
// Stored PCM16 and actual rate are authoritative; playback mode is independent.
struct SamplerCaptureRecipe {
    uint32_t rate = 0;
    uint8_t linear_bits = 0;  // Linear coding only
    bool normalize = false;
    // Mirage converters are offset binary with code 0 reserved as the sample
    // end marker, so the negative limit mirrors the positive one.
    bool symmetric = false;
    CaptureFilter filter = CaptureFilter::Ideal;
    uint16_t filter_hz = 0;
    // Playback DAC word: the low bits are dropped (truncated) after coding.
    // Korg DSS-1 per-patch DAC resolution (10/8/7/6 bits); the Emax's 12-bit
    // DAC takes the top of the E-chip's 16-bit output. 0 keeps the full word.
    uint8_t dac_bits = 0;
    CaptureCoding coding = CaptureCoding::Linear;
};

// E-mu Emulator II coding (service manual; Tuth/eii-emu, emu2utils e2codec):
// the AM6072 mu-255 DAC codes the prediction error of a switched-capacitor
// leaky integrator, y[n] = 50/51 (y[n-1] + dac[n]), in a closed loop while
// sampling. G.711's 132-bias levels are exactly 4x the AM6072's, so PCM16
// full scale 32124 is the DAC's full scale 8031.
constexpr float kEiiIntegrator = 50.f / 51.f;
constexpr float kEiiDacFullScale = 32124.f;

// E-mu Emax E-chip log-DPCM (service manual: "not companding", 12-bit
// system; Rossum, US 5,144,676): each byte is the AM6072 law's level of a
// difference, accumulated with a leak, y[n] = 0.9805 y[n-1] + 0.4375 code[n].
// Constants from ConvertWithMoss's decoder (EmaxConstants.java), fitted to
// spectra rather than documented; the capture encodes in a closed loop.
constexpr float kEmaxLeak = 0.9805f;
constexpr float kEmaxCodeGain = 0.4375f;

// Emax: 8 MHz / N sample clock; the input passes an RF5609 7-pole elliptic
// switched-capacitor low-pass. Its cutoff ratio is undocumented: 0.45 of the
// rate is an assumption (the EII's 12.5 kHz at 27,778 Hz).
constexpr SamplerCaptureRecipe EmaxRecipe(uint32_t divisor) {
    SamplerCaptureRecipe r{};
    r.rate = (8000000u + divisor / 2) / divisor;
    r.normalize = true;
    r.filter = CaptureFilter::Rf5609;
    r.filter_hz = static_cast<uint16_t>((8000000u * 9u / 20u + divisor / 2) / divisor);
    r.dac_bits = 12;
    r.coding = CaptureCoding::EmaxDpcm;
    return r;
}
constexpr SamplerCaptureRecipe CaptureRecipe(uint8_t op) {
    using namespace Protocol;
    switch (op) {
        case SAMPLE_PROCESS_EII:
            // 10 MHz / 360 (8254 channel timer), sampled through the S3528
            // elliptic low-pass at 12.5 kHz.
            return {27778, 0, true, false, CaptureFilter::S3528, 12500, 0, CaptureCoding::EiiDpcm};
        case SAMPLE_PROCESS_EMAX:
            return EmaxRecipe(288);
        case SAMPLE_PROCESS_EMAX_10K:
            return EmaxRecipe(800);
        case SAMPLE_PROCESS_EMAX_15K:
            return EmaxRecipe(512);
        case SAMPLE_PROCESS_EMAX_20K:
            return EmaxRecipe(400);
        case SAMPLE_PROCESS_EMAX_31K:
            return EmaxRecipe(256);
        case SAMPLE_PROCESS_EMAX_42K:
            return EmaxRecipe(192);
        // Korg DSS-1: 12-bit SAR behind a fixed 20 kHz low-pass at every rate
        // (service manual), so the 32, 24 and 16 kHz captures alias.
        case SAMPLE_PROCESS_DSS1_48K:
            return {48000, 12, false, false, CaptureFilter::Dss1, 20000};
        case SAMPLE_PROCESS_DSS1:
            return {32000, 12, false, false, CaptureFilter::Dss1, 20000};
        case SAMPLE_PROCESS_DSS1_24K:
            return {24000, 12, false, false, CaptureFilter::Dss1, 20000};
        case SAMPLE_PROCESS_DSS1_16K:
            return {16000, 12, false, false, CaptureFilter::Dss1, 20000};
        case SAMPLE_PROCESS_DSS1_10:
            return {32000, 12, false, false, CaptureFilter::Dss1, 20000, 10};
        case SAMPLE_PROCESS_DSS1_8:
            return {32000, 12, false, false, CaptureFilter::Dss1, 20000, 8};
        case SAMPLE_PROCESS_DSS1_7:
            return {32000, 12, false, false, CaptureFilter::Dss1, 20000, 7};
        case SAMPLE_PROCESS_DSS1_6:
            return {32000, 12, false, false, CaptureFilter::Dss1, 20000, 6};
        case SAMPLE_PROCESS_MIRAGE:
            // Musician's manual parameter 73 default: 34 us, the DOC32 scan rate.
            // Input filter (parameter 74) fully open: the CEM3328 at 15 kHz.
            return {static_cast<uint32_t>(MirageDoc::ScanHz + .5),
                    8,
                    false,
                    true,
                    CaptureFilter::Cem3328,
                    15000};
        default:
            return {};
    }
}

// Uniform signed nearest-level quantization; no dither and exact digital silence.
// This arithmetic is foreground-only. Neither CMSIS nor DaisySP exposes a
// PCM16-to-arbitrary-bit-depth converter with this specified rounding rule.
inline int16_t QuantizeLinear(int16_t value, uint8_t bits, bool symmetric = false) {
    if (bits < 2 || bits > 16)
        return value;
    const int32_t step = int32_t{1} << (16 - bits);
    const int32_t magnitude = value < 0 ? -int32_t(value) : int32_t(value);
    const int32_t rounded = (magnitude + step / 2) / step * step;
    const int32_t limit = value < 0 && !symmetric ? 32768 : 32768 - step;
    const int32_t bounded = rounded < limit ? rounded : limit;
    return static_cast<int16_t>(value < 0 ? -bounded : bounded);
}

// Drops a two's-complement word's low bits, as a DAC wired to its top bits
// would: rounds toward negative infinity. Foreground-only.
inline int16_t TruncateLinear(int16_t value, uint8_t bits) {
    if (bits < 2 || bits > 16)
        return value;
    const int shift = 16 - bits;
    return static_cast<int16_t>((int32_t(value) >> shift) * (int32_t{1} << shift));
}
}  // namespace WaveX::Audio
