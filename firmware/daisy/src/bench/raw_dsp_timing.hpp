#pragma once

#include "bench/raw_dsp_config.hpp"
#include "bench/raw_dsp_stats.hpp"

#if WAVEX_RAW_DSP_DETAIL
#include "stm32h7xx.h"
namespace WaveX::RawDspBench {
extern std::array<uint32_t, kStages> stage_cycles;
inline uint32_t Cycles() {
    return DWT->CYCCNT;
}
inline void Add(Stage stage, uint32_t start) {
    stage_cycles[static_cast<size_t>(stage)] += Cycles() - start;
}
}  // namespace WaveX::RawDspBench
#define RAW_DSP_BEGIN(name) const uint32_t name = WaveX::RawDspBench::Cycles()
#define RAW_DSP_END(stage, name) WaveX::RawDspBench::Add(WaveX::RawDspBench::Stage::stage, name)
#else
#define RAW_DSP_BEGIN(name)
#define RAW_DSP_END(stage, name)
#endif
