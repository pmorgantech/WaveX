// Configurable inactivity policy for the panel backlight.  Kept HAL-free so the
// wrap-safe timeout behaviour is host-testable independently of the BSP.
#pragma once

#include <cstdint>

namespace wavex_ui {

class ScreenBlanker {
   public:
    static constexpr uint32_t kTimeoutMs = 5u * 60u * 1000u;

    void Init(uint32_t now_ms) {
        last_activity_ms_ = now_ms;
        blanked_ = false;
    }

    // A changed policy starts a fresh inactivity interval. Blanked state is
    // retained until the display owner confirms the hardware wake succeeded.
    bool SetTimeout(uint32_t timeout_ms, uint32_t now_ms) {
        if (timeout_ms_ == timeout_ms)
            return false;
        timeout_ms_ = timeout_ms;
        last_activity_ms_ = now_ms;
        return true;
    }
    void RecordActivity(uint32_t now_ms) { last_activity_ms_ = now_ms; }

    // Returns true once when the inactivity timeout expires. Our maximum
    // timeout is 30 minutes, well below half the 32-bit clock range. Ignore
    // an activity snapshot newer than now rather than treating it as a wrap
    // of elapsed inactivity; ordinary counter rollover remains valid.
    bool ShouldBlank(uint32_t now_ms) {
        const uint32_t elapsed = now_ms - last_activity_ms_;
        if (!timeout_ms_ || blanked_ || elapsed > UINT32_MAX / 2 || elapsed < timeout_ms_)
            return false;
        blanked_ = true;
        return true;
    }

    // Returns true only when an interaction wakes a blanked screen.
    bool ShouldWake(uint32_t now_ms) {
        const bool wake = blanked_;
        last_activity_ms_ = now_ms;
        blanked_ = false;
        return wake;
    }

    bool blanked() const { return blanked_; }

   private:
    uint32_t last_activity_ms_ = 0;
    uint32_t timeout_ms_ = kTimeoutMs;
    bool blanked_ = false;
};

}  // namespace wavex_ui
