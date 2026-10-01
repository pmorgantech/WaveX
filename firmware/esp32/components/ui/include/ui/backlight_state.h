#pragma once

#include "ui/screen_blanker.h"

#include <cstdint>

namespace wavex_ui {

// Single service-owner state. Callers publish the requested awake brightness
// separately; completing an older hardware write must never overwrite it.
class BacklightState {
   public:
    void Init(uint32_t now_ms) {
        blanker_.Init(now_ms);
        observed_activity_ms_ = now_ms;
        confirmed_brightness_ = kUnknownBrightness;
    }

    // The writer runs only when hardware must change, outside any UI or
    // publication lock. Commit policy and hardware state together on success;
    // a failed blank/wake remains eligible for retry on the next service pass.
    template <typename Write>
    bool Service(uint32_t now_ms,
                 uint32_t activity_ms,
                 uint32_t timeout_ms,
                 uint8_t requested_brightness,
                 Write&& write) {
        auto next = blanker_;
        const bool policy_changed = next.SetTimeout(timeout_ms, now_ms);
        const bool active = activity_ms != observed_activity_ms_;
        if (next.blanked()) {
            if (policy_changed || !timeout_ms || active)
                next.ShouldWake(now_ms);
        } else {
            if (active)
                next.RecordActivity(activity_ms);
            next.ShouldBlank(now_ms);
        }

        const uint8_t target = next.blanked() ? 0 : requested_brightness;
        if (target != confirmed_brightness_) {
            if (!write(target))
                return false;
            confirmed_brightness_ = target;
        }
        blanker_ = next;
        observed_activity_ms_ = activity_ms;
        return true;
    }

    bool blanked() const { return blanker_.blanked(); }

   private:
    static constexpr uint8_t kUnknownBrightness = 255;
    ScreenBlanker blanker_;
    uint32_t observed_activity_ms_ = 0;
    uint8_t confirmed_brightness_ = kUnknownBrightness;
};

}  // namespace wavex_ui
