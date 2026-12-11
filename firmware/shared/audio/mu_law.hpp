#pragma once

#include <cstddef>
#include <cstdint>

namespace WaveX::Audio::MuLaw {
// G.711 mu-law code levels, using a symmetric PCM16 encoder (132 bias). The
// levels are exactly 4x the EII's AM6072 DAC levels ((2m+33) << chord) - 33.
constexpr int16_t Decode(uint8_t code) {
    const uint8_t bits = static_cast<uint8_t>(~code);
    const int32_t biased = ((int32_t(bits & 15u) << 3) + 132) << ((bits >> 4) & 7u);
    const int32_t magnitude = biased - 132;
    return static_cast<int16_t>((bits & 128u) ? -magnitude : magnitude);
}

constexpr uint8_t Encode(int16_t pcm) {
    const int32_t sample = pcm;
    const uint8_t sign = sample < 0 ? 128u : 0u;
    int32_t magnitude = sample < 0 ? -sample : sample;
    if (magnitude > 32635)
        magnitude = 32635;
    magnitude += 132;
    uint8_t segment = 0;
    for (int32_t limit = 255; magnitude > limit; limit = (limit << 1) | 1)
        ++segment;
    const uint8_t mantissa = static_cast<uint8_t>((magnitude >> (segment + 3)) & 15);
    return static_cast<uint8_t>(~(sign | (segment << 4) | mantissa));
}

// Foreground render only. Preserve PCM16 storage and rate/geometry; no packed
// codes or format conversion are introduced into the audio callback.
inline void Prepare(int16_t* pcm, size_t samples) {
    for (size_t i = 0; i < samples; ++i)
        pcm[i] = Decode(Encode(pcm[i]));
}
}  // namespace WaveX::Audio::MuLaw
