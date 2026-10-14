#pragma once

#include "dsp/interpolation_functions.h"
#include "memory_sections.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace WaveX::AudioEngine {

// One shared octave, immutable after explicit startup initialization. The
// callback owns only each voice's exponent/value memo; this is CPU-only data.
class ModulationExpTable {
   public:
    void Init() {
        // Store 2^(fraction-1) in q31. Double precision here avoids quantizing
        // each endpoint to float before the callback's final float conversion.
        for (size_t i = 0; i < kIntervals; ++i)
            values_[i] = static_cast<q31_t>(
                std::exp2(static_cast<double>(i) / kIntervals) * 1073741824.0 + .5);
        values_[kIntervals] = INT32_MAX;
    }

    float Scale(float power) const {
        // Ordered comparisons reject NaN too, before conversion to integer.
        // Preserve libm special-value, overflow and underflow behavior outside
        // the bounded normal-result domain (routes nominally span +/-32).
        if (!(power >= -64.f && power <= 64.f))
            return std::exp2(power);
        int whole = static_cast<int>(power);
        if (power < static_cast<float>(whole))
            --whole;
        const float fraction = power - static_cast<float>(whole);
        static_assert(sizeof(float) == sizeof(uint32_t) && std::numeric_limits<float>::is_iec559,
                      "binary32 scaling");
        const uint32_t bits = static_cast<uint32_t>(whole + 127) << 23;
        float scale;
        std::memcpy(&scale, &bits, sizeof(scale));
        const auto position = static_cast<q31_t>(fraction * (kIntervals * 1048576.f));
        const q31_t value = arm_linear_interp_q31(values_.data(), position, kIntervals + 1);
        return scale * (static_cast<float>(value) * (1.f / 1073741824.f));
    }

   private:
    static constexpr uint32_t kIntervals = 1024;
    std::array<q31_t, kIntervals + 1> values_;
};

extern ModulationExpTable modulation_exp_table;

// Startup only, before audio. Repeated host VoiceManager initialization shares
// the same immutable table; no callback lazily initializes or writes it.
void InitModulationExpTable();

inline float ModulationExp2(float power) {
    return modulation_exp_table.Scale(power);
}

}  // namespace WaveX::AudioEngine
