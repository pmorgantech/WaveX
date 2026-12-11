#pragma once

#include "spi_protocol/protocol.h"

#include "audio/mirage_doc.hpp"

namespace WaveX::Audio {
// Creative capture recipes, not measured converter/filter transfer functions.
// Stored PCM16 and actual rate are authoritative; playback mode is independent.
struct SamplerCaptureRecipe {
    uint32_t rate = 0;
    uint8_t linear_bits = 0;  // 0 selects the existing EII mu-law approximation
    bool normalize = false;
    // Mirage converters are offset binary with code 0 reserved as the sample
    // end marker, so the negative limit mirrors the positive one.
    bool symmetric = false;
};

constexpr SamplerCaptureRecipe CaptureRecipe(uint8_t op) {
    using namespace Protocol;
    switch (op) {
        case SAMPLE_PROCESS_EII:
            return {27700, 0, true};
        case SAMPLE_PROCESS_EMAX:
            return {27778, 12, false};
        case SAMPLE_PROCESS_DSS1:
            return {32000, 12, false};
        case SAMPLE_PROCESS_MIRAGE:
            // Musician's manual parameter 73 default: 34 us, the DOC32 scan rate.
            return {static_cast<uint32_t>(MirageDoc::ScanHz + .5), 8, false, true};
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
}  // namespace WaveX::Audio
