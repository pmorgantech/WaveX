#pragma once
#include <cstdint>

namespace wavex_ui {
// The header's MEM LOW warning. Low when free sample memory falls under 10% of
// the pool or the largest free block under 4 MB (about a mono minute); clears
// only at 12% and 5 MB, so a figure hovering at the line does not flicker. No
// figures (link down, memory unavailable) is not low: there is nothing to act on.
class SampleMemWarning {
   public:
    static constexpr uint32_t kLowBlock = 4u << 20, kClearBlock = 5u << 20;
    // True when Low() changed.
    bool Observe(bool valid, uint32_t total_bytes, uint32_t free_bytes, uint32_t largest) {
        const bool was = low_;
        if (!valid || !total_bytes) {
            low_ = false;
        } else {
            const uint64_t free = free_bytes, total = total_bytes;
            if (low_)
                low_ = !(free * 100u >= total * 12u && largest >= kClearBlock);
            else
                low_ = free * 10u < total || largest < kLowBlock;
        }
        return low_ != was;
    }
    bool Low() const { return low_; }

   private:
    bool low_ = false;
};
}  // namespace wavex_ui
