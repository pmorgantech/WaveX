#pragma once
#include "wav_header_parser.hpp"
namespace WaveX::Wav {
// Import retains source PCM verbatim. It does not render or admit resident RAM.
inline bool IsImportable(const WavInfo& w, uint32_t bytes) {
    return w.audio_format == 1 && w.bits_per_sample == 16 &&
           (w.num_channels == 1 || w.num_channels == 2) && w.sample_rate && w.data_size &&
           w.data_offset <= bytes && w.data_size <= bytes - w.data_offset &&
           w.data_size % (2u * w.num_channels) == 0;
}
}  // namespace WaveX::Wav
