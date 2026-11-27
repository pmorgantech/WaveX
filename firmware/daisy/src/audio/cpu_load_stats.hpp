#pragma once

#include <cmath>
#include <cstdint>

namespace WaveX::AudioEngine {

// Callback-owned statistics over the existing DWT duration, not another timer.
// Init requires a positive sample rate, block size and core clock frequency.
// Min and max cover the current window plus the one before it (1-2 windows,
// 1 s each by default), so a single old spike does not pin them forever.
class CpuLoadStats {
   public:
    void Init(float sample_rate,
              uint32_t block_frames,
              uint32_t core_clock_hz,
              float smoothing_cutoff_hz = 1.0f,
              float window_s = 1.0f) {
        const float seconds_per_block = static_cast<float>(block_frames) / sample_rate;
        cycles_per_block_inv_ = 1.0f / (static_cast<float>(core_clock_hz) * seconds_per_block);
        const float block_rate = sample_rate / static_cast<float>(block_frames);
        const float normalized = smoothing_cutoff_hz * 2.0f * 3.141592653f / block_rate;
        smoothing_ = normalized / (normalized + 1.0f);
        const float blocks = std::round(block_rate * window_s);
        window_blocks_ = blocks < 1.0f ? 1u : static_cast<uint32_t>(blocks);
        Reset();
    }

    void Reset() {
        first_ = true;
        average_ = minimum_ = maximum_ = prev_minimum_ = prev_maximum_ = NAN;
        window_count_ = 0;
    }

    void RecordCycles(uint32_t cycles) {
        const float load = static_cast<float>(cycles) * cycles_per_block_inv_;
        if (first_) {
            average_ = minimum_ = maximum_ = load;
            first_ = false;
            window_count_ = 1;
            return;
        }
        if (window_count_ >= window_blocks_) {
            prev_minimum_ = minimum_;
            prev_maximum_ = maximum_;
            minimum_ = maximum_ = load;
            window_count_ = 0;
        }
        ++window_count_;
        if (load < minimum_)
            minimum_ = load;
        if (load > maximum_)
            maximum_ = load;
        average_ = smoothing_ * load + (1.0f - smoothing_) * average_;
    }

    float GetAvgCpuLoad() const { return average_; }
    float GetMinCpuLoad() const { return std::fmin(minimum_, prev_minimum_); }
    float GetMaxCpuLoad() const { return std::fmax(maximum_, prev_maximum_); }

   private:
    float cycles_per_block_inv_, smoothing_, average_, minimum_, maximum_;
    float prev_minimum_, prev_maximum_;  // the last complete window
    uint32_t window_blocks_, window_count_;
    bool first_;
};

}  // namespace WaveX::AudioEngine
