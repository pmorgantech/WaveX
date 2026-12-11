#pragma once

#include "spi_protocol/protocol.h"

#include "audio/mirage_doc.hpp"

namespace WaveX::Audio {
// Analog input filter ahead of the converter. Ideal is a brick wall at the
// recipe's Nyquist; the others model a documented hardware filter, so content
// above Nyquist aliases as far as that filter lets it.
enum class CaptureFilter : uint8_t { Ideal, Cem3328, S3528 };

// Capture recipes: published rates, converters and input filters where known.
// Stored PCM16 and actual rate are authoritative; playback mode is independent.
struct SamplerCaptureRecipe {
    uint32_t rate = 0;
    uint8_t linear_bits = 0;  // 0 selects the EII's companded DPCM
    bool normalize = false;
    // Mirage converters are offset binary with code 0 reserved as the sample
    // end marker, so the negative limit mirrors the positive one.
    bool symmetric = false;
    CaptureFilter filter = CaptureFilter::Ideal;
    uint16_t filter_hz = 0;
    // Korg DSS-1 per-patch DAC resolution (10/8/7/6 bits): the converter's low
    // bits are dropped from the 12-bit word; 0 keeps the full word.
    uint8_t dac_bits = 0;
};

// E-mu Emulator II coding (service manual; Tuth/eii-emu, emu2utils e2codec):
// the AM6072 mu-255 DAC codes the prediction error of a switched-capacitor
// leaky integrator, y[n] = 50/51 (y[n-1] + dac[n]), in a closed loop while
// sampling. G.711's 132-bias levels are exactly 4x the AM6072's, so PCM16
// full scale 32124 is the DAC's full scale 8031.
constexpr float kEiiIntegrator = 50.f / 51.f;
constexpr float kEiiDacFullScale = 32124.f;

constexpr SamplerCaptureRecipe CaptureRecipe(uint8_t op) {
    using namespace Protocol;
    switch (op) {
        case SAMPLE_PROCESS_EII:
            // 10 MHz / 360 (8254 channel timer), sampled through the S3528
            // elliptic low-pass at 12.5 kHz.
            return {27778, 0, true, false, CaptureFilter::S3528, 12500};
        case SAMPLE_PROCESS_EMAX:
            return {27778, 12, false};
        case SAMPLE_PROCESS_DSS1:
            return {32000, 12, false};
        case SAMPLE_PROCESS_DSS1_10:
            return {32000, 12, false, false, CaptureFilter::Ideal, 0, 10};
        case SAMPLE_PROCESS_DSS1_8:
            return {32000, 12, false, false, CaptureFilter::Ideal, 0, 8};
        case SAMPLE_PROCESS_DSS1_7:
            return {32000, 12, false, false, CaptureFilter::Ideal, 0, 7};
        case SAMPLE_PROCESS_DSS1_6:
            return {32000, 12, false, false, CaptureFilter::Ideal, 0, 6};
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
