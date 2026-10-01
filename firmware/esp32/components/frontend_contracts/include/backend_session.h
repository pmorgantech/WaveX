#pragma once
#include <cstdint>

namespace WaveX::Comm {
// Value state; callers serialize access. Epoch retires local selections on a
// timeout too, even when the same physical boot later returns. Backend uptime
// is deliberately absent: rollover and short reboots cannot alias this identity.
struct SampleSessionSnapshot {
    uint64_t boot = 0;
    uint32_t epoch = 0;
};
class BackendSessionState {
   public:
    void Observe(uint64_t boot, uint32_t now, uint32_t stale_ms) {
        Read(now, stale_ms);
        if (boot_ != boot) {
            boot_ = boot;
            Advance();
        }
        last_rx_ = now;
    }
    SampleSessionSnapshot Read(uint32_t now, uint32_t stale_ms) {
        if (boot_ && uint32_t(now - last_rx_) >= stale_ms) {
            boot_ = 0;
            Advance();
        }
        return {boot_, epoch_};
    }

   private:
    void Advance() {
        if (!++epoch_)
            ++epoch_;
    }
    uint64_t boot_ = 0;
    uint32_t epoch_ = 0, last_rx_ = 0;
};
}  // namespace WaveX::Comm
