#pragma once

#include <cmath>
#include <cstdint>

namespace WaveX::AudioEngine {

// Callback-owned statistics over the existing DWT duration, not another timer.
// Init requires a positive sample rate, block size and core clock frequency.
class CpuLoadStats {
   public:
    void Init(float sample_rate,
              uint32_t block_frames,
              uint32_t core_clock_hz,
              float smoothing_cutoff_hz = 1.0f) {
        const float seconds_per_block = static_cast<float>(block_frames) / sample_rate;
        cycles_per_block_inv_ = 1.0f / (static_cast<float>(core_clock_hz) * seconds_per_block);
        const float block_rate = sample_rate / static_cast<float>(block_frames);
        const float normalized = smoothing_cutoff_hz * 2.0f * 3.141592653f / block_rate;
        smoothing_ = normalized / (normalized + 1.0f);
        Reset();
    }

    void Reset() {
        first_ = true;
        average_ = minimum_ = maximum_ = NAN;
    }

    void RecordCycles(uint32_t cycles) {
        const float load = static_cast<float>(cycles) * cycles_per_block_inv_;
        if (first_) {
            average_ = minimum_ = maximum_ = load;
            first_ = false;
            return;
        }
        if (load < minimum_)
            minimum_ = load;
        if (load > maximum_)
            maximum_ = load;
        average_ = smoothing_ * load + (1.0f - smoothing_) * average_;
    }

    float GetAvgCpuLoad() const { return average_; }
    float GetMinCpuLoad() const { return minimum_; }
    float GetMaxCpuLoad() const { return maximum_; }

   private:
    float cycles_per_block_inv_, smoothing_, average_, minimum_, maximum_;
    bool first_;
};

}  // namespace WaveX::AudioEngine
