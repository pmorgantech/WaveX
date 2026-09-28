#pragma once

#include "memory_sections.h"

#include <cstdint>

namespace WaveX::Profiling {

// One complete callback-counted window of the existing inner DWT interval.
// This is not a DMA deadline detector: dispatch and output conversion are outside it.
struct CallbackBudgetReport {
    uint64_t total_cycles = 0;
    uint32_t window = 0, calls = 0, budget = 0;
    uint32_t min = UINT32_MAX, max = 0;
    uint32_t ge70 = 0, ge80 = 0, ge90 = 0, over = 0;
    // Longest over-budget run ending in this window, including a preceding prefix.
    uint32_t longest = 0;
};

// Callback owns this accumulator. Publish a completed value through a mailbox;
// foreground readers never inspect or reset the live counters.
class CallbackBudgetWindow {
   public:
    bool Init(uint32_t core_hz,
              uint32_t sample_rate,
              uint32_t block_frames,
              uint32_t window_calls = 5000) {
        report_ = CallbackBudgetReport{};
        consecutive_ = 0;
        window_calls_ = window_calls;
        if (!core_hz || !sample_rate || !block_frames || !window_calls)
            return false;
        const uint64_t budget = uint64_t(core_hz) * block_frames / sample_rate;
        if (!budget || budget > UINT32_MAX)
            return false;
        report_.budget = static_cast<uint32_t>(budget);
        report_.window = 1;
        ge70_ = static_cast<uint32_t>((budget * 70 + 99) / 100);
        ge80_ = static_cast<uint32_t>((budget * 80 + 99) / 100);
        ge90_ = static_cast<uint32_t>((budget * 90 + 99) / 100);
        return true;
    }

    WAVEX_ITCM_CODE_NAMED("profile.CallbackBudgetRecord")
    bool Record(uint32_t cycles) {
        if (!report_.budget)
            return false;
        if (report_.calls == window_calls_) {
            const uint32_t next = report_.window + 1, budget = report_.budget;
            report_ = CallbackBudgetReport{};
            report_.window = next;
            report_.budget = budget;
        }
        report_.total_cycles += cycles;
        report_.min = cycles < report_.min ? cycles : report_.min;
        report_.max = cycles > report_.max ? cycles : report_.max;
        report_.ge70 += cycles >= ge70_;
        report_.ge80 += cycles >= ge80_;
        report_.ge90 += cycles >= ge90_;
        if (cycles > report_.budget) {
            ++report_.over;
            if (consecutive_ != UINT32_MAX)
                ++consecutive_;
            if (consecutive_ > report_.longest)
                report_.longest = consecutive_;
        } else {
            consecutive_ = 0;
        }
        return ++report_.calls == window_calls_;
    }

    const CallbackBudgetReport& Report() const { return report_; }

   private:
    CallbackBudgetReport report_;
    uint32_t window_calls_ = 5000, consecutive_ = 0;
    uint32_t ge70_ = 0, ge80_ = 0, ge90_ = 0;
};

}  // namespace WaveX::Profiling
