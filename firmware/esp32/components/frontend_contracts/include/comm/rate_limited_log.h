#pragma once

#include <cstdint>

namespace WaveX::Comm {

// Turns a stream of failures into at most one log line per interval, so a
// down link cannot flood the console with one line per send. The first
// failure after a quiet interval is logged at once; failures inside the
// interval are counted, and the next logged one reports how many were not.
// Not thread-safe: the caller serialises Record().
class RateLimitedLog {
   public:
    explicit constexpr RateLimitedLog(uint32_t interval_ms) : interval_ms_(interval_ms) {}

    // Records one failure. Returns true when it should be logged; suppressed
    // is then the number of failures since the previous logged one.
    bool Record(uint32_t now_ms, uint32_t& suppressed) {
        ++total_;
        if (logged_ && now_ms - last_ms_ < interval_ms_) {
            ++pending_;
            return false;
        }
        logged_ = true;
        last_ms_ = now_ms;
        suppressed = pending_;
        pending_ = 0;
        return true;
    }

    // Every failure recorded since construction, logged or not.
    uint32_t total() const { return total_; }

   private:
    uint32_t interval_ms_;
    uint32_t last_ms_ = 0;
    uint32_t pending_ = 0;
    uint32_t total_ = 0;
    bool logged_ = false;
};

}  // namespace WaveX::Comm
