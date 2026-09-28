#pragma once

#include <cstddef>
#include <cstdint>

#ifndef WAVEX_PROFILE_OUTPUT_PROBE
#define WAVEX_PROFILE_OUTPUT_PROBE 0
#endif
#if WAVEX_PROFILE_OUTPUT_PROBE && !WAVEX_PROFILING_ENABLED
#error "Output probe requires profiling and must not be used for capacity acceptance"
#endif

namespace WaveX::Profiling {

// Diagnostic sequence for an independent physical-output capture. DSP still
// renders normally; a probe image replaces the left output just before handoff.
// Four frames per symbol keep useful correlation energy below the codec cutoff.
class OutputProbe {
   public:
    static constexpr uint32_t kSeed = 0x6d2b79f5;
    static constexpr uint32_t kFramesPerSymbol = 4;
    static constexpr float kAmplitude = .05f;

    void Init() {
        state_ = kSeed;
        phase_ = 0;
        value_ = 0;
    }

    __attribute__((always_inline)) inline void Process(float* left, size_t frames) {
        for (size_t i = 0; i < frames; ++i) {
            if (!phase_) {
                state_ ^= state_ << 13;
                state_ ^= state_ >> 17;
                state_ ^= state_ << 5;
                value_ = (static_cast<int32_t>(state_ >> 16) - 32768) * (kAmplitude / 32768.f);
            }
            left[i] = value_;
            phase_ = (phase_ + 1) & (kFramesPerSymbol - 1);
        }
    }

   private:
    uint32_t state_ = kSeed;
    uint32_t phase_ = 0;
    float value_ = 0;
};

}  // namespace WaveX::Profiling
