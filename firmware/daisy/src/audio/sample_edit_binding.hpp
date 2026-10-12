#pragma once
#include "sample_pool.hpp"
#include "voice.hpp"
namespace WaveX::AudioEngine {
// Foreground value snapshot. Pool leases, not this record, own PCM lifetime.
struct SampleEditBinding {
    Zone zone;
    uint32_t revision = 0, epoch = 0;
    bool edited = false;
};
// A zone is addressed by Voice Pool slot, the Voice's boot-scoped id, then zone index.
struct SampleEditBindings {
    bool (*read)(uint8_t, uint32_t, uint8_t, SampleEditBinding&) = nullptr;
    bool (*replace)(SamplePool&,
                    uint8_t,
                    uint32_t,
                    uint8_t,
                    const SampleEditBinding&,
                    const Zone&,
                    bool) = nullptr;
};
}  // namespace WaveX::AudioEngine
