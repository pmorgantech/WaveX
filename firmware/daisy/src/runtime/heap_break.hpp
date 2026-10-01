#pragma once

#include <cstdint>

namespace WaveX::Runtime {

struct HeapStats {
    uintptr_t capacity = 0, used = 0, peak = 0;
    uint32_t failures = 0;
};

// Foreground-owned newlib backing store, independent of malloc's free lists.
// Integer addresses avoid pointer arithmetic outside a C++ array object.
class HeapBreak {
   public:
    void Init(uintptr_t base, uintptr_t limit) {
        base_ = current_ = peak_ = base;
        limit_ = limit >= base ? limit : base;
        failures_ = 0;
    }

    bool Adjust(intptr_t increment, uintptr_t& previous) {
        if (increment >= 0) {
            const auto growth = static_cast<uintptr_t>(increment);
            if (growth > limit_ - current_)
                return Fail();
            previous = current_;
            current_ += growth;
            if (current_ > peak_)
                peak_ = current_;
        } else {
            // Also defined for INTPTR_MIN; never negate the signed minimum.
            const auto shrink = static_cast<uintptr_t>(-(increment + 1)) + 1;
            if (shrink > current_ - base_)
                return Fail();
            previous = current_;
            current_ -= shrink;
        }
        return true;
    }

    HeapStats Stats() const { return {limit_ - base_, current_ - base_, peak_ - base_, failures_}; }

   private:
    bool Fail() {
        if (failures_ != UINT32_MAX)
            ++failures_;
        return false;
    }
    uintptr_t base_ = 0, limit_ = 0, current_ = 0, peak_ = 0;
    uint32_t failures_ = 0;
};
}  // namespace WaveX::Runtime
