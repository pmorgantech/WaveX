#pragma once
#include "instrument.hpp"
#include "sample_pool.hpp"
namespace WaveX::AudioEngine {
// Foreground value snapshot. Pool leases, not this record, own PCM lifetime.
struct SampleEditBinding {
    Zone zone;
    uint32_t revision = 0, epoch = 0;
    bool edited = false;
};
struct SampleEditBindings {
    bool (*read)(uint8_t, uint8_t, uint8_t, SampleEditBinding&) = nullptr;
    bool (*replace)(SamplePool&,
                    uint8_t,
                    uint8_t,
                    uint8_t,
                    const SampleEditBinding&,
                    const Zone&,
                    bool) = nullptr;
};
}  // namespace WaveX::AudioEngine
