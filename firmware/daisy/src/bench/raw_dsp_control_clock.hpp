#pragma once

#include <cstdint>

namespace WaveX::RawDspBench {

// Foreground publisher on the existing millisecond clock. Retain fractional
// credit (750 Hz uses 1/1/2-ms intervals); coalesce stalls to one publication.
// The synth modulation clock itself uses exact audio-frame intervals.
template <uint32_t Rate>
class ControlPublisherClock {
    static_assert(Rate == 1000 || Rate == 750, "Unsupported benchmark control rate");

   public:
    void Init(uint32_t now) {
        last_ = now;
        phase_ = 0;
    }
    bool Due(uint32_t now) {
        const uint32_t elapsed = now - last_;
        if (!elapsed)
            return false;
        last_ = now;
        const uint64_t phase = phase_ + uint64_t{elapsed} * Rate;
        phase_ = static_cast<uint32_t>(phase % 1000);
        return phase >= 1000;
    }

   private:
    uint32_t last_ = 0, phase_ = 0;
};
}  // namespace WaveX::RawDspBench
