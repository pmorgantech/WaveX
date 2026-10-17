#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace WaveX::RawDspBench {

enum class Stage : uint8_t { Oscillators, Modulation, Filters, Mixing, Output, Count };
constexpr size_t kStages = static_cast<size_t>(Stage::Count);

// Fixed memory, constant work per callback. P99 is an upper bound with 512-cycle
// bins; the final bin includes all larger durations and uses the observed max.
// No sorting, division, percentile scan or reporting occurs in the audio ISR.
struct CycleStats {
    static constexpr uint32_t kBinCycles = 512;
    static constexpr size_t kBins = 1024;
    uint64_t calls = 0, total = 0, overruns = 0;
    uint32_t last = 0, max = 0;
    std::array<uint64_t, kBins> histogram{};

    void Record(uint32_t cycles, uint32_t budget) {
        ++calls;
        total += cycles;
        last = cycles;
        max = std::max(max, cycles);
        overruns += cycles > budget;
        // Zero and exact boundaries belong in the bin whose upper bound
        // contains them. Avoid cycles + width - 1 overflowing at UINT32_MAX.
        const uint32_t bin = cycles ? (cycles - 1) / kBinCycles : 0;
        ++histogram[std::min<size_t>(bin, kBins - 1)];
    }

    uint32_t P99UpperBound() const {
        if (!calls)
            return 0;
        const uint64_t rank = calls - calls / 100;
        uint64_t seen = 0;
        for (size_t i = 0; i < kBins; ++i) {
            seen += histogram[i];
            if (seen >= rank)
                return i == kBins - 1 ? max
                                      : std::min(max, static_cast<uint32_t>(i + 1) * kBinCycles);
        }
        return max;
    }
};

struct StageStats {
    uint64_t total = 0;
    uint32_t last = 0, max = 0;
    void Record(uint32_t cycles) {
        total += cycles;
        last = cycles;
        max = std::max(max, cycles);
    }
};

// DTCM, one writer (audio DMA handler). The configured frame count freezes
// counters at a completed callback boundary. SWD reads only after frozen == 1.
// frozen counters do not stop or change the sounding workload.
struct Report {
    uint32_t version = 3;
    uint32_t core_hz = 0, sample_rate = 48000, block_size = 48, budget = 0;
    uint32_t scenario = 0, topology = 0, detail = 0, voices = 8, oscillators = 2;
    uint32_t frozen = 0, ready = 0;
    uint64_t rendered_frames = 0, capture_frames = 0;
    CycleStats callback, dma_service;
    std::array<StageStats, kStages> stages{};
    std::array<uint32_t, kStages> peak_stages{};
    StageStats output_conversion;
    uint32_t accounting_max = 0, service_with_accounting_max = 0;
    uint32_t callback_shape_errors = 0;
    // Hardware error callbacks cannot detect stale halves sent by a running
    // circular DMA. Never report this as a measured zero DMA underrun count.
    uint32_t dma_underruns_available = 0;
    uint32_t output_probe = 0;
    uint32_t control_hz = 1000, control_ticks = 0, envelope_retriggers = 0;
};

}  // namespace WaveX::RawDspBench
